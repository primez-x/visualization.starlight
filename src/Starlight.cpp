#include "Solar.h"
#include "Shaders.h"
#include <kodi/addon-instance/Visualization.h>
#include <GLES2/gl2.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <mutex>
#include <string>
#include <sys/stat.h>
namespace
{
GLuint Compile(GLenum type, const char* source)
{
  const GLuint shader = glCreateShader(type);
  glShaderSource(shader, 1, &source, nullptr);
  glCompileShader(shader);
  GLint ok = GL_FALSE;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  if (ok == GL_TRUE)
    return shader;
  std::array<char, 1024> message{};
  glGetShaderInfoLog(shader, message.size(), nullptr, message.data());
  kodi::Log(ADDON_LOG_ERROR, "Starlight shader compile failed: %s", message.data());
  glDeleteShader(shader);
  return 0;
}

class GLState
{
public:
  GLState()
  {
    glGetIntegerv(GL_ACTIVE_TEXTURE, &m_activeTexture);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &m_unpack);
    for(size_t n=0;n<2;++n) { glActiveTexture(GL_TEXTURE0+n); glGetIntegerv(GL_TEXTURE_BINDING_2D,&m_textures[n]); }
    glActiveTexture(m_activeTexture);
    glGetIntegerv(GL_CURRENT_PROGRAM, &m_program);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &m_buffer);
    const GLenum names[] = {GL_BLEND_SRC_RGB, GL_BLEND_DST_RGB, GL_BLEND_SRC_ALPHA,
                            GL_BLEND_DST_ALPHA, GL_BLEND_EQUATION_RGB, GL_BLEND_EQUATION_ALPHA};
    for (size_t n = 0; n < m_blend.size(); ++n)
      glGetIntegerv(names[n], &m_blend[n]);
    m_depth = glIsEnabled(GL_DEPTH_TEST);
    m_cull = glIsEnabled(GL_CULL_FACE);
    m_enabled = glIsEnabled(GL_BLEND);
    for (GLuint n = 0; n < m_attributes.size(); ++n)
    {
      auto& a = m_attributes[n];
      glGetVertexAttribiv(n, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &a.enabled);
      glGetVertexAttribiv(n, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &a.buffer);
      glGetVertexAttribiv(n, GL_VERTEX_ATTRIB_ARRAY_SIZE, &a.size);
      glGetVertexAttribiv(n, GL_VERTEX_ATTRIB_ARRAY_TYPE, &a.type);
      glGetVertexAttribiv(n, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &a.normalized);
      glGetVertexAttribiv(n, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &a.stride);
      glGetVertexAttribPointerv(n, GL_VERTEX_ATTRIB_ARRAY_POINTER, &a.pointer);
    }
  }
  ~GLState()
  {
    for (GLuint n = 0; n < m_attributes.size(); ++n)
    {
      const auto& a = m_attributes[n];
      glBindBuffer(GL_ARRAY_BUFFER, a.buffer);
      glVertexAttribPointer(n, a.size, a.type, a.normalized, a.stride, a.pointer);
      if (a.enabled) glEnableVertexAttribArray(n); else glDisableVertexAttribArray(n);
    }
    for(size_t n=0;n<2;++n) { glActiveTexture(GL_TEXTURE0+n); glBindTexture(GL_TEXTURE_2D,m_textures[n]); }
    glActiveTexture(m_activeTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT,m_unpack);
    glBindBuffer(GL_ARRAY_BUFFER, m_buffer);
    glUseProgram(m_program);
    glBlendFuncSeparate(m_blend[0], m_blend[1], m_blend[2], m_blend[3]);
    glBlendEquationSeparate(m_blend[4], m_blend[5]);
    if (m_depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (m_cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (m_enabled) glEnable(GL_BLEND); else glDisable(GL_BLEND);
  }
private:
  struct Attribute
  {
    GLint enabled, buffer, size, type, normalized, stride;
    void* pointer;
  };
  GLint m_program = 0, m_buffer = 0, m_activeTexture=GL_TEXTURE0, m_unpack=4;
  std::array<GLint,2> m_textures{};
  std::array<GLint, 6> m_blend{};
  std::array<Attribute, 4> m_attributes{};
  GLboolean m_depth = false, m_cull = false, m_enabled = false;
};

struct SettingsState
{
  std::mutex mutex;
  starlight::Settings value;
  std::string palettePath;
  time_t paletteSec = 0;
  long paletteNsec = 0;
  std::chrono::steady_clock::time_point lastPoll{};
  void ReadPaletteFile(bool force)
  {
    const auto now = std::chrono::steady_clock::now();
    if (!force && now - lastPoll < std::chrono::milliseconds(500))
      return;
    lastPoll = now;
    if (palettePath.empty())
      palettePath = kodi::addon::GetUserPath("palette.txt");
    if (palettePath.empty())
      return;
    struct stat st{};
    if (stat(palettePath.c_str(), &st) != 0)
      return;
    if (!force && st.st_mtim.tv_sec == paletteSec && st.st_mtim.tv_nsec == paletteNsec)
      return;
    std::ifstream input(palettePath);
    std::string line;
    if (!std::getline(input, line))
      return;
    std::lock_guard<std::mutex> guard(mutex);
    if (value.ApplyPaletteLine(line))
    {
      paletteSec = st.st_mtim.tv_sec;
      paletteNsec = st.st_mtim.tv_nsec;
    }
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
    if(!m_attempted) return;
    if(m_buffers[0] || m_buffers[1] || m_buffers[2]) glDeleteBuffers(3,m_buffers.data());
    if(m_textures[0] || m_textures[1]) glDeleteTextures(2,m_textures.data());
    for(const auto& p:m_programs) if(p.id) glDeleteProgram(p.id);
  }
  bool Start(int channels,int sampleRate,int,const std::string&) override
  {
    m_settings.Read();
    std::lock_guard<std::mutex> guard(m_mutex);
    m_reset=true;
    m_frame=Clock::now();
    m_audio=m_frame;
    m_started=m_spectrum.Reset(channels,sampleRate);
    return m_started;
  }
  void Stop() override
  {
    m_started=false;
  }
  void AudioData(const float* data,size_t count) override
  {
    std::lock_guard<std::mutex> guard(m_mutex);
    m_spectrum.Push(data,count); m_audio=Clock::now();
  }
  bool IsDirty() override { return m_started && Clock::now()-m_frame>=std::chrono::milliseconds(16); }
  void Render() override
  {
    if(!m_attempted)
    {
      m_attempted=true;
      const GLState initState;
      Initialize();
    }
    if(!m_ready || Width()<=0 || Height()<=0) return;
    const auto now=Clock::now();
    const float dt=std::clamp(std::chrono::duration<float>(now-m_frame).count(),0.0f,.1f);
    m_frame=now;
    std::array<float,starlight::Spectrum::Bars> levels;
    starlight::AudioFeatures audio;
    {
      std::lock_guard<std::mutex> guard(m_mutex);
      levels=m_spectrum.Levels(); audio=m_spectrum.Features();
      if(m_reset)
      {
        m_solar.Reset(static_cast<uint32_t>(now.time_since_epoch().count())); m_reset=false;
      }
      if(now-m_audio>std::chrono::milliseconds(200))
      {
        levels.fill(0);
        const auto bass=audio.bassSerial,transient=audio.transientSerial;
        audio={}; audio.bassSerial=bass; audio.transientSerial=transient;
      }
    }
    m_settings.ReadPaletteFile(false);
    starlight::Settings settings;
    { std::lock_guard<std::mutex> guard(m_settings.mutex); settings=m_settings.value; }
    m_solar.Update(dt,audio,levels,settings);
    const GLState state;
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD); glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,m_textures[0]);
    std::array<uint8_t,256> spectrum{};
    for(size_t n=0;n<256;++n)
    {
      const float position=(n+.5f)*160/256;
      const size_t first=static_cast<size_t>(position)%160,next=(first+1)%160;
      const float f=position-std::floor(position);
      spectrum[n]=static_cast<uint8_t>(255*(m_solar.Display()[first]*(1-f)+m_solar.Display()[next]*f));
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,256,1,GL_LUMINANCE,GL_UNSIGNED_BYTE,spectrum.data());
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,m_textures[1]);
    const float scale=std::min(Width(),Height());
    const float sx=scale/Width(),sy=scale/Height(),t=m_solar.Time();
    const auto bright=settings.Heat(.72f),mid=settings.Heat(.28f),hot=settings.Heat(1),cold=settings.Heat(0);
    const GLfloat palette[]={bright[0],bright[1],bright[2],1,
      mid[0],mid[1],mid[2],1,
      hot[0],hot[1],hot[2],1,cold[0],cold[1],cold[2],1};
    auto use=[&](size_t index)
    {
      const auto& p=m_programs[index]; glUseProgram(p.id);
      glUniform2f(p.scale,sx,sy); glUniform4fv(p.palette,4,palette);
    };
    use(0);
    const auto& corona=m_programs[0];
    const float rotation=t*.017f+.011f*std::sin(t*.37f)+.008f*std::sin(t*.11f);
    const float flow=t*.084f+.022f*std::sin(t*.51f);
    glUniform2f(corona.flow,-rotation-std::floor(-rotation),-flow-std::floor(-flow));
    glUniform1f(corona.bass,audio.bass);
    glUniform2f(corona.weather,1+.22f*std::sin(t*.28f)+.11f*std::sin(t*.71f),.66f+.34f*audio.loudness);
    std::array<GLfloat,16> spots{}; size_t spot=0;
    for(const auto& event:m_solar.Events())
      if(event.life>0 && (event.kind==starlight::EventKind::Flare || event.kind==starlight::EventKind::Eruption) && spot<4)
      { spots[spot*4]=event.angle; spots[spot*4+1]=std::exp(-event.age/.21f)*event.strength; ++spot; }
    glUniform4fv(corona.hotspots,4,spots.data());
    glBindBuffer(GL_ARRAY_BUFFER,m_buffers[0]);
    Attributes({2,0,0,0},2*sizeof(float)); glDrawArrays(GL_TRIANGLES,0,768);
    if(m_solar.RibbonCount())
    {
      use(1); glBindBuffer(GL_ARRAY_BUFFER,m_buffers[1]);
      glBufferSubData(GL_ARRAY_BUFFER,0,m_solar.RibbonCount()*sizeof(starlight::RibbonVertex),m_solar.Ribbons().data());
      Attributes({2,2,4,2},sizeof(starlight::RibbonVertex));
      glDrawArrays(GL_TRIANGLES,0,m_solar.RibbonCount());
    }
    if(m_solar.SpriteCount())
    {
      use(2); glBindBuffer(GL_ARRAY_BUFFER,m_buffers[2]);
      glBufferSubData(GL_ARRAY_BUFFER,0,m_solar.SpriteCount()*sizeof(starlight::SpriteVertex),m_solar.Sprites().data());
      Attributes({2,2,2,0},sizeof(starlight::SpriteVertex));
      glDrawArrays(GL_TRIANGLES,0,m_solar.SpriteCount());
    }
  }
