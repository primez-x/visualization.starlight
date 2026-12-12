#include "Music.h"
#include "Shaders.h"
#include "Solar.h"
#include <kodi/addon-instance/Visualization.h>
#include <GLES2/gl2.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
namespace
{
// Kodi's ApplyStateBlock() restores blending, scissor and texture unit 0 after Render().
// Depth test keeps the saved value; the other touched state returns to Kodi's GUI defaults.
class GLScope
{
public:
  GLScope() : m_depth(glIsEnabled(GL_DEPTH_TEST)) {}
  GLScope(const GLScope&)=delete;
  GLScope& operator=(const GLScope&)=delete;
  ~GLScope()
  {
    for(GLuint n=0;n<4;++n) glDisableVertexAttribArray(n);
    glBindBuffer(GL_ARRAY_BUFFER,0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,0);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,0);
    glUseProgram(0);
    glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ONE_MINUS_DST_ALPHA,GL_ONE);
    if(m_depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
  }
private:
  GLboolean m_depth;
};

struct SettingsState
{
  std::mutex mutex;
  starlight::Settings value;
  // Heat ramp stops for the shaders: bright, mid, hot, cold.
  std::array<GLfloat,16> palette{};
  // Render() copies the settings only after a change.
  std::atomic<unsigned> revision{0};
  std::string palettePath, paletteDir;
  time_t paletteSec = 0;
  long paletteNsec = 0;
  int notify=-1, watch=-1;
  std::chrono::steady_clock::time_point lastPoll{};
  SettingsState() { Changed(); }
  SettingsState(const SettingsState&)=delete;
  SettingsState& operator=(const SettingsState&)=delete;
  ~SettingsState() { if(notify>=0) close(notify); }
  // Call with the mutex held after value changes.
  void Changed()
  {
    constexpr float temperatures[]={.72f,.28f,1,0};
    for(size_t n=0;n<4;++n)
    {
      const auto c=value.Heat(temperatures[n]);
      palette[n*4]=c[0]; palette[n*4+1]=c[1]; palette[n*4+2]=c[2]; palette[n*4+3]=1;
    }
    revision.fetch_add(1,std::memory_order_release);
  }
  // True when palette.txt may have changed. Sets bypassMtime on an active inotify event.
  bool PaletteEvent(bool& bypassMtime)
  {
    bypassMtime=false;
    if(notify<0)
    {
      notify=inotify_init1(IN_NONBLOCK|IN_CLOEXEC);
      if(notify<0) return true;
    }
    if(watch<0)
    {
      watch=inotify_add_watch(notify,paletteDir.c_str(),IN_CLOSE_WRITE|IN_MOVED_TO|IN_DELETE|IN_ATTRIB|IN_DELETE_SELF|IN_MOVE_SELF);
      // A change before the watch started needs one mtime check.
      return true;
    }
    bool changed=false;
    alignas(inotify_event) char buffer[4096];
    for(ssize_t size;(size=read(notify,buffer,sizeof(buffer)))>0;)
      for(ssize_t offset=0;offset<size;)
      {
        const auto* event=reinterpret_cast<const inotify_event*>(buffer+offset);
        if(event->mask&IN_Q_OVERFLOW)
        {
          changed=true;
          bypassMtime=true;
        }
        else if(event->wd==watch && event->mask&(IN_IGNORED|IN_DELETE_SELF|IN_MOVE_SELF))
        {
          // The folder moved or vanished: drop the watch; the next poll adds a new one.
          changed=true;
          bypassMtime=true;
          if(!(event->mask&IN_IGNORED)) inotify_rm_watch(notify,watch);
          watch=-1;
        }
        else if(event->len && std::strcmp(event->name,"palette.txt")==0)
        {
          changed=true;
          if(event->mask&(IN_CLOSE_WRITE|IN_MOVED_TO))
            bypassMtime=true;
        }
        offset+=sizeof(inotify_event)+event->len;
      }
    return changed;
  }
  void ReadPaletteFile(bool force)
  {
    const auto now = std::chrono::steady_clock::now();
    if (!force && now - lastPoll < std::chrono::milliseconds(500))
      return;
    lastPoll = now;
    if (palettePath.empty())
    {
      paletteDir = kodi::addon::GetUserPath();
      palettePath = kodi::addon::GetUserPath("palette.txt");
    }
    bool bypassMtime = false;
    const bool event = PaletteEvent(bypassMtime);
    if (!force && !event)
      return;
    struct stat st{};
    if (stat(palettePath.c_str(), &st) != 0)
      return;
    if (!force && !bypassMtime && st.st_mtim.tv_sec == paletteSec && st.st_mtim.tv_nsec == paletteNsec)
      return;
    std::ifstream input(palettePath);
    std::string line;
    if (!std::getline(input, line))
      return;
    // Record the mtime once a line is read, so malformed content is read once per change.
    paletteSec = st.st_mtim.tv_sec;
    paletteNsec = st.st_mtim.tv_nsec;
    std::lock_guard<std::mutex> guard(mutex);
    if (value.ApplyPaletteLine(line))
      Changed();
  }
  void Read()
  {
    const auto accent = kodi::addon::GetSettingString("theme_accent","F5C27A");
    const auto accent2 = kodi::addon::GetSettingString("theme_accent2","F5C27A");
    const auto stop1 = kodi::addon::GetSettingString("theme_stop1","");
    const auto stop2 = kodi::addon::GetSettingString("theme_stop2","");
    const auto stop3 = kodi::addon::GetSettingString("theme_stop3","");
    const auto stop4 = kodi::addon::GetSettingString("theme_stop4","");
    const int colorMode = kodi::addon::GetSettingInt("color_mode",0);
    const bool lively = kodi::addon::GetSettingInt("intensity",0)==1;
    {
      std::lock_guard<std::mutex> guard(mutex);
      value.Apply("theme_accent",accent);
      value.Apply("theme_accent2",accent2);
      if(!stop1.empty()) value.Apply("theme_stop1",stop1);
      if(!stop2.empty()) value.Apply("theme_stop2",stop2);
      if(!stop3.empty()) value.Apply("theme_stop3",stop3);
      if(!stop4.empty()) value.Apply("theme_stop4",stop4);
      value.Apply("color_mode",std::to_string(colorMode));
      value.lively=lively;
      Changed();
    }
    ReadPaletteFile(true);
  }
};
class Starlight final : public kodi::addon::CInstanceVisualization
{
public:
  Starlight(const kodi::addon::IInstanceInfo& instance,SettingsState& settings)
    : CInstanceVisualization(instance),m_settings(settings)
  {
    m_frame=Clock::now();
    m_audio=m_frame;
  }
  ~Starlight() override
  {
    if(m_orbit) m_api->destroy(m_orbit);
    if(m_library) dlclose(m_library);
    if(!m_attempted || m_api) return;
    glDeleteBuffers(m_buffers.size(),m_buffers.data());
    glDeleteTextures(m_textures.size(),m_textures.data());
    for(const auto& p:m_programs) if(p.id) glDeleteProgram(p.id);
  }
  bool Start(int channels,int sampleRate,int,const std::string&) override
  {
    m_settings.Read();
    bool started=false;
    {
      std::lock_guard<std::mutex> audio(m_audioMutex);
      started=m_spectrum.Reset(channels,sampleRate);
      std::lock_guard<std::mutex> guard(m_mutex);
      m_levels.fill(0); m_features={};
      m_reset=true;
      m_audio=Clock::now();
    }
    m_frame=Clock::now();
    m_started=started;
    return m_started;
  }
  void Stop() override
  {
    // Kodi can issue Stop and Start together on a track change. Keep the camera and GPU state until destruction.
    m_started=false;
  }
  void AudioData(const float* data,size_t count) override
  {
    // Analysis runs under the audio lock only; Render() waits at most for the snapshot copy.
    std::lock_guard<std::mutex> audio(m_audioMutex);
    const bool analysed=m_spectrum.Push(data,count);
    const auto now=Clock::now();
    std::lock_guard<std::mutex> guard(m_mutex);
    if(analysed) { m_levels=m_spectrum.Levels(); m_features=m_spectrum.Features(); }
    m_audio=now;
  }
  // Kodi paces the GUI to the display refresh; a started instance redraws every frame.
  bool IsDirty() override { return m_started; }
  void Render() override
  {
    if(!m_started || Width()<=0 || Height()<=0 || (m_attempted && !m_ready)) return;
    const bool wide=Width()>Height()*1.25f;
    if(wide)
    {
      GLboolean opaque=GL_FALSE;
      glGetBooleanv(GL_DEPTH_WRITEMASK,&opaque);
      if(opaque) return;
    }
    // One state scope covers lazy initialisation and the first frame.
    const GLScope scope;
    if(!m_attempted)
    {
      m_attempted=true;
      if(wide) OpenEngine(); else Initialize();
      if(!m_ready) return;
    }
    const auto now=Clock::now();
    const float dt=std::clamp(std::chrono::duration<float>(now-m_frame).count(),0.0f,.1f);
    m_frame=now;
    std::array<float,starlight::Spectrum::Bars> levels;
    starlight::AudioFeatures audio;
    bool reset=false,silent=false;
    {
      std::lock_guard<std::mutex> guard(m_mutex);
      levels=m_levels; audio=m_features;
      reset=m_reset; m_reset=false;
      silent=now-m_audio>std::chrono::milliseconds(200);
    }
    if(silent)
    {
      levels.fill(0);
      const auto bass=audio.bassSerial,transient=audio.transientSerial;
      audio={}; audio.bassSerial=bass; audio.transientSerial=transient;
    }
    m_settings.ReadPaletteFile(false);
    bool uniforms=false;
    if(m_settings.revision.load(std::memory_order_acquire)!=m_revision)
    {
      std::lock_guard<std::mutex> guard(m_settings.mutex);
      m_config=m_settings.value; m_palette=m_settings.palette;
      m_revision=m_settings.revision.load(std::memory_order_relaxed);
      uniforms=true;
    }
    if(m_api)
    {
      if(!m_orbit)
        m_orbit=m_api->create(m_data.c_str(),m_cache.c_str(),static_cast<uint32_t>(now.time_since_epoch().count()));
      const StarlightAudio input{audio.bass,audio.high,audio.loudness,audio.bassHit,audio.transientHit,
                                 audio.bassSerial,audio.transientSerial,m_config.lively?1.35f:1.f};
      const char* error=m_orbit?m_api->draw(m_orbit,&input,m_palette.data(),dt,reset):"cannot create the music orbit";
      if(error)
      {
        kodi::Log(ADDON_LOG_ERROR,"Starlight orbit: %s",error);
        m_ready=false;
      }
      return;
    }
    if(reset) m_solar->Reset(static_cast<uint32_t>(now.time_since_epoch().count()));
    m_solar->Update(dt,audio,levels,m_config);
    const float size=std::min(Width(),Height()),sx=size/Width(),sy=size/Height();
    if(sx!=m_scale[0] || sy!=m_scale[1]) { m_scale={sx,sy}; uniforms=true; }
    if(uniforms)
      for(const auto& p:m_programs)
      {
        glUseProgram(p.id); glUniform2f(p.scale,sx,sy); glUniform4fv(p.palette,4,m_palette.data());
      }
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD); glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
    std::array<uint8_t,256> spectrum;
    const auto& display=m_solar->Display();
    for(unsigned n=0;n<spectrum.size();++n)
    {
      // Texel centre (n + 0.5) * 160 / 256 in exact 1/512 steps.
      const unsigned position=(2*n+1)*160,first=position>>9,next=first+1==display.size()?0:first+1;
      const float f=(position&511)*(1.0f/512);
      spectrum[n]=static_cast<uint8_t>(255*(display[first]*(1-f)+display[next]*f));
    }
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,m_textures[SpectrumTexture]);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,256,1,GL_LUMINANCE,GL_UNSIGNED_BYTE,spectrum.data());
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,m_textures[TurbulenceTexture]);
    const float t=m_solar->Time();
    const auto& corona=m_programs[0];
    glUseProgram(corona.id);
    const float rotation=t*.017f+.011f*std::sin(t*.37f)+.008f*std::sin(t*.11f);
    const float flow=t*.084f+.022f*std::sin(t*.51f);
    glUniform2f(corona.flow,-rotation-std::floor(-rotation),-flow-std::floor(-flow));
    glUniform2f(corona.weather,1+.22f*std::sin(t*.28f)+.11f*std::sin(t*.71f),.66f+.34f*audio.loudness);
    std::array<GLfloat,16> spots{}; size_t spot=0;
    for(const auto& event:m_solar->Events())
      if(spot<4 && event.life>0 && (event.kind==starlight::EventKind::Flare || event.kind==starlight::EventKind::Eruption))
      {
        // Dormant flares leave the slots to active ones.
        const float intensity=std::exp(-event.age/.21f)*event.strength;
        if(intensity<=.005f) continue;
        spots[spot*4]=std::cos(event.angle); spots[spot*4+1]=std::sin(event.angle); spots[spot*4+2]=intensity; ++spot;
      }
    glUniform4fv(corona.hotspots,4,spots.data());
    glBindBuffer(GL_ARRAY_BUFFER,m_buffers[CoronaBuffer]);
    Layout({{2,GL_FLOAT,GL_FALSE,0},{1,GL_FLOAT,GL_FALSE,2*sizeof(float)}},3*sizeof(float));
    glDrawArrays(GL_TRIANGLE_STRIP,0,CoronaVertices);
    const size_t ribbons=m_solar->RibbonCount(),sprites=m_solar->SpriteCount();
    if(!ribbons && !sprites) return;
    // A three-slot ring keeps each upload away from buffers that earlier frames still read.
    m_slot=(m_slot+1)%Ring;
    glBindTexture(GL_TEXTURE_2D,m_textures[NoiseTexture]);
    if(ribbons)
    {
      using starlight::RibbonVertex;
      glUseProgram(m_programs[1].id);
      glBindBuffer(GL_ARRAY_BUFFER,m_buffers[RibbonRing+m_slot]);
      glBufferSubData(GL_ARRAY_BUFFER,0,ribbons*sizeof(RibbonVertex),m_solar->Ribbons().data());
      Layout({{2,GL_FLOAT,GL_FALSE,0},{4,GL_UNSIGNED_SHORT,GL_TRUE,offsetof(RibbonVertex,s)},
              {4,GL_UNSIGNED_SHORT,GL_TRUE,offsetof(RibbonVertex,flow1)}},sizeof(RibbonVertex));
      glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,m_buffers[RibbonIndices]);
      glDrawElements(GL_TRIANGLES,m_solar->RibbonIndexCount(),GL_UNSIGNED_SHORT,nullptr);
    }
    if(sprites)
    {
      using starlight::SpriteVertex;
      glUseProgram(m_programs[2].id);
      glBindBuffer(GL_ARRAY_BUFFER,m_buffers[SpriteRing+m_slot]);
      glBufferSubData(GL_ARRAY_BUFFER,0,sprites*sizeof(SpriteVertex),m_solar->Sprites().data());
      Layout({{2,GL_FLOAT,GL_FALSE,0},{2,GL_FLOAT,GL_FALSE,offsetof(SpriteVertex,u)},
              {2,GL_FLOAT,GL_FALSE,offsetof(SpriteVertex,alpha)}},sizeof(SpriteVertex));
      glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,m_buffers[SpriteIndices]);
      glDrawElements(GL_TRIANGLES,m_solar->SpriteIndexCount(),GL_UNSIGNED_SHORT,nullptr);
    }
  }
