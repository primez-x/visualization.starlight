#pragma once
#include "Spectrum.h"
#include <array>
#include <cstdint>
#include <string_view>
namespace starlight
{
void MakeNoise(std::array<uint8_t,64*64*4>& pixels);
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
struct RibbonVertex { float x,y,s,cross,alpha,heat,speed,pad,clock,seed; };
struct SpriteVertex { float x,y,u,v,alpha,heat; };
class Solar
{
public:
  static constexpr size_t MaxEvents=24, MaxRibbonVertices=48000, MaxSpriteVertices=6912;
  explicit Solar(uint32_t seed=304733) { Reset(seed); }
  void Reset(uint32_t seed);
  void Update(float dt,const AudioFeatures& audio,const std::array<float,Spectrum::Bars>& levels,const Settings& settings);
  const auto& Events() const { return m_events; }
  const auto& Ribbons() const { return m_ribbons; }
  const auto& Sprites() const { return m_sprites; }
  const auto& Display() const { return m_display; }
  size_t RibbonCount() const { return m_nr; }
  size_t SpriteCount() const { return m_ns; }
  size_t ActiveCount() const;
  size_t Count(EventKind kind) const;
  float Time() const { return m_time; }
private:
  struct Point { float x,y; };
  float Random();
  void Spawn(EventKind kind,float strength,bool held);
  void Geometry(const AudioFeatures& audio,const Settings& settings);
  Point LoopPoint(const Event& e,float s,float height,float spread,float offset=0) const;
  void Strip(const std::array<Point,33>& points,size_t count,float width,float alpha,float heat,float clock,float seed,float speed,bool taper=false);
  void Sprite(Point centre,float rx,float ry,float alpha,float heat,float angle=0);
  std::array<Event,MaxEvents> m_events{};
  std::array<RibbonVertex,MaxRibbonVertices> m_ribbons{};
  std::array<SpriteVertex,MaxSpriteVertices> m_sprites{};
  std::array<float,Spectrum::Bars> m_display{};
  size_t m_nr=0,m_ns=0;
  uint32_t m_random=1;
  unsigned m_bassSerial=0,m_transientSerial=0;
  float m_time=0;
};
}