private:
  static void Attributes(const std::array<GLint,4>& widths,GLsizei stride)
  {
    size_t offset=0;
    for(GLuint n=0;n<4;++n)
    {
      if(widths[n]) { glEnableVertexAttribArray(n); glVertexAttribPointer(n,widths[n],GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(offset*sizeof(float))); offset+=widths[n]; }
      else glDisableVertexAttribArray(n);
    }
  }
  bool Program(size_t index,const char* vertexSource,const char* fragmentSource,const std::array<const char*,4>& attributes)
  {
    const GLuint vertex=Compile(GL_VERTEX_SHADER,vertexSource),fragment=Compile(GL_FRAGMENT_SHADER,fragmentSource);
    if(!vertex || !fragment) { if(vertex) glDeleteShader(vertex); if(fragment) glDeleteShader(fragment); return false; }
    auto& p=m_programs[index]; p.id=glCreateProgram();
    glAttachShader(p.id,vertex); glAttachShader(p.id,fragment);
    for(GLuint n=0;n<4;++n) if(attributes[n]) glBindAttribLocation(p.id,n,attributes[n]);
    glLinkProgram(p.id); glDeleteShader(vertex); glDeleteShader(fragment);
    GLint ok=GL_FALSE; glGetProgramiv(p.id,GL_LINK_STATUS,&ok);
    if(!ok) { kodi::Log(ADDON_LOG_ERROR,"Starlight solar shader link failed"); return false; }
    glUseProgram(p.id);
    p.scale=glGetUniformLocation(p.id,"u_scale"); p.palette=glGetUniformLocation(p.id,"u_palette[0]");
    p.flow=glGetUniformLocation(p.id,"u_flow"); p.bass=glGetUniformLocation(p.id,"u_bass");
    p.weather=glGetUniformLocation(p.id,"u_weather"); p.hotspots=glGetUniformLocation(p.id,"u_hotspots[0]");
    glUniform1i(glGetUniformLocation(p.id,"u_spectrum"),0); glUniform1i(glGetUniformLocation(p.id,"u_noise"),1);
    return true;
  }
  void Initialize()
  {
    if(!Program(0,starlight::CoronaVertex,starlight::CoronaFragment,{"a_position",nullptr,nullptr,nullptr}) ||
       !Program(1,starlight::FilamentVertex,starlight::FilamentFragment,{"a_position","a_local","a_state","a_flow"}) ||
       !Program(2,starlight::PlasmaVertex,starlight::PlasmaFragment,{"a_position","a_local","a_life",nullptr})) return;
    std::array<float,768*2> ring{}; size_t vertex=0;
    for(size_t n=0;n<128;++n)
      for(size_t k:{0,1,2,2,1,3})
      {
        const float angle=6.28318530718f*(n+k/2)/128,radius=(k%2?326.f:180.f)/360;
        ring[vertex++]=std::cos(angle)*radius; ring[vertex++]=std::sin(angle)*radius;
      }
    glGenBuffers(3,m_buffers.data());
    glBindBuffer(GL_ARRAY_BUFFER,m_buffers[0]); glBufferData(GL_ARRAY_BUFFER,sizeof(ring),ring.data(),GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER,m_buffers[1]); glBufferData(GL_ARRAY_BUFFER,sizeof(m_solar.Ribbons()),nullptr,GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER,m_buffers[2]); glBufferData(GL_ARRAY_BUFFER,sizeof(m_solar.Sprites()),nullptr,GL_DYNAMIC_DRAW);
    std::array<uint8_t,64*64*4> noise{}; starlight::MakeNoise(noise);
    std::array<uint8_t,256> spectrum{}; glGenTextures(2,m_textures.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    for(size_t n=0;n<2;++n)
    {
      glActiveTexture(GL_TEXTURE0+n); glBindTexture(GL_TEXTURE_2D,m_textures[n]);
      glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
      const GLenum format=n?GL_RGBA:GL_LUMINANCE;
      glTexImage2D(GL_TEXTURE_2D,0,format,n?64:256,n?64:1,0,format,GL_UNSIGNED_BYTE,n?noise.data():spectrum.data());
    }
    m_ready=m_buffers[0] && m_buffers[1] && m_buffers[2] && m_textures[0] && m_textures[1];
  }
  struct Shader { GLuint id=0; GLint scale=-1,palette=-1,flow=-1,bass=-1,weather=-1,hotspots=-1; };
  using Clock=std::chrono::steady_clock;
  SettingsState& m_settings;
  std::mutex m_mutex;
  starlight::Spectrum m_spectrum;
  starlight::Solar m_solar;
  Clock::time_point m_frame{},m_audio{};
  std::array<Shader,3> m_programs{};
  std::array<GLuint,3> m_buffers{};
  std::array<GLuint,2> m_textures{};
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
    if(name=="intensity" || name=="color_mode")
      return m_settings.value.Apply(name,std::to_string(value.GetInt()))?ADDON_STATUS_OK:ADDON_STATUS_UNKNOWN;
    if(name!="theme_accent" && name!="theme_accent2" &&
       name!="theme_stop1" && name!="theme_stop2" && name!="theme_stop3" && name!="theme_stop4")
      return ADDON_STATUS_UNKNOWN;
    return m_settings.value.Apply(name,value.GetString())?ADDON_STATUS_OK:ADDON_STATUS_UNKNOWN;
  }
private:
  SettingsState m_settings;
};
}
ADDONCREATOR(Addon)
