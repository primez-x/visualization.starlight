#include "Solar.h"
#include <algorithm>
#include <cmath>
namespace starlight
{
namespace
{
constexpr float Pi=3.14159265359f, Tau=2*Pi;
float Smooth(float a,float b,float value) { const float x=std::clamp((value-a)/(b-a),0.0f,1.0f); return x*x*(3-2*x); }
// x - floor(x) equals fmod(x, 1) for x >= 0 and also wraps negative values into [0, 1).
float Wrap(float x) { return x-std::floor(x); }
uint16_t Unorm(float x) { return static_cast<uint16_t>(std::clamp(x,0.0f,1.0f)*65535+.5f); }
constexpr double SinTaylor(double x)
{
  double term=x, sum=x;
  for(int k=1;k<16;++k) { term*=-x*x/((2*k)*(2*k+1)); sum+=term; }
  return sum;
}
// sin(pi * n / 32). Strips with 17 cross-sections read every second entry.
constexpr std::array<float,33> MakeSinPi()
{
  std::array<float,33> table{};
  for(size_t n=1;n<32;++n) table[n]=static_cast<float>(SinTaylor(3.141592653589793*n/32));
  return table;
}
constexpr std::array<float,33> SinPi=MakeSinPi();
// Ribbon quads stop at |cross| = 0.90 and sprite quads at |local| = 0.83: the shaders
// reach zero alpha there, so the trimmed fragments never changed a pixel.
constexpr float RibbonReach=.90f, SpriteReach=.83f;
// Per-event arch terms shared by every strand and spark of one loop.
struct Arch
{
  struct Sample { float s, arch, bend, lift; };
  float angle, exponent, tilt, asym, detach, phase;
  explicit Arch(const Event& e)
    : angle(e.angle), exponent(.78f+e.seed*.45f), tilt(e.tilt+.018f*std::sin(e.motion*.7f+e.seed*19)),
      asym(.22f*std::sin(e.seed*17)), detach(e.kind==EventKind::Eruption?std::max(0.0f,e.age-e.release-.36f)*24:0),
      phase(e.motion+e.seed*11) {}
  Sample At(float s,float sine) const
  {
    const float arch=std::pow(std::max(0.0f,sine),exponent);
    return {s,arch,(tilt+.009f*std::sin(s*17+phase))*arch,detach>0?detach*std::sqrt(std::sqrt(arch)):0};
  }
  Point Place(const Sample& k,float turn,float height,float spread,float offset) const
  {
    const float a=angle+turn+(k.s-.5f)*spread+k.bend;
    const float r=186+offset+height*k.arch*(1+asym*(2*k.s-1))+k.lift;
    return {std::cos(a)*r,std::sin(a)*r};
  }
};
}
void MakeNoise(std::array<uint8_t,64*64*4>& pixels)
{
  uint32_t state=714920;
  for(size_t channel=0;channel<4;++channel)
  {
    const int size=channel==1?12:channel==2?16:8;
    std::array<float,256> grid{};
    for(int n=0;n<size*size;++n) { state^=state<<13; state^=state>>17; state^=state<<5; grid[n]=float(state>>24); }
    for(int y=0;y<64;++y) for(int x=0;x<64;++x)
    {
      const float u=float(x)*size/64,v=float(y)*size/64;
      const int ix=int(u),iy=int(v),jx=ix+1==size?0:ix+1,jy=iy+1==size?0:iy+1;
      const float fx=Smooth(0,1,u-ix),fy=Smooth(0,1,v-iy);
      const float a=grid[iy*size+ix],b=grid[iy*size+jx],c=grid[jy*size+ix],d=grid[jy*size+jx];
      pixels[(y*64+x)*4+channel]=static_cast<uint8_t>((a*(1-fx)+b*fx)*(1-fy)+(c*(1-fx)+d*fx)*fy);
    }
  }
}
std::vector<uint8_t> MakeTurbulence(const std::array<uint8_t,64*64*4>& noise)
{
  // Bilinear GL_REPEAT sample of the 64x64 noise texture, matching the former per-fragment corona lookups.
  auto sample=[&](size_t channel,float u,float v)
  {
    const float x=u*64-.5f,y=v*64-.5f,x0=std::floor(x),y0=std::floor(y),fx=x-x0,fy=y-y0;
    const int ix=int(x0)&63,iy=int(y0)&63,jx=(ix+1)&63,jy=(iy+1)&63;
    auto at=[&](int px,int py) { return float(noise[(py*64+px)*4+channel]); };
    return ((at(ix,iy)*(1-fx)+at(jx,iy)*fx)*(1-fy)+(at(ix,jy)*(1-fx)+at(jx,jy)*fx)*fy)/255;
  };
  std::vector<uint8_t> pixels(TurbulenceSize*TurbulenceSize*2);
  for(size_t y=0;y<TurbulenceSize;++y) for(size_t x=0;x<TurbulenceSize;++x)
  {
    const float u=(x+.5f)/TurbulenceSize,v=(y+.5f)/TurbulenceSize;
    for(size_t channel=0;channel<2;++channel)
    {
      const float value=sample(channel,u,v)*.57f+sample(channel,u*2+.23f,v*2+.47f)*.29f+sample(channel,u*4+.61f,v*4+.13f)*.14f;
      pixels[(y*TurbulenceSize+x)*2+channel]=static_cast<uint8_t>(std::clamp(value,0.0f,1.0f)*255+.5f);
    }
  }
  return pixels;
}
namespace
{
bool ParseHex6(std::string_view value,std::array<float,3>& out)
{
  if(value.size()!=6) return false;
  unsigned rgb=0;
  for(char c:value)
  {
    unsigned digit;
    if(c>='0' && c<='9') digit=c-'0';
    else if(c>='a' && c<='f') digit=c-'a'+10;
    else if(c>='A' && c<='F') digit=c-'A'+10;
    else return false;
    rgb=rgb*16+digit;
  }
  out={float((rgb>>16)&255)/255.f,float((rgb>>8)&255)/255.f,float(rgb&255)/255.f};
  return true;
}
std::array<float,3> Mix(const std::array<float,3>& a,const std::array<float,3>& b,float t)
{
  return {a[0]*(1-t)+b[0]*t,a[1]*(1-t)+b[1]*t,a[2]*(1-t)+b[2]*t};
}
std::array<float,3> LiftCoronaStop(const std::array<float,3>& base,const std::array<float,3>& fallback,float minPeak,float maxPeak)
{
  float peak=std::max(base[0],std::max(base[1],base[2]));
  std::array<float,3> color=peak<0.14f?Mix(base,fallback,0.48f):base;
  peak=std::max(0.001f,std::max(color[0],std::max(color[1],color[2])));
  const float target=std::clamp(peak,minPeak,maxPeak);
  const float scale=target/peak;
  return {std::clamp(color[0]*scale,0.f,1.f),std::clamp(color[1]*scale,0.f,1.f),std::clamp(color[2]*scale,0.f,1.f)};
}
}
bool Settings::Apply(std::string_view name,std::string_view value)
{
  if(name=="intensity")
  {
    if(value!="0" && value!="1") return false;
    lively=value=="1"; return true;
  }
  if(name=="color_mode")
  {
    if(value=="0") { colorMode=ColorMode::Palette; return true; }
    if(value=="1") { colorMode=ColorMode::Monochrome; return true; }
    if(value=="2") { colorMode=ColorMode::SingleAccent; return true; }
    return false;
  }
  std::array<float,3> parsed{};
  if(!ParseHex6(value,parsed)) return false;
  if(name=="theme_accent") { accent=parsed; if(!hasStops) stop3=parsed; return true; }
  if(name=="theme_accent2") { accent2=parsed; if(!hasStops) { stop2=parsed; stop4=parsed; } return true; }
  if(name=="theme_stop1") { stop1=parsed; hasStops=true; return true; }
  if(name=="theme_stop2") { stop2=parsed; hasStops=true; return true; }
  if(name=="theme_stop3") { stop3=parsed; accent=parsed; hasStops=true; return true; }
  if(name=="theme_stop4") { stop4=parsed; accent2=parsed; hasStops=true; return true; }
  return false;
}
bool Settings::ApplyPaletteLine(std::string_view line)
{
  std::array<std::string_view,5> tokens{};
  size_t count=0, pos=0;
  while(pos<line.size() && count<5)
  {
    while(pos<line.size() && (line[pos]==' ' || line[pos]=='\t' || line[pos]=='\r' || line[pos]=='\n')) ++pos;
    if(pos>=line.size()) break;
    const size_t start=pos;
    while(pos<line.size() && line[pos]!=' ' && line[pos]!='\t' && line[pos]!='\r' && line[pos]!='\n') ++pos;
    tokens[count++]=line.substr(start,pos-start);
  }
  if(count<4) return false;
  std::array<float,3> s1{}, s2{}, s3{}, s4{};
  if(!ParseHex6(tokens[0],s1) || !ParseHex6(tokens[1],s2) || !ParseHex6(tokens[2],s3) || !ParseHex6(tokens[3],s4))
    return false;
  ColorMode mode=colorMode;
  if(count>=5)
  {
    if(tokens[4]=="0") mode=ColorMode::Palette;
    else if(tokens[4]=="1") mode=ColorMode::Monochrome;
    else if(tokens[4]=="2") mode=ColorMode::SingleAccent;
    else return false;
  }
  stop1=s1; stop2=s2; stop3=s3; stop4=s4;
  accent=s3; accent2=s4; hasStops=true; colorMode=mode;
  return true;
}
std::array<float,3> Settings::Heat(float t) const
{
  constexpr std::array<float,3> frost{.957f,.969f,.984f};
  std::array<float,3> cold{}, mid{}, bright{}, hot{};
  if(colorMode==ColorMode::Monochrome)
  {
    cold={.18f,.20f,.24f};
    mid={.46f,.50f,.57f};
    bright={.80f,.84f,.90f};
    hot=frost;
  }
  else if(colorMode==ColorMode::SingleAccent)
  {
    const auto base=LiftCoronaStop(stop3,frost,.55f,1.0f);
    cold={base[0]*.28f,base[1]*.28f,base[2]*.28f};
    mid={base[0]*.68f,base[1]*.68f,base[2]*.68f};
    bright=base;
    hot=Mix(base,frost,.72f);
  }
  else if(hasStops)
  {
    cold=LiftCoronaStop(stop1,stop2,.24f,.58f);
    mid=LiftCoronaStop(stop2,stop3,.42f,.92f);
    bright=LiftCoronaStop(stop3,stop4,.58f,1.0f);
    hot=Mix(LiftCoronaStop(stop4,frost,.75f,1.0f),frost,.32f);
  }
  else
  {
    cold=LiftCoronaStop(accent2,accent,.26f,.56f);
    mid=LiftCoronaStop(accent2,accent,.48f,.88f);
    bright=LiftCoronaStop(accent,frost,.62f,1.0f);
    hot=frost;
  }
  const float s1=Smooth(0,.28f,t), s2=Smooth(.28f,.72f,t), s3=Smooth(.73f,1,t);
  std::array<float,3> out{};
  for(size_t n=0;n<3;++n)
  {
    float c=cold[n]*(1-s1)+mid[n]*s1;
    c=c*(1-s2)+bright[n]*s2;
    out[n]=c*(1-s3)+hot[n]*s3;
  }
  return out;
}
void Solar::Reset(uint32_t seed)
{
  m_events={}; m_display={}; m_random=seed?seed:1; m_nr=m_ns=0;
  m_bassSerial=m_transientSerial=0; m_time=0;
}
float Solar::Random()
{
  m_random^=m_random<<13; m_random^=m_random>>17; m_random^=m_random<<5;
  return (m_random>>8)*(1.0f/16777216);
}
size_t Solar::ActiveCount() const { size_t count=0; for(const auto& e:m_events) count+=e.life>0; return count; }
size_t Solar::Count(EventKind kind) const { size_t count=0; for(const auto& e:m_events) count+=e.life>0 && e.kind==kind; return count; }
void Solar::Spawn(EventKind kind,float strength,bool held)
{
  auto free=std::find_if(m_events.begin(),m_events.end(),[](const auto& e){return e.life<=0;});
  if(free==m_events.end())
  {
    // Keep held notes; replace the oldest released event under dense music.
    for(auto candidate=m_events.begin();candidate!=m_events.end();++candidate)
      if(!candidate->held && (free==m_events.end() || candidate->age>free->age)) free=candidate;
    if(free==m_events.end()) return;
  }
  auto& e=*free; e={}; e.kind=kind; e.held=held;
  e.life=kind==EventKind::Prominence?9:kind==EventKind::Loop?4:kind==EventKind::Surge?.8f:kind==EventKind::Eruption?3.6f:1.8f;
  e.angle=Random()*Tau; e.seed=Random(); e.tilt=(Random()-.5f)*.4f;
  e.strength=strength; e.height=(42+Random()*46)*(.65f+.55f*strength);
  e.spread=.35f+Random()*.5f; e.release=.8f+Random()*.5f;
  if(kind==EventKind::Prominence) { e.height*=.6f; e.spread*=1.35f; }
}
void Solar::Update(float dt,const AudioFeatures& audio,const std::array<float,Spectrum::Bars>& levels,const Settings& settings)
{
  dt=std::clamp(std::isfinite(dt)?dt:0.0f,0.0f,.1f);
  m_time=std::fmod(m_time+dt,4096.0f);
  const float attack=1-std::exp(-dt/.035f),release=1-std::exp(-dt/.18f);
  for(size_t n=0;n<levels.size();++n)
  {
    const float target=(levels[(n+159)%160]+2*levels[n]+levels[(n+1)%160])*.25f;
    m_display[n]+=(target-m_display[n])*(target>m_display[n]?attack:release);
  }
  if(audio.bassSerial!=m_bassSerial)
  {
    m_bassSerial=audio.bassSerial;
    const bool big=audio.bassHit>.5f;
    Spawn(big && Random()<.9f?EventKind::Eruption:EventKind::Flare,audio.bassHit,false);
  }
  if(audio.transientSerial!=m_transientSerial)
  {
    m_transientSerial=audio.transientSerial;
    Spawn(EventKind::Surge,audio.transientHit,false);
  }
  bool loop=false,pad=false;
  for(const auto& e:m_events) if(e.life>0 && e.held) { loop|=e.kind==EventKind::Loop; pad|=e.kind==EventKind::Prominence; }
  if(audio.sustain>0 && !loop) Spawn(EventKind::Loop,audio.sustain,true);
  if(audio.pad>0 && !pad) Spawn(EventKind::Prominence,audio.pad,true);
  for(auto& e:m_events)
  {
    if(e.life<=0) continue;
    e.motion=std::fmod(e.motion+dt,64.0f);
    const float hold=e.kind==EventKind::Loop?audio.sustain:e.kind==EventKind::Prominence?audio.pad:0;
    if(e.held && hold>0) { e.age=std::min(e.age+dt,1.5f); e.strength=hold; }
    else
    {
      if(e.held) { e.held=false; e.age=e.kind==EventKind::Loop?2.0f:6.0f; }
      e.age+=dt;
      if(e.age>=e.life) e.life=0;
    }
  }
  Geometry(audio,settings);
}
void Solar::Strip(const std::array<Point,33>& points,size_t count,float width,float alpha,float heat,float clock,float seed,float speed,bool taper)
{
  const size_t blocks=(count-1)/BlockSegments;
  if(alpha<.001f || m_nr+blocks*BlockVertices>m_ribbons.size()) return;
  // Wrap noise flows and the flicker phase on the CPU; GLES mediump keeps only small values exact.
  const uint16_t a=Unorm(alpha),seedU=Unorm(Wrap(seed)),flicker=Unorm(Wrap((clock*15+seed*19)/Tau));
  const uint16_t flow1=Unorm(Wrap(seed-clock*speed)),flow2=Unorm(Wrap(seed-clock*speed*.64f));
  const size_t stride=32/(count-1);
  for(size_t n=0;n<count;++n)
  {
    const auto p=points[n],before=points[n?n-1:0],after=points[std::min(n+1,count-1)];
    const float dx=after.x-before.x,dy=after.y-before.y,norm=std::max(.001f,std::sqrt(dx*dx+dy*dy));
    const float s=float(n)/(count-1),arch=SinPi[n*stride];
    const float w=width*(taper?1-.52f*arch:1)*RibbonReach/norm;
    const uint16_t sU=Unorm(s),heatU=Unorm(heat+(taper?.32f*(1-arch):0));
    const RibbonVertex left{p.x+dy*w,p.y-dx*w,sU,0,a,heatU,flow1,flow2,seedU,flicker};
    const RibbonVertex right{p.x-dy*w,p.y+dx*w,sU,65535,a,heatU,flow1,flow2,seedU,flicker};
    m_ribbons[m_nr++]=left; m_ribbons[m_nr++]=right;
    // A block boundary inside the strip ends one block and starts the next.
    if(n%BlockSegments==0 && n>0 && n+1<count) { m_ribbons[m_nr++]=left; m_ribbons[m_nr++]=right; }
  }
}
void Solar::Sprite(Point p,float rx,float ry,float alpha,float heat,float c,float s)
{
  if(alpha<.001f || m_ns+4>m_sprites.size()) return;
  const float ax=rx*SpriteReach,ay=ry*SpriteReach;
  for(size_t k=0;k<4;++k)
  {
    const float x=k%2?1.f:-1.f,y=k/2?1.f:-1.f;
    m_sprites[m_ns++]={p.x+x*ax*c-y*ay*s,p.y+x*ax*s+y*ay*c,x*SpriteReach,y*SpriteReach,alpha,heat};
  }
}
void Solar::Geometry(const AudioFeatures& audio,const Settings& settings)
{
  m_nr=m_ns=0;
  for(const auto& e:m_events)
  {
    if(e.life<=0) continue;
    const float life=Smooth(0,.3f,e.age)*(1-Smooth(e.life*.64f,e.life,e.age));
    const float alpha=life*e.strength*(.7f+.3f*audio.loudness), height=e.height*(.86f+.19f*audio.bass)*(settings.lively?1.1f:.88f);
    const float ce=std::cos(e.angle),se=std::sin(e.angle);
    std::array<Point,33> points{};
    if(e.kind==EventKind::Loop || e.kind==EventKind::Eruption || e.kind==EventKind::Prominence)
    {
      const bool quiet=e.kind==EventKind::Prominence;
      const float after=e.kind==EventKind::Eruption?std::max(0.0f,e.age-e.release):0;
      const float fade=e.kind==EventKind::Eruption?1-Smooth(.1f,1.8f,after):1;
      // Strands and sparkles stay below alpha*fade; faded loops emit nothing visible.
      if(alpha*fade>=.001f)
      {
        const Arch arch(e);
        std::array<Arch::Sample,33> samples;
        for(size_t n=0;n<33;++n) samples[n]=arch.At(float(n)/32,SinPi[n]);
        const float rise=height*Smooth(0,.55f,e.age)*(1+after*.5f);
        for(int j=0;j<(quiet?5:4);++j)
        {
          const float turn=quiet?(j-2)*e.spread*.18f:0,h=rise*(quiet?.75f:1-j*.047f),spread=e.spread*(quiet?.30f:1-j*.045f);
          for(size_t n=0;n<33;++n) points[n]=arch.Place(samples[n],turn,h,spread,j*1.4f);
          Strip(points,33,quiet?9:20+j*1.1f,alpha*fade*(quiet?.7f:.75f-j*.08f),quiet?.33f:.47f,e.motion,e.seed+j*.11f,quiet?.07f:.19f,!quiet);
        }
        if(!quiet)
        {
          for(int j=0;j<12;++j)
          {
            const float elapsed=e.age-j*.219f-e.seed*.73f;
            if(elapsed<0) continue;
            const float phase=Wrap(elapsed/(.8f+(j%3)*.24f));
            const float s=.5f+(j%2?-1:1)*.49f*std::pow(phase,1.7f);
            const auto p=arch.Place(arch.At(s,std::sin(Pi*s)),0,height*(1+after*.5f),e.spread,0);
            Sprite(p,6.3f,3.1f,alpha*fade*Smooth(0,.12f,phase)*(1-Smooth(.85f,1,phase)),.78f,-se,ce);
          }
        }
      }
      const float cloud=after>0?alpha*Smooth(0,.25f,after)*(1-Smooth(1.1f,2.5f,after)):0;
      if(cloud>=.001f)
      {
        for(int j=0;j<14;++j)
        {
          const float seed=Wrap(e.seed+j*.618034f),angle=e.angle+e.tilt+(seed-.5f)*.59f;
          const float c=std::cos(angle),s=std::sin(angle),r=186+(42+seed*27)*after-5*after*after;
          const Point p{c*r,s*r};
          Sprite(p,15+after*(8+seed*5),9+after*10,cloud*.22f,-1,c,s);
          Sprite(p,4,3,cloud*.5f,.25f,c,s);
          if(j<4)
          {
            const float along=25+after*29,bow=9+after*13;
            for(size_t n=0;n<17;++n) { const float t=float(n)/16-.5f,lift=SinPi[2*n]*bow; points[n]={p.x-s*t*along+c*lift,p.y+c*t*along+s*lift}; }
            Strip(points,17,3+after*2,cloud*.42f,.34f,after,e.seed+j*.15f,.16f);
          }
        }
      }
    }
    if(e.kind==EventKind::Surge)
    {
      for(int j=0;j<3;++j)
      {
        const float angle=e.angle+(j-1)*.032f,phase=e.age/e.life,reach=4*height*(.64f+j*.17f)*phase*(1-phase);
        const float c=std::cos(angle),s=std::sin(angle);
        for(size_t n=0;n<17;++n) { const float t=float(n)/16,r=185+t*reach,side=e.tilt*reach*t*std::sqrt(t)+std::sin(t*11+e.age*8)*1.5f*t; points[n]={c*r-s*side,s*r+c*side}; }
        Strip(points,17,5-j*.5f,alpha,.68f,e.motion,e.seed+j*.1f,.55f,true);
        Sprite(points[15],3.8f,3.8f,alpha*.78f,.7f);
      }
    }
    // Every spark spray has a bass or transient cause; no free-running emitters.
    if(e.kind==EventKind::Eruption || e.kind==EventKind::Flare || e.kind==EventKind::Surge)
    {
      const bool transient=e.kind==EventKind::Surge;
      const int sparks=transient?7:(settings.lively?18:12)+int((settings.lively?48:36)*e.strength);
      for(int j=0;j<sparks;++j)
      {
        const float seed=Wrap(e.seed+j*.618034f),span=1.05f+seed*.7f;
        if(e.age>=span) continue;
        const float angle=e.angle+(seed-.5f)*.8f+e.tilt*e.age,r=190+(44+seed*50)*e.age;
        const float a=Smooth(0,.035f,e.age)*std::pow(1-e.age/span,1.2f)*e.strength;
        Sprite({std::cos(angle)*r,std::sin(angle)*r},4+seed*4,4+seed*4,a,j%7==0?1:.25f);
      }
      if(!transient)
      {
        const float flash=std::exp(-e.age/.21f)*(1-std::exp(-e.age/.023f))*e.strength;
        Sprite({ce*186,se*186},11,27,flash*.68f,.85f,ce,se);
        Sprite({ce*191,se*191},22,46,flash*.26f,-1,ce,se);
      }
    }
  }
}
}
