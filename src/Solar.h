#pragma once
#include "Spectrum.h"
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>
namespace starlight
{
void MakeNoise(std::array<uint8_t,64*64*4>& pixels);
// Corona turbulence: three noise octaves pre-summed into luminance (r octaves) and alpha (g octaves).
constexpr size_t TurbulenceSize=256;
std::vector<uint8_t> MakeTurbulence(const std::array<uint8_t,64*64*4>& noise);
enum class ColorMode { Palette = 0, Monochrome = 1, SingleAccent = 2 };
struct Settings
{
  std::array<float,3> accent{245.f/255,194.f/255,122.f/255}, accent2=accent;
  std::array<float,3> stop1{8.f/255,12.f/255,20.f/255}, stop2{17.f/255,25.f/255,35.f/255};
  std::array<float,3> stop3{245.f/255,194.f/255,122.f/255}, stop4{245.f/255,194.f/255,122.f/255};
  bool hasStops=false;
  ColorMode colorMode=ColorMode::Palette;
  bool lively=false;
  bool Apply(std::string_view name, std::string_view value);
  bool ApplyPaletteLine(std::string_view line);
  std::array<float,3> Heat(float temperature) const;
};
enum class EventKind { Prominence, Loop, Surge, Eruption, Flare };
struct Event
{
  EventKind kind=EventKind::Flare;
  float age=0, motion=0, life=0, angle=0, height=0, spread=0, tilt=0, seed=0, strength=0, release=0;
  bool held=false;
};
struct Point { float x,y; };
// Position in skin pixels. The other fields are unsigned normalised 16-bit values:
// s along the strip, side (0 left, 1 right), alpha, heat, two wrapped noise flows,
// the wrapped strip seed, and the flicker phase in turns.
struct RibbonVertex { float x,y; uint16_t s,side,alpha,heat,flow1,flow2,seed,flicker; };
struct SpriteVertex { float x,y,u,v,alpha,heat; };
class Solar
{
public:
  static constexpr size_t MaxEvents=24;
  // Ribbon strips draw in blocks of 16 segments: 17 cross-sections, 34 vertices, 96 indices.
  static constexpr size_t BlockSegments=16, BlockVertices=2*(BlockSegments+1), BlockIndices=6*BlockSegments;
  // An eruption is the widest event: 4 arches of 2 blocks and 4 rain strands of 1 block.
  static constexpr size_t MaxRibbonBlocks=MaxEvents*12, MaxRibbonVertices=MaxRibbonBlocks*BlockVertices;
  // Sprites are indexed quads: 4 vertices, 6 indices.
  static constexpr size_t MaxSprites=1152, MaxSpriteVertices=MaxSprites*4;
  explicit Solar(uint32_t seed=304733) { Reset(seed); }
  void Reset(uint32_t seed);
  void Update(float dt,const AudioFeatures& audio,const std::array<float,Spectrum::Bars>& levels,const Settings& settings);
  const auto& Events() const { return m_events; }
  const auto& Ribbons() const { return m_ribbons; }
  const auto& Sprites() const { return m_sprites; }
  const auto& Display() const { return m_display; }
  size_t RibbonCount() const { return m_nr; }
  size_t RibbonIndexCount() const { return m_nr/BlockVertices*BlockIndices; }
  size_t SpriteCount() const { return m_ns; }
  size_t SpriteIndexCount() const { return m_ns/4*6; }
  size_t ActiveCount() const;
  size_t Count(EventKind kind) const;
  float Time() const { return m_time; }
private:
  float Random();
  void Spawn(EventKind kind,float strength,bool held);
  void Geometry(const AudioFeatures& audio,const Settings& settings);
  void Strip(const std::array<Point,33>& points,size_t count,float width,float alpha,float heat,float clock,float seed,float speed,bool taper=false);
  void Sprite(Point centre,float rx,float ry,float alpha,float heat,float cosA=1,float sinA=0);
  std::array<Event,MaxEvents> m_events{};
  // Geometry() rewrites the used prefix every frame, so the pools skip value-initialisation.
  std::array<RibbonVertex,MaxRibbonVertices> m_ribbons;
  std::array<SpriteVertex,MaxSpriteVertices> m_sprites;
  std::array<float,Spectrum::Bars> m_display{};
  size_t m_nr=0,m_ns=0;
  uint32_t m_random=1;
  unsigned m_bassSerial=0,m_transientSerial=0;
  float m_time=0;
};
}
