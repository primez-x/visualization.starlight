#include "Spectrum.h"
#include <algorithm>
#include <cmath>

namespace starlight
{
bool Spectrum::Reset(int channels, int sampleRate)
{
  m_channels = 0;
  m_used = 0;
  m_levels.fill(0);
  m_previous.fill(0);
  m_features={};
  m_bassAverage=m_bassWait=m_transientWait=m_held=m_padHeld=0;
  if (channels < 1 || channels > 8 || sampleRate < 8000 || sampleRate > 384000)
    return false;
  m_channels = channels;
  m_dt=static_cast<float>(Window)/sampleRate;
  constexpr float tau = 6.28318530718f;
  for (size_t n = 0; n < Window; ++n)
  {
    m_window[n] = .5f - .5f * std::cos(tau * n / (Window - 1));
    size_t source = n, reversed = 0;
    for (size_t bit = Window; bit > 1; bit >>= 1)
    {
      reversed = (reversed << 1) | (source & 1);
      source >>= 1;
    }
    m_reverse[n] = reversed;
  }
  for (size_t n = 0; n < m_roots.size(); ++n)
    m_roots[n] = std::polar(1.0f, -tau * n / Window);
  const float high = std::min(16000.0f, sampleRate * .48f);
  for (size_t bar = 0; bar < Bars; ++bar)
  {
    const float lowHz = 60 * std::pow(high / 60, static_cast<float>(bar) / Bars);
    const float highHz = 60 * std::pow(high / 60, static_cast<float>(bar + 1) / Bars);
    m_first[bar] = std::clamp<size_t>(lowHz * Window / sampleRate, 1, Window / 2 - 1);
    m_last[bar] = std::clamp<size_t>(std::ceil(highHz * Window / sampleRate), m_first[bar] + 1, Window / 2);
  }
  return true;
}

void Spectrum::Push(const float* samples, size_t count)
{
  if (!samples || m_channels == 0)
    return;
  const size_t block = Window * m_channels;
  for (size_t n = 0; n < count; ++n)
  {
    m_pcm[m_used++] = std::isfinite(samples[n]) ? std::clamp(samples[n], -1.0f, 1.0f) : 0;
    if (m_used == block)
    {
      Analyse();
      m_used = 0;
    }
  }
}

void Spectrum::Analyse()
{
  std::array<float, Window / 2> power{};
  // Combine channel power after the FFT to preserve opposite-phase stereo.
  for (int channel = 0; channel < m_channels; ++channel)
  {
    float mean = 0;
    for (size_t n = 0; n < Window; ++n)
      mean += m_pcm[n * m_channels + channel];
    mean /= Window;
    for (size_t n = 0; n < Window; ++n)
      m_fft[m_reverse[n]] = (m_pcm[n * m_channels + channel] - mean) * m_window[n];
    for (size_t span = 2; span <= Window; span *= 2)
    {
      const size_t half = span / 2;
      for (size_t base = 0; base < Window; base += span)
        for (size_t n = 0; n < half; ++n)
        {
          const auto odd = m_fft[base + n + half] * m_roots[n * Window / span];
          const auto even = m_fft[base + n];
          m_fft[base + n] = even + odd;
          m_fft[base + n + half] = even - odd;
        }
    }
    for (size_t bin = 1; bin < power.size(); ++bin)
      power[bin] = std::max(power[bin], std::norm(m_fft[bin]));
  }
  constexpr float normalization = 16.0f / (Window * Window);
  for (size_t bar = 0; bar < Bars; ++bar)
  {
    float peak = 0;
    for (size_t bin = m_first[bar]; bin < m_last[bar]; ++bin)
      peak = std::max(peak, power[bin]);
    const float decibels = 10 * std::log10(std::max(peak * normalization, 1e-10f));
    m_levels[bar] = std::clamp((decibels + 65) / 60, 0.0f, 1.0f);
  }
  float low=0, mid=0, high=0, lowFlux=0, highFlux=0, flux=0;
  for (size_t n=0;n<Bars;++n)
  {
    const float delta=std::max(0.0f,m_levels[n]-m_previous[n]);
    flux+=delta/Bars;
    if(n<35) { low=std::max(low,m_levels[n]); lowFlux+=delta/35; }
    else { highFlux=std::max(highFlux,delta); if(n<95) mid=std::max(mid,m_levels[n]); else high=std::max(high,m_levels[n]); }
  }
  float squares=0;
  for(size_t n=0;n<Window*static_cast<size_t>(m_channels);++n) squares+=m_pcm[n]*m_pcm[n];
  const float rms=std::sqrt(squares/(Window*m_channels));
  const float target=std::min(1.0f,rms/.18f);
  m_features.loudness+=(target-m_features.loudness)*(1-std::exp(-m_dt/(target>m_features.loudness?.08f:.3f)));
  m_bassWait=std::max(0.0f,m_bassWait-m_dt);
  m_transientWait=std::max(0.0f,m_transientWait-m_dt);
  if(low>.35f && low>m_bassAverage*1.25f+.06f && lowFlux>.045f && m_bassWait==0)
  {
    ++m_features.bassSerial;
    m_features.bassHit=std::clamp((low-m_bassAverage)*1.3f,0.0f,1.0f);
    m_bassWait=.16f;
  }
  if(highFlux>.16f && std::max(mid,high)>.35f && m_transientWait==0)
  {
    ++m_features.transientSerial;
    m_features.transientHit=std::clamp(highFlux*5,0.0f,1.0f);
    m_transientWait=.105f;
  }
  m_bassAverage+=(low-m_bassAverage)*(1-std::exp(-m_dt/.7f));
  m_held=(std::max(high,mid*.85f)>.50f && flux<.012f && rms>.012f)?m_held+m_dt:0;
  m_padHeld=(std::max(low,mid)>.40f && flux<.01f && rms>.008f)?m_padHeld+m_dt:0;
  m_features.bass=low; m_features.mid=mid; m_features.high=high;
  m_features.sustain=m_held>.4f?std::max(high,mid*.85f):0;
  m_features.pad=m_padHeld>.65f?std::max(low,mid):0;
  m_previous=m_levels;
}
}