private:
  void OpenEngine()
  {
    // Load the installed dependency once. Kodi and the music control share the same module and asset tree.
    const std::string root=kodi::addon::GetAddonPath("../screensaver.starlight/");
    m_library=dlopen((root+"screensaver.starlight.so").c_str(),RTLD_NOW|RTLD_LOCAL);
    const auto entry=m_library?reinterpret_cast<decltype(&StarlightMusicV1)>(dlsym(m_library,"StarlightMusicV1")):nullptr;
    if(!entry)
    {
      kodi::Log(ADDON_LOG_ERROR,"Starlight needs screensaver.starlight 4.1 or later: %s",dlerror());
      return;
    }
    m_api=entry();
    m_data=root+"resources/data/";
    m_cache=kodi::addon::GetUserPath("shader-cache/");
    m_ready=true;
  }
  struct Attribute { GLint size; GLenum type; GLboolean normalized; size_t offset; };
  static void Layout(std::initializer_list<Attribute> attributes,GLsizei stride)
  {
    GLuint n=0;
    for(const auto& a:attributes)
    {
      glEnableVertexAttribArray(n);
      glVertexAttribPointer(n,a.size,a.type,a.normalized,stride,reinterpret_cast<const void*>(a.offset));
      ++n;
    }
    for(;n<4;++n) glDisableVertexAttribArray(n);
  }
  bool Programs()
  {
    struct Source { const char* vertex; const char* fragment; std::array<const char*,3> attributes; };
    const std::array<Source,3> sources{{
      {starlight::CoronaVertex,starlight::CoronaFragment,{"a_position","a_band",nullptr}},
      {starlight::FilamentVertex,starlight::FilamentFragment,{"a_position","a_local","a_flow"}},
      {starlight::PlasmaVertex,starlight::PlasmaFragment,{"a_position","a_local","a_life"}}}};
    // Submit every compile and link before the first status query, so the driver can overlap them.
    std::array<GLuint,6> shaders{};
    for(size_t n=0;n<sources.size();++n)
    {
      shaders[n*2]=glCreateShader(GL_VERTEX_SHADER);
      shaders[n*2+1]=glCreateShader(GL_FRAGMENT_SHADER);
      glShaderSource(shaders[n*2],1,&sources[n].vertex,nullptr);
      glShaderSource(shaders[n*2+1],1,&sources[n].fragment,nullptr);
      glCompileShader(shaders[n*2]);
      glCompileShader(shaders[n*2+1]);
    }
    for(size_t n=0;n<sources.size();++n)
    {
      auto& p=m_programs[n]; p.id=glCreateProgram();
      glAttachShader(p.id,shaders[n*2]); glAttachShader(p.id,shaders[n*2+1]);
      for(GLuint a=0;a<3;++a) if(sources[n].attributes[a]) glBindAttribLocation(p.id,a,sources[n].attributes[a]);
      glLinkProgram(p.id);
    }
    bool ok=true;
    for(const GLuint shader:shaders)
    {
      GLint status=GL_FALSE; glGetShaderiv(shader,GL_COMPILE_STATUS,&status);
      if(status!=GL_TRUE)
      {
        std::array<char,1024> message{};
        glGetShaderInfoLog(shader,message.size(),nullptr,message.data());
        kodi::Log(ADDON_LOG_ERROR,"Starlight shader compile failed: %s",message.data());
        ok=false;
      }
      glDeleteShader(shader);
    }
    for(auto& p:m_programs)
    {
      GLint status=GL_FALSE; glGetProgramiv(p.id,GL_LINK_STATUS,&status);
      if(status!=GL_TRUE) { kodi::Log(ADDON_LOG_ERROR,"Starlight solar shader link failed"); ok=false; continue; }
      glUseProgram(p.id);
      p.scale=glGetUniformLocation(p.id,"u_scale"); p.palette=glGetUniformLocation(p.id,"u_palette[0]");
      p.flow=glGetUniformLocation(p.id,"u_flow"); p.weather=glGetUniformLocation(p.id,"u_weather");
      p.hotspots=glGetUniformLocation(p.id,"u_hotspots[0]");
      glUniform1i(glGetUniformLocation(p.id,"u_spectrum"),0);
      glUniform1i(glGetUniformLocation(p.id,"u_noise"),1);
      glUniform1i(glGetUniformLocation(p.id,"u_turbulence"),1);
    }
    glReleaseShaderCompiler();
    return ok;
  }
  void Initialize()
  {
    using starlight::Solar;
    if(!Programs()) return;
    m_solar=std::make_unique<Solar>();
    // Annulus strip from radius 180 to 317.5: the 128-gon edges stay outside radius 317, where alpha ends.
    std::array<float,CoronaVertices*3> ring{};
    for(size_t n=0,v=0;n<=128;++n)
    {
      const float angle=6.28318530718f*(n%128)/128,band=.25f-n/128.f;
      for(const float radius:{180.f/360,317.5f/360})
      {
        ring[v++]=std::cos(angle)*radius; ring[v++]=std::sin(angle)*radius; ring[v++]=band;
      }
    }
    glGenBuffers(m_buffers.size(),m_buffers.data());
    glBindBuffer(GL_ARRAY_BUFFER,m_buffers[CoronaBuffer]); glBufferData(GL_ARRAY_BUFFER,sizeof(ring),ring.data(),GL_STATIC_DRAW);
    for(size_t slot=0;slot<Ring;++slot)
    {
      glBindBuffer(GL_ARRAY_BUFFER,m_buffers[RibbonRing+slot]); glBufferData(GL_ARRAY_BUFFER,sizeof(m_solar->Ribbons()),nullptr,GL_DYNAMIC_DRAW);
      glBindBuffer(GL_ARRAY_BUFFER,m_buffers[SpriteRing+slot]); glBufferData(GL_ARRAY_BUFFER,sizeof(m_solar->Sprites()),nullptr,GL_DYNAMIC_DRAW);
    }
    // Quad q of a group starts at cross-section pair q: ribbon blocks hold 16 quads, sprites 1.
    auto quads=[](size_t count,size_t perGroup,size_t groupVertices)
    {
      std::vector<uint16_t> indices; indices.reserve(count*6);
      for(size_t q=0;q<count;++q)
      {
        const size_t base=q/perGroup*groupVertices+q%perGroup*2;
        for(const size_t k:{0,1,2,2,1,3}) indices.push_back(static_cast<uint16_t>(base+k));
      }
      return indices;
    };
    const auto ribbonIndices=quads(Solar::MaxRibbonBlocks*Solar::BlockSegments,Solar::BlockSegments,Solar::BlockVertices);
    const auto spriteIndices=quads(Solar::MaxSprites,1,4);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,m_buffers[RibbonIndices]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,ribbonIndices.size()*sizeof(uint16_t),ribbonIndices.data(),GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,m_buffers[SpriteIndices]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,spriteIndices.size()*sizeof(uint16_t),spriteIndices.data(),GL_STATIC_DRAW);
    std::array<uint8_t,64*64*4> noise{}; starlight::MakeNoise(noise);
    const auto turbulence=starlight::MakeTurbulence(noise);
    const std::array<uint8_t,256> spectrum{};
    glGenTextures(m_textures.size(),m_textures.data());
    auto texture=[&](size_t index,GLenum format,GLsizei width,GLsizei height,const uint8_t* pixels)
    {
      glBindTexture(GL_TEXTURE_2D,m_textures[index]);
      glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
      glTexImage2D(GL_TEXTURE_2D,0,format,width,height,0,format,GL_UNSIGNED_BYTE,pixels);
    };
    // Every row is a multiple of 8 bytes, so any GL_UNPACK_ALIGNMENT reads the rows correctly.
    glActiveTexture(GL_TEXTURE0);
    texture(SpectrumTexture,GL_LUMINANCE,256,1,spectrum.data());
    texture(NoiseTexture,GL_RGBA,64,64,noise.data());
    texture(TurbulenceTexture,GL_LUMINANCE_ALPHA,starlight::TurbulenceSize,starlight::TurbulenceSize,turbulence.data());
    m_ready=std::all_of(m_buffers.begin(),m_buffers.end(),[](GLuint id){return id!=0;}) &&
            std::all_of(m_textures.begin(),m_textures.end(),[](GLuint id){return id!=0;});
  }
  static constexpr size_t Ring=3, CoronaVertices=258;
  enum : size_t { CoronaBuffer, RibbonIndices, SpriteIndices, RibbonRing, SpriteRing=RibbonRing+Ring, BufferCount=SpriteRing+Ring };
  enum : size_t { SpectrumTexture, NoiseTexture, TurbulenceTexture, TextureCount };
  struct Shader { GLuint id=0; GLint scale=-1,palette=-1,flow=-1,weather=-1,hotspots=-1; };
  using Clock=std::chrono::steady_clock;
  SettingsState& m_settings;
  void* m_library=nullptr;
  void* m_orbit=nullptr;
  const StarlightMusic* m_api=nullptr;
  std::string m_data,m_cache;
  // Lock order: m_audioMutex, then m_mutex. Render() takes m_mutex only.
  std::mutex m_audioMutex;
  std::mutex m_mutex;
  starlight::Spectrum m_spectrum;
  std::array<float,starlight::Spectrum::Bars> m_levels{};
  starlight::AudioFeatures m_features{};
  std::unique_ptr<starlight::Solar> m_solar;
  starlight::Settings m_config;
  std::array<GLfloat,16> m_palette{};
  unsigned m_revision=0;
  std::array<float,2> m_scale{};
  Clock::time_point m_frame{},m_audio{};
  std::array<Shader,3> m_programs{};
  std::array<GLuint,BufferCount> m_buffers{};
  std::array<GLuint,TextureCount> m_textures{};
  size_t m_slot=0;
  bool m_ready=false,m_reset=false,m_attempted=false,m_started=false;
};
class Addon final : public kodi::addon::CAddonBase
{
public:
  ADDON_STATUS CreateInstance(const kodi::addon::IInstanceInfo& instance,KODI_ADDON_INSTANCE_HDL& handle) override
  {
    if(!instance.IsType(ADDON_INSTANCE_VISUALIZATION)) return ADDON_STATUS_NOT_IMPLEMENTED;
    handle=new Starlight(instance,m_settings); return ADDON_STATUS_OK;
  }
  ADDON_STATUS SetSetting(const std::string& name,const kodi::addon::CSettingValue& value) override
  {
    std::lock_guard<std::mutex> guard(m_settings.mutex);
    bool applied=false;
    if(name=="intensity" || name=="color_mode")
      applied=m_settings.value.Apply(name,std::to_string(value.GetInt()));
    else if(name=="theme_accent" || name=="theme_accent2" ||
            name=="theme_stop1" || name=="theme_stop2" || name=="theme_stop3" || name=="theme_stop4")
      applied=m_settings.value.Apply(name,value.GetString());
    if(!applied) return ADDON_STATUS_UNKNOWN;
    m_settings.Changed();
    return ADDON_STATUS_OK;
  }
private:
  SettingsState m_settings;
};
}
ADDONCREATOR(Addon)
