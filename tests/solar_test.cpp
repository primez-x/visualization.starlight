#include "Solar.h"
#include "Spectrum.h"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>
// Failures: lost bass attacks, repeated sustained attacks, missed held tones,
// unbounded pools, expired events, seed drift, malformed colours, stale settings.
void Check(bool ok, const char* message) { if (!ok) { std::cerr << message << '\n'; std::exit(1); } }
int main()
{
  using namespace starlight;
  Settings settings;
  Check(settings.Apply("theme_accent", "1122aF"), "accept mixed-case hex");
  Check(std::abs(settings.accent[0]-17.f/255)<.001f && settings.accent[2]>.68f, "parse RGB channels");
  const auto saved=settings.accent;
  for (const char* bad : {"#123456", "12345", "1234567", "zz1122", " 123456"})
    Check(!settings.Apply("theme_accent",bad) && settings.accent==saved, "reject malformed colour atomically");
  Check(settings.Apply("theme_accent2","0044FF") && settings.Apply("intensity","1"), "apply live settings");
  Check(settings.lively && !settings.Apply("intensity","2"), "bound intensity");
  auto core=settings.Heat(1), tip=settings.Heat(.25f);
  Check(core[0]>.94f && core[1]>.94f && tip[2]>tip[0], "derive hot core and secondary tips");
  Check(settings.ApplyPaletteLine("0A0A12 7C3AED EC4899 22D3EE 0"), "apply 4-stop palette line");
  Check(settings.hasStops && settings.colorMode==ColorMode::Palette, "4-stop palette active");
  auto neonMid=settings.Heat(.28f), neonBright=settings.Heat(.72f), neonHot=settings.Heat(1.0f);
  Check(neonMid[2]>neonMid[1] && neonBright[0]>neonBright[1] && neonHot[2]>neonHot[0], "4-stop neon hue progression");
  Check(settings.Apply("color_mode","1") && settings.colorMode==ColorMode::Monochrome, "monochrome mode");
  auto mono=settings.Heat(.5f);
  Check(std::abs(mono[0]-mono[1])<.08f && std::abs(mono[1]-mono[2])<.12f, "monochrome stays neutral silver");
  Check(settings.Apply("color_mode","2") && settings.colorMode==ColorMode::SingleAccent, "single accent mode");
  Check(!settings.Apply("color_mode","3"), "reject invalid color_mode");
  Check(!settings.ApplyPaletteLine("0A0A12 7C3AED BADHEX 22D3EE 0") && settings.colorMode==ColorMode::SingleAccent, "reject malformed palette line atomically");
  settings.Apply("color_mode","0");
  Spectrum audio;
  audio.Reset(2,48000);
  std::vector<float> pcm(2048);
  auto feed=[&](float hz,float amplitude,int windows) {
    for (int w=0;w<windows;++w) {
      for (size_t n=0;n<1024;++n) pcm[n*2]=pcm[n*2+1]=amplitude*std::sin(6.2831853f*hz*n/48000);
      audio.Push(pcm.data(),pcm.size());
    }
  };
  feed(94,0,30); feed(94,.8f,1);
  Check(audio.Features().bassSerial>0 && audio.Features().bassHit>.4f, "detect bass onset after silence");
  const auto hits=audio.Features().bassSerial;
  feed(94,.8f,25);
  Check(audio.Features().bassSerial==hits, "held bass cannot retrigger hits");
  feed(6000,0,25); feed(6000,.7f,1);
  Check(audio.Features().transientSerial>0, "detect high transient");
  feed(6000,.7f,30);
  Check(audio.Features().sustain>.5f, "held high tone creates sustained arc cause");
  feed(6000,0,50);
  Check(audio.Features().sustain==0 && audio.Features().loudness<.05f, "silence ends held note and releases envelope");
  Solar first(123), second(123);
  AudioFeatures features{}; std::array<float,Spectrum::Bars> levels{}; levels[20]=1;
  features.loudness=.9f; features.bass=.9f; features.bassHit=.95f; features.bassSerial=1;
  first.Update(1.f/60,features,levels,settings); second.Update(1.f/60,features,levels,settings);
  Check(first.Count(EventKind::Eruption)+first.Count(EventKind::Flare)>0 && first.SpriteCount()>30*4, "bass hit maps to burst plus dense sparks");
  Check(first.Events()[0].angle==second.Events()[0].angle, "same seed preserves event detail");
  features.transientSerial=1; features.transientHit=.6f; features.sustain=.8f;
  first.Update(.02f,features,levels,settings);
  Check(first.Count(EventKind::Loop)>0 && first.Count(EventKind::Surge)>0, "held note and transient map to loop and surge");
  for (int n=0;n<1200;++n) {
    ++features.bassSerial; ++features.transientSerial;
    first.Update(1.f/60,features,levels,settings);
    Check(first.ActiveCount()<=Solar::MaxEvents && first.RibbonCount()<=Solar::MaxRibbonVertices && first.SpriteCount()<=Solar::MaxSpriteVertices,"fixed pool bounds under overload");
  }
  features={};
  for (int n=0;n<1500;++n) first.Update(1.f/60,features,levels,settings);
  Check(first.ActiveCount()==0, "no uncaused events and expired events leave pool");
  first.Reset(123); features.sustain=.8f; features.loudness=.6f;
  for(int n=0;n<1000;++n) first.Update(1.f/60,features,levels,settings);
  Check(first.Count(EventKind::Loop)==1,"hold arc for full note without repeated arc launches");
  features.sustain=0; first.Update(.02f,features,levels,settings);
  Check(first.Count(EventKind::Loop)==1,"note end drains arc before expiry");
  for(int n=0;n<300;++n) first.Update(1.f/60,features,levels,settings);
  Check(first.Count(EventKind::Loop)==0,"coronal rain ends after note release");
  Check(first.Display()[20]<.7f && first.Display()[19]>0,"angular smoothing distributes narrow energy");
  std::cout << "PASS: audio features, musical event mapping, pools, colours and live settings\n";
}
