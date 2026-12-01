#pragma once
#include <array>
#include <cstddef>
#include <complex>

namespace starlight
{
struct AudioFeatures
{
  float bass=0, mid=0, high=0, loudness=0, sustain=0, pad=0;
  float bassHit=0, transientHit=0;
  unsigned bassSerial=0, transientSerial=0;
};

class Spectrum
{
public:
  static constexpr size_t Window = 1024;
  static constexpr size_t Bars = 160;
  bool Reset(int channels, int sampleRate);
  void Push(const float* samples, size_t count);
  const std::array<float, Bars>& Levels() const { return m_levels; }
  const AudioFeatures& Features() const { return m_features; }
private:
  void Analyse();
  AudioFeatures m_features{};
  std::array<float, Bars> m_previous{};
  float m_dt=0, m_bassAverage=0, m_bassWait=0, m_transientWait=0, m_held=0, m_padHeld=0;
  int m_channels = 0;
  size_t m_used = 0;
  std::array<float, Window * 8> m_pcm{};
  std::array<float, Window> m_window{};
  std::array<std::complex<float>, Window> m_fft{};
  std::array<std::complex<float>, Window / 2> m_roots{};
  std::array<size_t, Window> m_reverse{};
  std::array<size_t, Bars> m_first{}, m_last{};
  std::array<float, Bars> m_levels{};
};
}
