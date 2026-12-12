#include "Spectrum.h"
#include <algorithm>
#include <cmath>

namespace starlight
{
namespace
{
constexpr size_t Window = Spectrum::Window;
struct Tables
{
  std::array<float, Window> window{};
  std::array<uint16_t, Window> reverse{};
  // The stage with butterfly half-size h reads twiddles [h - 1, 2h - 1).
  std::array<float, Window - 1> twiddleRe{}, twiddleIm{};
};

Tables MakeTables()
{
  Tables t;
  constexpr float tau = 6.28318530718f;
  for (size_t n = 0; n < Window; ++n)
  {
    t.window[n] = .5f - .5f * std::cos(tau * n / (Window - 1));
    size_t source = n, reversed = 0;
    for (size_t bit = Window; bit > 1; bit >>= 1)
    {
      reversed = (reversed << 1) | (source & 1);
      source >>= 1;
    }
    t.reverse[n] = static_cast<uint16_t>(reversed);
  }
  for (size_t half = 1; half < Window; half *= 2)
    for (size_t n = 0; n < half; ++n)
    {
      const double angle = -6.283185307179586 * n / (2 * half);
      t.twiddleRe[half - 1 + n] = static_cast<float>(std::cos(angle));
      t.twiddleIm[half - 1 + n] = static_cast<float>(std::sin(angle));
    }
  return t;
}

const Tables& FftTables()
{
  static const Tables tables = MakeTables();
  return tables;
}

void Transform(float* __restrict re, float* __restrict im, const Tables& t)
{
  for (size_t half = 1; half < Window; half *= 2)
  {
    const float* wr = t.twiddleRe.data() + half - 1;
    const float* wi = t.twiddleIm.data() + half - 1;
    for (size_t base = 0; base < Window; base += 2 * half)
    {
      float* __restrict ar = re + base;
      float* __restrict ai = im + base;
      float* __restrict br = ar + half;
      float* __restrict bi = ai + half;
      for (size_t n = 0; n < half; ++n)
      {
        const float tr = br[n] * wr[n] - bi[n] * wi[n];
        const float ti = br[n] * wi[n] + bi[n] * wr[n];
        br[n] = ar[n] - tr;
        bi[n] = ai[n] - ti;
        ar[n] += tr;
        ai[n] += ti;
      }
    }
  }
}
}

bool Spectrum::Reset(int channels, int sampleRate)
{
  m_channels = 0;
  m_used = 0;
  m_squares = 0;
  m_levels.fill(0);
  m_previous.fill(0);
  m_features={};
  m_lastBass=m_bassAverage=m_bassWait=m_transientWait=m_held=m_padHeld=0;
  if (channels < 1 || channels > 8 || sampleRate < 8000 || sampleRate > 384000)
    return false;
  FftTables();
  m_channels = channels;
  if (sampleRate == m_rate)
    return true;
  m_rate = sampleRate;
  m_dt=static_cast<float>(Window)/sampleRate;
  m_loudAttack=1-std::exp(-m_dt/.08f);
  m_loudRelease=1-std::exp(-m_dt/.3f);
  m_bassFollow=1-std::exp(-m_dt/.095f);
  const float high = std::min(16000.0f, sampleRate * .48f);
  for (size_t bar = 0; bar < Bars; ++bar)
  {
    const float lowHz = 60 * std::pow(high / 60, static_cast<float>(bar) / Bars);
    const float highHz = 60 * std::pow(high / 60, static_cast<float>(bar + 1) / Bars);
    m_first[bar] = static_cast<uint16_t>(std::clamp<size_t>(lowHz * Window / sampleRate, 1, Window / 2 - 1));
    m_last[bar] = static_cast<uint16_t>(std::clamp<size_t>(std::ceil(highHz * Window / sampleRate), m_first[bar] + 1, Window / 2));
  }
  return true;
}

bool Spectrum::Push(const float* samples, size_t count)
{
  if (!samples || m_channels == 0)
    return false;
  const size_t block = Window * m_channels;
  bool analysed = false;
  while (count)
  {
    const size_t take = std::min(count, block - m_used);
    float* out = m_pcm.data() + m_used;
    float squares = m_squares;
    for (size_t n = 0; n < take; ++n)
    {
      const float sample = std::isfinite(samples[n]) ? std::clamp(samples[n], -1.0f, 1.0f) : 0.0f;
      out[n] = sample;
      squares += sample * sample;
    }
    m_squares = squares;
    m_used += take;
    samples += take;
    count -= take;
    if (m_used == block)
    {
      Analyse();
      m_used = 0;
      m_squares = 0;
      analysed = true;
    }
  }
  return analysed;
}

void Spectrum::Analyse()
{
  const Tables& t = FftTables();
  const size_t channels = static_cast<size_t>(m_channels);
  std::array<float, Window / 2> power{};
  float* re = m_re.data();
  float* im = m_im.data();
  // One complex FFT carries two channels: Z = L + iR. Channel power combines after the
  // split, so opposite-phase stereo stays visible.
  for (size_t channel = 0; channel < channels; channel += 2)
  {
    const float* pcm = m_pcm.data() + channel;
    const bool pair = channel + 1 < channels;
    float meanL = 0, meanR = 0;
    for (size_t n = 0; n < Window; ++n)
      meanL += pcm[n * channels];
    meanL /= Window;
    if (pair)
    {
      for (size_t n = 0; n < Window; ++n)
        meanR += pcm[n * channels + 1];
      meanR /= Window;
      for (size_t n = 0; n < Window; ++n)
      {
        re[t.reverse[n]] = (pcm[n * channels] - meanL) * t.window[n];
        im[t.reverse[n]] = (pcm[n * channels + 1] - meanR) * t.window[n];
      }
    }
    else
    {
      for (size_t n = 0; n < Window; ++n)
      {
        re[t.reverse[n]] = (pcm[n * channels] - meanL) * t.window[n];
        im[t.reverse[n]] = 0;
      }
    }
    Transform(re, im, t);
    if (pair)
    {
      // L[k] = (Z[k] + conj(Z[N-k])) / 2 and R[k] = (Z[k] - conj(Z[N-k])) / 2i.
      for (size_t bin = 1; bin < power.size(); ++bin)
      {
        const size_t mirror = Window - bin;
        const float lr = re[bin] + re[mirror], li = im[bin] - im[mirror];
        const float rr = re[bin] - re[mirror], ri = im[bin] + im[mirror];
        power[bin] = std::max(power[bin], std::max(lr * lr + li * li, rr * rr + ri * ri) * .25f);
      }
    }
    else
    {
      for (size_t bin = 1; bin < power.size(); ++bin)
        power[bin] = std::max(power[bin], re[bin] * re[bin] + im[bin] * im[bin]);
    }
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
  float low=0, mid=0, high=0, highFlux=0, flux=0;
  for (size_t n=0;n<Bars;++n)
  {
    const float delta=std::max(0.0f,m_levels[n]-m_previous[n]);
    flux+=delta/Bars;
    if(n<35) low=std::max(low,m_levels[n]);
    else { highFlux=std::max(highFlux,delta); if(n<95) mid=std::max(mid,m_levels[n]); else high=std::max(high,m_levels[n]); }
  }
  const float rms=std::sqrt(m_squares/(Window*channels));
  const float target=std::min(1.0f,rms/.18f);
  m_features.loudness+=(target-m_features.loudness)*(target>m_features.loudness?m_loudAttack:m_loudRelease);
  m_bassWait=std::max(0.0f,m_bassWait-m_dt);
  m_transientWait=std::max(0.0f,m_transientWait-m_dt);
  // Measure the kick before the logarithmic display curve compresses a sustained bass line.
  // Count each FFT bin once. Several low display bars share the same frequency bin.
  float bassPower=0;
  const size_t lastBin=std::max<size_t>(1, (160*Window+m_rate/2)/m_rate);
  for(size_t bin=1;bin<=lastBin;++bin) bassPower+=power[bin];
  const float bass=std::sqrt(bassPower*normalization);
  const float rise=bass-m_lastBass;
  if(bass>1.28f*m_bassAverage+.012f && rise>.12f*m_bassAverage+.005f && m_bassWait==0)
  {
    ++m_features.bassSerial;
    m_features.bassHit=std::min(1.f,.24f+.74f*(bass-m_bassAverage)/(.1f+m_bassAverage));
    m_bassWait=.14f;
  }
  if(highFlux>.16f && std::max(mid,high)>.35f && m_transientWait==0)
  {
    ++m_features.transientSerial;
    // Store attack strength with the serial even when the next callback already holds silence.
    m_features.transientHit=std::min(1.f,highFlux*2.7f)*std::max(high,mid*.45f);
    m_transientWait=.105f;
  }
  m_lastBass=bass;
  m_bassAverage+=(bass-m_bassAverage)*m_bassFollow;
  m_held=(std::max(high,mid*.85f)>.50f && flux<.012f && rms>.012f)?m_held+m_dt:0;
  m_padHeld=(std::max(low,mid)>.40f && flux<.01f && rms>.008f)?m_padHeld+m_dt:0;
  m_features.bass=low; m_features.mid=mid; m_features.high=high;
  m_features.sustain=m_held>.4f?std::max(high,mid*.85f):0;
  m_features.pad=m_padHeld>.65f?std::max(low,mid):0;
  m_previous=m_levels;
}
}
