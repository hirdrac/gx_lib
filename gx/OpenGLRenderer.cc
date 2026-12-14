//
// gx/OpenGLRenderer.cc
// Copyright (C) 2026 Richard Bradley
//

// TODO: add blur transparency shader
// TODO: separate render thread
//   - thread for OpenGL, glfwMakeContextCurrent(), glfwGetProcAddress(),
//     glfwSwapInterval(), glfwSwapBuffers() calls
// TODO: init param to determine which shaders to create
// TODO: SDF glyph shader
// TODO: combine viewT & projT for DrawCmd::camera?
// TODO: support glPolygonOffset() ?

#include "OpenGLRenderer.hh"
#include "WindowImpl.hh"
#include "DrawList.hh"
#include "Image.hh"
#include "Color.hh"
#include "Logger.hh"
#include "GLProgram.hh"
#include "GLBuffer.hh"
#include "GLVertexArray.hh"
#include "GLUniform.hh"
#include "GLTexture.hh"
#include "GLFramebuffer.hh"
#include "GLRenderbuffer.hh"
#include "OpenGL.hh"
#include "Assert.hh"
#include "Print.hh"
#include "Time.hh"
#include <vector>
#include <unordered_map>
#include <mutex>
#include <cstring>
using namespace gx;


namespace {
  // **** Helper Functions ****
  [[nodiscard]] const char* getGLString(GLenum name)
  {
    const char* val = reinterpret_cast<const char*>(glGetString(name));
    return val ? val : "ERROR";
  }

  template<int VER>
  [[nodiscard]] constexpr const char* shaderHeader()
  {
    if constexpr (VER < 42) {
      return "#version 330 core\n";
    } else if constexpr (VER < 43) {
      return "#version 420 core\n";
    } else if constexpr (VER < 45) {
      return "#version 430 core\n";
    } else {
      return "#version 450 core\n";
    }
  }

  template<int VER, class... SrcArgs>
  [[nodiscard]] GLShader makeVertexShader(SrcArgs... src)
  {
    GLShader vshader;
    if (!vshader.init(GL_VERTEX_SHADER, shaderHeader<VER>(), src...)) {
      GX_LOG_ERROR("vertex shader error: ", vshader.infoLog());
      GX_LOG_ERROR("shader src: ", src...);
      return {};
    }
    return vshader;
  }

  template<int VER, class... SrcArgs>
  [[nodiscard]] GLShader makeFragmentShader(SrcArgs... src)
  {
    GLShader fshader;
    if (!fshader.init(GL_FRAGMENT_SHADER, shaderHeader<VER>(), src...)) {
      GX_LOG_ERROR("fragment shader error: ", fshader.infoLog());
      GX_LOG_ERROR("shader src: ", src...);
      return {};
    }
    return fshader;
  }

  template<class... Shader>
  [[nodiscard]] GLProgram makeProgram(const Shader&... shaders)
  {
    if (!(shaders && ...)) { return {}; }

    GLProgram prog;
    if (!prog.init(shaders...)) {
      GX_LOG_ERROR("program link error: ", prog.infoLog());
      return {};
    }
    return prog;
  }

  [[nodiscard]] std::pair<uint32_t,uint32_t> calcVSize(const DrawList& dl)
  {
    uint32_t vsize2 = 0, vsize3 = 0;
    const Value* d    = dl.data();
    const Value* dEnd = d + dl.size();

    while (d < dEnd) {
      const DrawCmd cmd{d->uval};
      switch (cmd) {
        case DrawCmd::noop:         d += 1; break;
        case DrawCmd::framebuffer:  d += 2; break;
        case DrawCmd::viewport:     d += 5; break;
        case DrawCmd::viewportFull: d += 1; break;
        case DrawCmd::color:        d += 2; break;
        case DrawCmd::texture:      d += 2; break;
        case DrawCmd::lineWidth:    d += 2; break;
        case DrawCmd::modColor:     d += 5; break;
        case DrawCmd::capabilities: d += 2; break;
        case DrawCmd::clearView:    d += 5; break;

        // 2D
        case DrawCmd::line2:        d += 5;  vsize2 += 2; break;
        case DrawCmd::line2C:       d += 7;  vsize2 += 2; break;
        case DrawCmd::lineStart2:   d += 3;  break;
        case DrawCmd::lineTo2:      d += 3;  vsize2 += 2; break;
        case DrawCmd::lineStart2C:  d += 4;  break;
        case DrawCmd::lineTo2C:     d += 4;  vsize2 += 2; break;
        case DrawCmd::triangle2:    d += 7;  vsize2 += 3; break;
        case DrawCmd::triangle2T:   d += 13; vsize2 += 3; break;
        case DrawCmd::triangle2C:   d += 10; vsize2 += 3; break;
        case DrawCmd::triangle2TC:  d += 16; vsize2 += 3; break;
        case DrawCmd::quad2:        d += 9;  vsize2 += 6; break;
        case DrawCmd::quad2T:       d += 17; vsize2 += 6; break;
        case DrawCmd::quad2C:       d += 13; vsize2 += 6; break;
        case DrawCmd::quad2TC:      d += 21; vsize2 += 6; break;
        case DrawCmd::rectangle:    d += 5;  vsize2 += 6; break;
        case DrawCmd::rectangleT:   d += 9;  vsize2 += 6; break;

        // 3D
        case DrawCmd::normal:       d += 2; break;
        case DrawCmd::camera:       d += 33; break;
        case DrawCmd::ambient:      d += 4; break;
        case DrawCmd::light:        d += 7; break;
        case DrawCmd::clearLights:  d += 1; break;

        case DrawCmd::line3:        d += 7;  vsize3 += 2; break;
        case DrawCmd::line3C:       d += 9;  vsize3 += 2; break;
        case DrawCmd::lineStart3:   d += 4;  break;
        case DrawCmd::lineTo3:      d += 4;  vsize3 += 2; break;
        case DrawCmd::lineStart3C:  d += 5;  break;
        case DrawCmd::lineTo3C:     d += 5;  vsize3 += 2; break;
        case DrawCmd::triangle3:    d += 10; vsize3 += 3; break;
        case DrawCmd::triangle3T:   d += 16; vsize3 += 3; break;
        case DrawCmd::triangle3C:   d += 13; vsize3 += 3; break;
        case DrawCmd::triangle3TC:  d += 19; vsize3 += 3; break;
        case DrawCmd::triangle3CN:  d += 16; vsize3 += 3; break;
        case DrawCmd::triangle3TCN: d += 22; vsize3 += 3; break;
        case DrawCmd::quad3:        d += 13; vsize3 += 6; break;
        case DrawCmd::quad3T:       d += 21; vsize3 += 6; break;
        case DrawCmd::quad3C:       d += 17; vsize3 += 6; break;
        case DrawCmd::quad3TC:      d += 25; vsize3 += 6; break;
        case DrawCmd::quad3CN:      d += 21; vsize3 += 6; break;
        case DrawCmd::quad3TCN:     d += 29; vsize3 += 6; break;

        default:
          d = dEnd; // stop reading at first invalid cmd
          GX_LOG_ERROR("unknown DrawCmd value: ", cmd);
          break;
      }
    }

    GX_ASSERT(d == dEnd);
    return {vsize2, vsize3};
  }

  void setCullFace(int cap)
  {
    const bool cw = cap & CULL_CW;
    const bool ccw = cap & CULL_CCW;
    // front face set to clockwise in renderFrame()
    if (cw && ccw) {
      GX_GLCALL(glCullFace, GL_FRONT_AND_BACK);
    } else if (cw) {
      GX_GLCALL(glCullFace, GL_FRONT);
    } else if (ccw) {
      GX_GLCALL(glCullFace, GL_BACK);
    }
  }

  // Value iterator reading helper functions
  [[nodiscard]] int32_t ival(const Value*& ptr) {
    return (ptr++)->ival; }
  [[nodiscard]] uint32_t uval(const Value*& ptr) {
    return (ptr++)->uval; }
  [[nodiscard]] float fval(const Value*& ptr) {
    return (ptr++)->fval; }
  [[nodiscard]] Vec2 fval2(const Value*& ptr) {
    return {fval(ptr), fval(ptr)}; }
  [[nodiscard]] Vec3 fval3(const Value*& ptr) {
    return {fval(ptr), fval(ptr), fval(ptr)}; }
  [[nodiscard]] Vec4 fval4(const Value*& ptr) {
    return {fval(ptr), fval(ptr), fval(ptr), fval(ptr)}; }
  [[nodiscard]] Mat4 fval16(const Value*& ptr) {
    Mat4 m{INIT_NONE};
    std::memcpy(m.data(), ptr, sizeof(float)*16); ptr += 16;
    return m;
  }

  [[nodiscard]] constexpr Mat4 orthoProjection(int width, int height)
  {
    // simple orthogonal projection to OpenGL screen coordinates
    //  x:[0 width] => x:[-1  1]
    //  y:[0 height]   y:[ 1 -1]
    return {
      2.0f / float(width), 0, 0, 0,
      0, -2.0f / float(height), 0, 0,
        // negative value flips vertical direction for OpenGL
      0, 0, 1, 0,
      -1, 1, 0, 1};
  }

  [[nodiscard]] GLint calcMinFilter(const TextureParams& p)
  {
    // GL_TEXTURE_MIN_FILTER
    if (p.minFilter == FilterType::unspecified) { return 0; }

    switch (p.mipFilter) {
      case FilterType::linear:
        return (p.minFilter == FilterType::linear)
          ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST;
      case FilterType::nearest:
        return (p.minFilter == FilterType::linear)
          ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST;
      default:
        return (p.minFilter == FilterType::linear) ? GL_LINEAR : GL_NEAREST;
    }
  }

  [[nodiscard]] GLint calcMagFilter(const TextureParams& p)
  {
    // GL_TEXTURE_MAG_FILTER
    switch (p.magFilter) {
      case FilterType::linear:  return GL_LINEAR;
      case FilterType::nearest: return GL_NEAREST;
      default:             return 0;
    }
  }

  [[nodiscard]] GLint glWrapType(WrapType wt)
  {
    switch (wt) {
      case WrapType::clampToEdge:       return GL_CLAMP_TO_EDGE;
      case WrapType::clampToBorder:     return GL_CLAMP_TO_BORDER;
      case WrapType::mirroredRepeat:    return GL_MIRRORED_REPEAT;
      case WrapType::repeat:            return GL_REPEAT;
      case WrapType::mirrorClampToEdge: return GL_MIRROR_CLAMP_TO_EDGE;
      default:                          return 0;
    }
  }
}


// **** OpenGLRenderer ****
namespace gx { template<int VER> class OpenGLRenderer; }

template<int VER>
class gx::OpenGLRenderer final : public gx::Renderer
{
 public:
  OpenGLRenderer() { _opData.reserve(256); }

  // gx::Renderer methods
  bool init(WindowImpl* impl) override;
  bool setSwapInterval(int interval) override;
  bool setFramebufferSize(int width, int height) override;
  TextureHandle newTexture(const TextureParams& params) override;
  bool setSubImage(
    TextureID id, int offsetX, int offsetY, const Image& img) override;
  void freeTexture(TextureID id) override;
  void draw(std::span<const DrawList*> lists) override;
  void renderFrame(int64_t usecTime) override;

 private:
  static constexpr int SHADER_COUNT = 7;
  struct Shader {
    GLProgram prog;
    GLUniform1i texUnit;

    template<class... Shader>
    void init(const Shader&... shaders) {
      prog = makeProgram(shaders...);
      prog.setUniformBlockBinding(prog.getUniformBlockIndex("ub0"), 0);
      texUnit = prog.getUniformLocation("texUnit");
    }

    void use() { prog.use(); }
  };
  Shader _sp[SHADER_COUNT];

  GLBuffer<VER> _uniformBuf;
  struct LightData { Vec4 pos, color; };
  struct UniformData {
    // NOTE: for std140 layout, alignment of array types must be 16 bytes
    Mat4 cameraT{INIT_IDENTITY}; // viewT * projT
    Vec4 modColor{1.0f, 1.0f, 1.0f, 1.0f};
    Vec3 ambient{1.0f, 1.0f, 1.0f};
    uint32_t lightCount = 0;

    constexpr static std::size_t MAX_LIGHTS = 4;
    LightData lights[MAX_LIGHTS];
  };

  GLVertexArray<VER> _vao2, _vao3;
  GLBuffer<VER> _vbo;
  int _lastVAO = 0;

  void set2DMode(int32_t cap) {
    if (_lastVAO != 2) {
      _vao2.bind();
      _lastVAO = 2;
    }

    cap &= BLEND; // only BLEND is allowed for 2D
    if (_lastGLCap != cap) { setGLCapabilities(cap); }
  }

  void set3DMode(int32_t cap) {
    if (_lastVAO != 3) {
      _vao3.bind();
      _lastVAO = 3;
    }

    if (_lastGLCap != cap) { setGLCapabilities(cap); }
  }

  struct TextureEntry {
    GLTexture2D<VER> tex;
    int channels = 0;
    int unit = -1;
    bool mipmap = false;
  };
  std::unordered_map<TextureID,TextureEntry> _textures;

  enum GLOperation : uint32_t {
    OP_null,

    // set uniform data
    OP_cameraT,         // <OP val*16> (17)
    OP_modColor,        // <OP r g b a> (5)
    OP_ambient,         // <OP r g b> (4)
    OP_light,           // <OP pos(x y z) color(r g b)> (7)
    OP_clearLights,     // <OP> (1)

    // set GL state
    OP_framebuffer,     // <OP id> (2)
    OP_viewport,        // <OP x y w h> (5)
    OP_viewportFull,    // <OP> (1)
    OP_capabilities,    // <OP cap> (2)
    OP_lineWidth,       // <OP width> (2)
    OP_clearColor,      // <OP r g b a> (5)

    // draw
    OP_clear,           // <OP mask> (2)
    OP_drawLines2D,     // <OP first count> (3)
    OP_drawTriangles2D, // <OP first count texID> (4)
    OP_drawLines3D,     // <OP first count> (3)
    OP_drawTriangles3D, // <OP first count texID> (4)
  };

  Mat4 _orthoT;
  std::vector<Value> _opData;
  GLOperation _lastOp = OP_null;
  int32_t _first2 = 0, _first3 = 0;
  int _lastGLCap = -1; // current GL capability state
  std::mutex _glMutex;

  // 2D vertex type & functions
  struct Vertex2D {
    float x, y, s, t;  // pos, tex coords
    uint32_t c;        // color
  };
  static_assert(sizeof(Vertex2D) == 20);
  static_assert(alignof(Vertex2D) == 4);
  Vertex2D* _v2ptr = nullptr;

  void addVertex2D(Vec2 pt, uint32_t c) {
    *_v2ptr++ = {pt.x,pt.y, 0.0f,0.0f, c}; }
  void addVertex2D(Vec2 pt, Vec2 tx, uint32_t c) {
    *_v2ptr++ = {pt.x,pt.y, tx.x,tx.y, c}; }

  // 3D vertex type & functions
  struct Vertex3D {
    float x, y, z;  // pos
    uint32_t c;     // color (packed 8-bit RGBA)
    float s, t;     // tex coords
    uint32_t n;     // normal (packed 10-bit XYZ, 2 bits unused)
  };
  static_assert(sizeof(Vertex3D) == 28);
  static_assert(alignof(Vertex3D) == 4);
  Vertex3D* _v3ptr = nullptr;

  void addVertex3D(const Vec3& pt, uint32_t c) {
    *_v3ptr++ = {pt.x,pt.y,pt.z, c, 0.0f,0.0f, 0}; }
  void addVertex3D(const Vec3& pt, uint32_t c, uint32_t n) {
    *_v3ptr++ = {pt.x,pt.y,pt.z, c, 0.0f,0.0f, n}; }
  void addVertex3D(const Vec3& pt, uint32_t c, Vec2 tx, uint32_t n) {
    *_v3ptr++ = {pt.x,pt.y,pt.z, c, tx.x,tx.y, n}; }

  // OP functions
  template<class... Args>
  void addOp(GLOperation op, const Args&... args) {
    if constexpr (sizeof...(args) == 0) {
      _opData.push_back(op);
    } else {
      _opData.insert(_opData.end(), {op, args...});
    }
    _lastOp = op;
  }

  void addOpMatrix(GLOperation op, const Mat4& m) {
    _opData.push_back(op);
    _opData.insert(_opData.end(), m.begin(), m.end());
    _lastOp = op;
  }

  void addLine2D() {
    if (_lastOp == OP_drawLines2D) {
      _opData[_opData.size() - 1].ival += 2;
    } else {
      addOp(OP_drawLines2D, _first2, 2);
    }
    _first2 += 2;
  }

  void addTriangles2D(int32_t vertices, TextureID tid) {
    if (_lastOp == OP_drawTriangles2D) {
      const std::size_t s = _opData.size();
      const TextureID last_tid = _opData[s - 1].uval;
      if (last_tid == tid) {
        _opData[s - 2].ival += vertices;
        _first2 += vertices;
        return;
      }
    }
    addOp(OP_drawTriangles2D, _first2, vertices, tid);
    _first2 += vertices;
  }

  void addLine3D() {
    if (_lastOp == OP_drawLines3D) {
      _opData[_opData.size() - 1].ival += 2;
    } else {
      addOp(OP_drawLines3D, _first3, 2);
    }
    _first3 += 2;
  }

  void addTriangles3D(int32_t vertices, TextureID tid) {
    if (_lastOp == OP_drawTriangles3D) {
      const std::size_t s = _opData.size();
      const TextureID last_tid = _opData[s - 1].uval;
      if (last_tid == tid) {
        _opData[s - 2].ival += vertices;
        _first3 += vertices;
        return;
      }
    }
    addOp(OP_drawTriangles3D, _first3, vertices, tid);
    _first3 += vertices;
  }

  void setGLCapabilities(int32_t cap);

  int64_t _lastFrameTime = 0;
  int32_t _frames = 0;
};

template<int VER>
bool OpenGLRenderer<VER>::init(WindowImpl* impl)
{
  GX_ASSERT(impl != nullptr);

  const std::lock_guard lg{_glMutex};

  _impl = impl;
  _impl->getGLFrameBufferSize(_fbWidth, _fbHeight);
  _orthoT = orthoProjection(_fbWidth, _fbHeight);
  //println("new window size: ", _fbWidth, " x ", _fbHeight);

  _maxTextureSize = GLTexture2D<VER>::getMaxSize();
  _impl->setGLSwapInterval(_swapInterval); // enable V-SYNC

  // NOTES:
  // - matrices in GLSL are column major: P*V*M*v
  // - gx_lib uses row major matrices:    v*M*V*P

  _uniformBuf.init(sizeof(UniformData), nullptr);
  #define UNIFORM_BLOCK_SRC\
    "struct Light {"\
    "  vec3 pos;"\
    "  vec3 color;"\
    "};"\
    "layout(std140) uniform ub0 {"\
    "  mat4 cameraT;"\
    "  vec4 modColor;"\
    "  vec3 ambient;"\
    "  uint lightCount;"\
    "  Light lights[4];"\
    "};"

  #define UNPACK_COLOR_SRC\
    "vec4 unpackColor(uint c) {"\
    "  float r = float(c & 255U) / 255.0;"\
    "  float g = float((c >> 8) & 255U) / 255.0;"\
    "  float b = float((c >> 16) & 255U) / 255.0;"\
    "  float a = float(c >> 24) / 255.0;"\
    "  return vec4(r, g, b, a);"\
    "}"

  // basic vertex shader
  const GLShader vshader2d = makeVertexShader<VER>(
    "layout(location = 0) in vec4 in_coord;" // x,y,s,t
    "layout(location = 1) in uint in_color;"
    UNIFORM_BLOCK_SRC
    "out vec4 v_color;"
    "out vec2 v_texCoord;"
    UNPACK_COLOR_SRC
    "void main() {"
    "  v_color = unpackColor(in_color) * modColor;"
    "  v_texCoord = in_coord.zw;"
    "  gl_Position = cameraT * vec4(in_coord.xy, 0, 1);"
    "}");

  const GLShader vshader3d = makeVertexShader<VER>(
    "layout(location = 0) in vec3 in_pos;" // x,y,z
    "layout(location = 1) in uint in_color;"
    "layout(location = 2) in vec2 in_tc;"  // s,t
    UNIFORM_BLOCK_SRC
    "out vec4 v_color;"
    "out vec2 v_texCoord;"
    UNPACK_COLOR_SRC
    "void main() {"
    "  v_color = unpackColor(in_color) * modColor;"
    "  v_texCoord = in_tc;"
    "  gl_Position = cameraT * vec4(in_pos, 1);"
    "}");

  // vertex shader w/ lighting support
  const GLShader vshader3dlit = makeVertexShader<VER>(
    "layout(location = 0) in vec3 in_pos;"   // x,y,z
    "layout(location = 1) in uint in_color;"
    "layout(location = 2) in vec2 in_tc;"    // s,t
    "layout(location = 3) in uint in_norm;"  // nx,ny,nz packed 10-bits each
    UNIFORM_BLOCK_SRC
    "out vec3 v_pos;"
    "out vec3 v_norm;"
    "out vec4 v_color;"
    "out vec2 v_texCoord;"

    "vec3 unpackNormal(uint n) {"
    "  float x = float(n & 1023U) / 511.0 - 1.0;"
    "  float y = float((n >> 10) & 1023U) / 511.0 - 1.0;"
    "  float z = float((n >> 20) & 1023U) / 511.0 - 1.0;"
    "  return vec3(x, y, z);"
    "}"

    UNPACK_COLOR_SRC

    "void main() {"
    "  v_pos = in_pos;"
    "  v_norm = unpackNormal(in_norm);"
    "  v_color = unpackColor(in_color) * modColor;"
    "  v_texCoord = in_tc;"
    "  gl_Position = cameraT * vec4(in_pos, 1);"
    "}");

  // solid color 2D shader
  _sp[0].init(vshader2d, makeFragmentShader<VER>(
    "in vec4 v_color;"
    "out vec4 fragColor;"
    "void main() { fragColor = v_color; }"));

  // mono color texture 2D shader (fonts)
  _sp[1].init(vshader2d, makeFragmentShader<VER>(
    "in vec2 v_texCoord;"
    "in vec4 v_color;"
    "uniform sampler2D texUnit;"
    "out vec4 fragColor;"
    "void main() {"
    "  float a = texture(texUnit, v_texCoord).r;"
    "  if (a == 0.0) discard;"
    "  fragColor = vec4(v_color.rgb, v_color.a * a);"
    "}"));

  // full color texture 2D shader (images)
  _sp[2].init(vshader2d, makeFragmentShader<VER>(
    "in vec2 v_texCoord;"
    "in vec4 v_color;"
    "uniform sampler2D texUnit;"
    "out vec4 fragColor;"
    "void main() { fragColor = texture(texUnit, v_texCoord) * v_color; }"));

  // solid color 3D shader
  _sp[3].init(vshader3d, makeFragmentShader<VER>(
    "in vec4 v_color;"
    UNIFORM_BLOCK_SRC
    "out vec4 fragColor;"
    "void main() { fragColor = v_color * vec4(ambient, 1.0); }"));

  // full color texture 3D shader (images)
  _sp[4].init(vshader3d, makeFragmentShader<VER>(
    "in vec2 v_texCoord;"
    "in vec4 v_color;"
    UNIFORM_BLOCK_SRC
    "uniform sampler2D texUnit;"
    "out vec4 fragColor;"
    "void main() { fragColor = texture(texUnit, v_texCoord) * v_color * vec4(ambient, 1.0); }"));

  // 3D shader w/ lighting
  _sp[5].init(vshader3dlit, makeFragmentShader<VER>(
    "in vec3 v_pos;"
    "in vec3 v_norm;"
    "in vec4 v_color;"
    UNIFORM_BLOCK_SRC
    "out vec4 fragColor;"
    "void main() {"
    "  vec3 norm = normalize(v_norm);"
    "  vec3 ltVal = ambient;"
    "  for (int i = 0; i < lightCount; ++i) {"
    "    vec3 ltDir = normalize(lights[i].pos - v_pos);"
    "    ltVal += lights[i].color * max(dot(norm, ltDir), 0.0);"
    "  }"
    "  fragColor = v_color * vec4(ltVal, 1.0);"
    "}"));

  // textured 3D shader w/ lighting
  _sp[6].init(vshader3dlit, makeFragmentShader<VER>(
    "in vec3 v_pos;"
    "in vec3 v_norm;"
    "in vec4 v_color;"
    "in vec2 v_texCoord;"
    UNIFORM_BLOCK_SRC
    "uniform sampler2D texUnit;"
    "out vec4 fragColor;"
    "void main() {"
    "  vec3 norm = normalize(v_norm);"
    "  vec3 ltVal = ambient;"
    "  for (int i = 0; i < lightCount; ++i) {"
    "    vec3 ltDir = normalize(lights[i].pos - v_pos);"
    "    ltVal += lights[i].color * max(dot(norm, ltDir), 0.0);"
    "  }"
    "  fragColor = texture(texUnit, v_texCoord) * v_color * vec4(ltVal, 1.0);"
    "}"));

  #undef UNIFORM_BLOCK_SRC
  #undef UNPACK_COLOR_SRC

  bool status = true;
  for (Shader& sh : _sp) { status = status && sh.prog; }

#if 0
  // debug output
  float val[2]{};
  GX_GLCALL(glGetFloatv, GL_ALIASED_LINE_WIDTH_RANGE, val);
  GX_LOG_INFO("GL_ALIASED_LINE_WIDTH_RANGE: ", val[0], " ", val[1]);

  GX_GLCALL(glGetFloatv, GL_SMOOTH_LINE_WIDTH_RANGE, val);
  GX_LOG_INFO("GL_SMOOTH_LINE_WIDTH_RANGE: ", val[0], " ", val[1]);

  GX_GLCALL(glGetFloatv, GL_SMOOTH_LINE_WIDTH_GRANULARITY, val);
  GX_LOG_INFO("GL_SMOOTH_LINE_WIDTH_GRANULARITY: ", val[0]);
#endif

  return status;
}

template<int VER>
bool OpenGLRenderer<VER>::setSwapInterval(int interval)
{
  const std::lock_guard lg{_glMutex};
  _swapInterval = std::clamp(interval, 0, 60);
  _impl->setGLSwapInterval(_swapInterval);
  return true;
}

template<int VER>
bool OpenGLRenderer<VER>::setFramebufferSize(int width, int height)
{
  const std::lock_guard lg{_glMutex};
  _fbWidth = width;
  _fbHeight = height;
  _orthoT = orthoProjection(_fbWidth, _fbHeight);
  return true;
}

template<int VER>
TextureHandle OpenGLRenderer<VER>::newTexture(const TextureParams& params)
{
  GLenum texformat;
  switch (params.channels) {
    case 1: texformat = GL_R8;    break;
    case 2: texformat = GL_RG8;   break;
    case 3: texformat = GL_RGB8;  break;
    case 4: texformat = GL_RGBA8; break;
    default: return {};
  }

  const TextureID id = newTextureID();

  const std::lock_guard lg{_glMutex};
  TextureEntry& te = _textures[id];

  _impl->setCurrentGLContext();

  auto& t = te.tex;
  t.init(std::max(1, params.levels), texformat, params.width, params.height);
  te.channels = params.channels;

  {
    const GLint val = calcMinFilter(params);
    if (val != 0) {
      t.setParameter(GL_TEXTURE_MIN_FILTER, val);
    }
  }

  if (params.magFilter != FilterType::unspecified) {
    t.setParameter(GL_TEXTURE_MAG_FILTER, calcMagFilter(params));
  }

  if (params.wrapS != WrapType::unspecified) {
    t.setParameter(GL_TEXTURE_WRAP_S, glWrapType(params.wrapS));
  }

  if (params.wrapT != WrapType::unspecified) {
    t.setParameter(GL_TEXTURE_WRAP_T, glWrapType(params.wrapT));
  }

  if (params.clearTexture) {
    t.clear(0);
  }

  return TextureHandle{id};
}

template<int VER>
bool OpenGLRenderer<VER>::setSubImage(
  TextureID id, int offsetX, int offsetY, const Image& img)
{
  GLenum imgformat;
  switch (img.channels()) {
    case 1: imgformat = GL_RED;  break;
    case 2: imgformat = GL_RG;   break;
    case 3: imgformat = GL_RGB;  break;
    case 4: imgformat = GL_RGBA; break;
    default: return false;
  }

  const std::lock_guard lg{_glMutex};
  const auto itr = _textures.find(id);
  if (itr == _textures.end()) { return false; }

  _impl->setCurrentGLContext();

  TextureEntry& te = itr->second;
  te.tex.setSubImage(0, offsetX, offsetY, img.width(), img.height(),
                     imgformat, GL_UNSIGNED_BYTE, img.data());
  te.mipmap = false;
  return true;
}

template<int VER>
void OpenGLRenderer<VER>::freeTexture(TextureID id)
{
  const std::lock_guard lg{_glMutex};
  const auto itr = _textures.find(id);
  if (itr != _textures.end()) {
    _impl->setCurrentGLContext();
    _textures.erase(itr);
  }
}

template<int VER>
void OpenGLRenderer<VER>::draw(std::span<const DrawList*> lists)
{
  std::size_t vsize2 = 0, vsize3 = 0; // vertices needed for all lists
  for (const DrawList* dlPtr : lists) {
    GX_ASSERT(dlPtr != nullptr);
    const auto [v2,v3] = calcVSize(*dlPtr);
    vsize2 += v2;
    vsize3 += v3;
  }

  const std::lock_guard lg{_glMutex};
  _impl->setCurrentGLContext();

  _opData.clear();
  _lastOp = OP_null;
  _first2 = _first3 = 0;

  if (vsize2 == 0 && vsize3 == 0) {
    _vbo = {};
    _v2ptr = nullptr;
    _v3ptr = nullptr;
  } else {
    if (!_vbo) { _vbo.init(); }
    const std::size_t bsize =
      (vsize2 * sizeof(Vertex2D)) + (vsize3 * sizeof(Vertex3D));
    _vbo.setData(GLsizei(bsize), nullptr, GL_STREAM_DRAW);
    void* data = _vbo.map(GL_WRITE_ONLY);
    GX_ASSERT(data != nullptr);
    _v2ptr = reinterpret_cast<Vertex2D*>(data);
    _v3ptr = reinterpret_cast<Vertex3D*>(_v2ptr + vsize2);
  }

  // general triangle layout
  //  0--1
  //  | /|
  //  |/ |
  //  2--3

  int32_t cap = -1;

  for (const DrawList* dlPtr : lists) {
    const DrawList& dl = *dlPtr;
    uint32_t color = 0;
    TextureID tid = 0;
    uint32_t normal = 0;
    Vec3 linePt;
    uint32_t lineColor = 0;

    const Value* data     = dl.data();
    const Value* data_end = data + dl.size();
    for (const Value* d = data; d != data_end; ) {
      const DrawCmd cmd{(d++)->uval};
      switch (cmd) {
        case DrawCmd::noop:
          break;

        case DrawCmd::framebuffer:
          addOp(OP_framebuffer, ival(d));
          // TODO: reset state with framebuffer change?
          break;

        case DrawCmd::viewport: {
          const int32_t x = ival(d);
          const int32_t y = ival(d);
          const int32_t w = ival(d);
          const int32_t h = ival(d);
          addOp(OP_viewport, x, y, w, h);
          break;
        }
        case DrawCmd::viewportFull:
          addOp(OP_viewportFull);
          break;

        case DrawCmd::color:   color  = uval(d); break;
        case DrawCmd::texture: tid    = uval(d); break;

        case DrawCmd::lineWidth: addOp(OP_lineWidth, fval(d)); break;

        case DrawCmd::modColor: {
          const Vec4 c = fval4(d);
          addOp(OP_modColor, c.r, c.g, c.b, c.a);
          break;
        }

        case DrawCmd::capabilities: {
          const int32_t newCap = ival(d);
          if (cap != newCap) {
            cap = newCap;
            addOp(OP_capabilities, cap);
          }
          break;
        }

        case DrawCmd::clearView: {
          const Vec4 c = fval4(d);
          addOp(OP_clearColor, c.r, c.g, c.b, c.a);
          addOp(OP_clear, uint32_t(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT));
          break;
        }

        // 2D drawing
        case DrawCmd::line2: {
          addVertex2D(fval2(d), color);
          addVertex2D(fval2(d), color);
          addLine2D();
          break;
        }
        case DrawCmd::line2C: {
          const Vec2 p0 = fval2(d); const uint32_t c0 = uval(d);
          const Vec2 p1 = fval2(d); const uint32_t c1 = uval(d);
          addVertex2D(p0, c0);
          addVertex2D(p1, c1);
          addLine2D();
          break;
        }
        case DrawCmd::lineStart2:
          linePt = {fval2(d), 0}; lineColor = color; break;
        case DrawCmd::lineTo2: {
          addVertex2D(linePt.xy(), lineColor);
          linePt = {fval2(d), 0}; lineColor = color;
          addVertex2D(linePt.xy(), lineColor);
          addLine2D();
          break;
        }
        case DrawCmd::lineStart2C:
          linePt = {fval2(d), 0}; lineColor = uval(d); break;
        case DrawCmd::lineTo2C: {
          addVertex2D(linePt.xy(), lineColor);
          linePt = {fval2(d), 0}; lineColor = uval(d);
          addVertex2D(linePt.xy(), lineColor);
          addLine2D();
          break;
        }
        case DrawCmd::triangle2: {
          addVertex2D(fval2(d), color);
          addVertex2D(fval2(d), color);
          addVertex2D(fval2(d), color);
          addTriangles2D(3, 0);
          break;
        }
        case DrawCmd::triangle2T: {
          const Vec2 p0 = fval2(d), t0 = fval2(d);
          const Vec2 p1 = fval2(d), t1 = fval2(d);
          const Vec2 p2 = fval2(d), t2 = fval2(d);
          addVertex2D(p0, t0, color);
          addVertex2D(p1, t1, color);
          addVertex2D(p2, t2, color);
          addTriangles2D(3, tid);
          break;
        }
        case DrawCmd::triangle2C: {
          const Vec2 p0 = fval2(d); const uint32_t c0 = uval(d);
          const Vec2 p1 = fval2(d); const uint32_t c1 = uval(d);
          const Vec2 p2 = fval2(d); const uint32_t c2 = uval(d);
          addVertex2D(p0, c0);
          addVertex2D(p1, c1);
          addVertex2D(p2, c2);
          addTriangles2D(3, 0);
          break;
        }
        case DrawCmd::triangle2TC: {
          const Vec2 p0 = fval2(d), t0 = fval2(d); const uint32_t c0 = uval(d);
          const Vec2 p1 = fval2(d), t1 = fval2(d); const uint32_t c1 = uval(d);
          const Vec2 p2 = fval2(d), t2 = fval2(d); const uint32_t c2 = uval(d);
          addVertex2D(p0, t0, c0);
          addVertex2D(p1, t1, c1);
          addVertex2D(p2, t2, c2);
          addTriangles2D(3, tid);
          break;
        }
        case DrawCmd::quad2: {
          const Vec2 p0 = fval2(d), p1 = fval2(d);
          const Vec2 p2 = fval2(d), p3 = fval2(d);
          addVertex2D(p0, color);
          addVertex2D(p1, color);
          addVertex2D(p2, color);
          addVertex2D(p1, color);
          addVertex2D(p3, color);
          addVertex2D(p2, color);
          addTriangles2D(6, 0);
          break;
        }
        case DrawCmd::quad2T: {
          const Vec2 p0 = fval2(d), t0 = fval2(d);
          const Vec2 p1 = fval2(d), t1 = fval2(d);
          const Vec2 p2 = fval2(d), t2 = fval2(d);
          const Vec2 p3 = fval2(d), t3 = fval2(d);
          addVertex2D(p0, t0, color);
          addVertex2D(p1, t1, color);
          addVertex2D(p2, t2, color);
          addVertex2D(p1, t1, color);
          addVertex2D(p3, t3, color);
          addVertex2D(p2, t2, color);
          addTriangles2D(6, tid);
          break;
        }
        case DrawCmd::quad2C: {
          const Vec2 p0 = fval2(d); const uint32_t c0 = uval(d);
          const Vec2 p1 = fval2(d); const uint32_t c1 = uval(d);
          const Vec2 p2 = fval2(d); const uint32_t c2 = uval(d);
          const Vec2 p3 = fval2(d); const uint32_t c3 = uval(d);
          addVertex2D(p0, c0);
          addVertex2D(p1, c1);
          addVertex2D(p2, c2);
          addVertex2D(p1, c1);
          addVertex2D(p3, c3);
          addVertex2D(p2, c2);
          addTriangles2D(6, 0);
          break;
        }
        case DrawCmd::quad2TC: {
          const Vec2 p0 = fval2(d), t0 = fval2(d); const uint32_t c0 = uval(d);
          const Vec2 p1 = fval2(d), t1 = fval2(d); const uint32_t c1 = uval(d);
          const Vec2 p2 = fval2(d), t2 = fval2(d); const uint32_t c2 = uval(d);
          const Vec2 p3 = fval2(d), t3 = fval2(d); const uint32_t c3 = uval(d);
          addVertex2D(p0, t0, c0);
          addVertex2D(p1, t1, c1);
          addVertex2D(p2, t2, c2);
          addVertex2D(p1, t1, c1);
          addVertex2D(p3, t3, c3);
          addVertex2D(p2, t3, c2);
          addTriangles2D(6, tid);
          break;
        }
        case DrawCmd::rectangle: {
          const Vec2 p0 = fval2(d), p3 = fval2(d);
          const Vec2 p1{p3.x,p0.y}, p2{p0.x,p3.y};
          addVertex2D(p0, color);
          addVertex2D(p1, color);
          addVertex2D(p2, color);
          addVertex2D(p1, color);
          addVertex2D(p3, color);
          addVertex2D(p2, color);
          addTriangles2D(6, 0);
          break;
        }
        case DrawCmd::rectangleT: {
          const Vec2 p0 = fval2(d), t0 = fval2(d);
          const Vec2 p3 = fval2(d), t3 = fval2(d);
          const Vec2 p1{p3.x,p0.y}, t1{t3.x,t0.y};
          const Vec2 p2{p0.x,p3.y}, t2{t0.x,t3.y};
          addVertex2D(p0, t0, color);
          addVertex2D(p1, t1, color);
          addVertex2D(p2, t2, color);
          addVertex2D(p1, t1, color);
          addVertex2D(p3, t3, color);
          addVertex2D(p2, t2, color);
          addTriangles2D(6, tid);
          break;
        }

        // 3D drawing
        case DrawCmd::normal:  normal = uval(d); break;

        case DrawCmd::camera: {
          const Mat4 viewT = fval16(d);
          const Mat4 projT = fval16(d);
          const Mat4 cameraT = viewT * projT;
          addOpMatrix(OP_cameraT, cameraT);
          break;
        }

        case DrawCmd::ambient: {
          const Vec3 c = fval3(d);
          addOp(OP_ambient, c.r, c.g, c.b);
          break;
        }

        case DrawCmd::light: {
          // TODO: support multiple lights
          const Vec3 pos = fval3(d);
          const Vec3 ltC = fval3(d); // diffuse
          addOp(OP_light, pos.x, pos.y, pos.z, ltC.r, ltC.g, ltC.b);
          break;
        }

        case DrawCmd::clearLights: {
          addOp(OP_clearLights);
          break;
        }

        case DrawCmd::line3: {
          addVertex3D(fval3(d), color);
          addVertex3D(fval3(d), color);
          addLine3D();
          break;
        }
        case DrawCmd::line3C: {
          const Vec3 p0 = fval3(d); const uint32_t c0 = uval(d);
          const Vec3 p1 = fval3(d); const uint32_t c1 = uval(d);
          addVertex3D(p0, c0);
          addVertex3D(p1, c1);
          addLine3D();
          break;
        }
        case DrawCmd::lineStart3:
          linePt = fval3(d); lineColor = color; break;
        case DrawCmd::lineTo3: {
          addVertex3D(linePt, lineColor);
          linePt = fval3(d); lineColor = color;
          addVertex3D(linePt, lineColor);
          addLine3D();
          break;
        }
        case DrawCmd::lineStart3C:
          linePt = fval3(d); lineColor = uval(d); break;
        case DrawCmd::lineTo3C: {
          addVertex3D(linePt, lineColor);
          linePt = fval3(d); lineColor = uval(d);
          addVertex3D(linePt, lineColor);
          addLine3D();
          break;
        }
        case DrawCmd::triangle3: {
          addVertex3D(fval3(d), color, normal);
          addVertex3D(fval3(d), color, normal);
          addVertex3D(fval3(d), color, normal);
          addTriangles3D(3, 0);
          break;
        }
        case DrawCmd::triangle3T: {
          const Vec3 p0 = fval3(d); const Vec2 t0 = fval2(d);
          const Vec3 p1 = fval3(d); const Vec2 t1 = fval2(d);
          const Vec3 p2 = fval3(d); const Vec2 t2 = fval2(d);
          addVertex3D(p0, color, t0, normal);
          addVertex3D(p1, color, t1, normal);
          addVertex3D(p2, color, t2, normal);
          addTriangles3D(3, tid);
          break;
        }
        case DrawCmd::triangle3C: {
          const Vec3 p0 = fval3(d); const uint32_t c0 = uval(d);
          const Vec3 p1 = fval3(d); const uint32_t c1 = uval(d);
          const Vec3 p2 = fval3(d); const uint32_t c2 = uval(d);
          addVertex3D(p0, c0, normal);
          addVertex3D(p1, c1, normal);
          addVertex3D(p2, c2, normal);
          addTriangles3D(3, 0);
          break;
        }
        case DrawCmd::triangle3TC: {
          const Vec3 p0 = fval3(d); const Vec2 t0 = fval2(d);
          const uint32_t c0 = uval(d);
          const Vec3 p1 = fval3(d); const Vec2 t1 = fval2(d);
          const uint32_t c1 = uval(d);
          const Vec3 p2 = fval3(d); const Vec2 t2 = fval2(d);
          const uint32_t c2 = uval(d);
          addVertex3D(p0, c0, t0, normal);
          addVertex3D(p1, c1, t1, normal);
          addVertex3D(p2, c2, t2, normal);
          addTriangles3D(3, tid);
          break;
        }
        case DrawCmd::triangle3CN: {
          const Vec3 p0 = fval3(d);
          const uint32_t c0 = uval(d), n0 = uval(d);
          const Vec3 p1 = fval3(d);
          const uint32_t c1 = uval(d), n1 = uval(d);
          const Vec3 p2 = fval3(d);
          const uint32_t c2 = uval(d), n2 = uval(d);
          addVertex3D(p0, c0, n0);
          addVertex3D(p1, c1, n1);
          addVertex3D(p2, c2, n2);
          addTriangles3D(3, 0);
          break;
        }
        case DrawCmd::triangle3TCN: {
          const Vec3 p0 = fval3(d); const Vec2 t0 = fval2(d);
          const uint32_t c0 = uval(d), n0 = uval(d);
          const Vec3 p1 = fval3(d); const Vec2 t1 = fval2(d);
          const uint32_t c1 = uval(d), n1 = uval(d);
          const Vec3 p2 = fval3(d); const Vec2 t2 = fval2(d);
          const uint32_t c2 = uval(d), n2 = uval(d);
          addVertex3D(p0, c0, t0, n0);
          addVertex3D(p1, c1, t1, n1);
          addVertex3D(p2, c2, t2, n2);
          addTriangles3D(3, tid);
          break;
        }
        case DrawCmd::quad3: {
          const Vec3 p0 = fval3(d), p1 = fval3(d);
          const Vec3 p2 = fval3(d), p3 = fval3(d);
          addVertex3D(p0, color, normal);
          addVertex3D(p1, color, normal);
          addVertex3D(p2, color, normal);
          addVertex3D(p1, color, normal);
          addVertex3D(p3, color, normal);
          addVertex3D(p2, color, normal);
          addTriangles3D(6, 0);
          break;
        }
        case DrawCmd::quad3T: {
          const Vec3 p0 = fval3(d); const Vec2 t0 = fval2(d);
          const Vec3 p1 = fval3(d); const Vec2 t1 = fval2(d);
          const Vec3 p2 = fval3(d); const Vec2 t2 = fval2(d);
          const Vec3 p3 = fval3(d); const Vec2 t3 = fval2(d);
          addVertex3D(p0, color, t0, normal);
          addVertex3D(p1, color, t1, normal);
          addVertex3D(p2, color, t2, normal);
          addVertex3D(p1, color, t1, normal);
          addVertex3D(p3, color, t3, normal);
          addVertex3D(p2, color, t2, normal);
          addTriangles3D(6, tid);
          break;
        }
        case DrawCmd::quad3C: {
          const Vec3 p0 = fval3(d); const uint32_t c0 = uval(d);
          const Vec3 p1 = fval3(d); const uint32_t c1 = uval(d);
          const Vec3 p2 = fval3(d); const uint32_t c2 = uval(d);
          const Vec3 p3 = fval3(d); const uint32_t c3 = uval(d);
          addVertex3D(p0, c0, normal);
          addVertex3D(p1, c1, normal);
          addVertex3D(p2, c2, normal);
          addVertex3D(p1, c1, normal);
          addVertex3D(p3, c3, normal);
          addVertex3D(p2, c2, normal);
          addTriangles3D(6, 0);
          break;
        }
        case DrawCmd::quad3TC: {
          const Vec3 p0 = fval3(d); const Vec2 t0 = fval2(d);
          const uint32_t c0 = uval(d);
          const Vec3 p1 = fval3(d); const Vec2 t1 = fval2(d);
          const uint32_t c1 = uval(d);
          const Vec3 p2 = fval3(d); const Vec2 t2 = fval2(d);
          const uint32_t c2 = uval(d);
          const Vec3 p3 = fval3(d); const Vec2 t3 = fval2(d);
          const uint32_t c3 = uval(d);
          addVertex3D(p0, c0, t0, normal);
          addVertex3D(p1, c1, t1, normal);
          addVertex3D(p2, c2, t2, normal);
          addVertex3D(p1, c1, t1, normal);
          addVertex3D(p3, c3, t3, normal);
          addVertex3D(p2, c2, t2, normal);
          addTriangles3D(6, tid);
          break;
        }
        case DrawCmd::quad3CN: {
          const Vec3 p0 = fval3(d);
          const uint32_t c0 = uval(d), n0 = uval(d);
          const Vec3 p1 = fval3(d);
          const uint32_t c1 = uval(d), n1 = uval(d);
          const Vec3 p2 = fval3(d);
          const uint32_t c2 = uval(d), n2 = uval(d);
          const Vec3 p3 = fval3(d);
          const uint32_t c3 = uval(d), n3 = uval(d);
          addVertex3D(p0, c0, n0);
          addVertex3D(p1, c1, n1);
          addVertex3D(p2, c2, n2);
          addVertex3D(p1, c1, n1);
          addVertex3D(p3, c3, n3);
          addVertex3D(p2, c2, n2);
          addTriangles3D(6, 0);
          break;
        }
        case DrawCmd::quad3TCN: {
          const Vec3 p0 = fval3(d); const Vec2 t0 = fval2(d);
          const uint32_t c0 = uval(d), n0 = uval(d);
          const Vec3 p1 = fval3(d); const Vec2 t1 = fval2(d);
          const uint32_t c1 = uval(d), n1 = uval(d);
          const Vec3 p2 = fval3(d); const Vec2 t2 = fval2(d);
          const uint32_t c2 = uval(d), n2 = uval(d);
          const Vec3 p3 = fval3(d); const Vec2 t3 = fval2(d);
          const uint32_t c3 = uval(d), n3 = uval(d);
          addVertex3D(p0, c0, t0, n0);
          addVertex3D(p1, c1, t1, n1);
          addVertex3D(p2, c2, t2, n2);
          addVertex3D(p1, c1, t1, n1);
          addVertex3D(p3, c3, t3, n3);
          addVertex3D(p2, c2, t2, n2);
          addTriangles3D(6, tid);
          break;
        }
        default:
          d = data_end; // stop processing at first invalid cmd
          break;
      }
    }
  }

  if (_vbo) {
    _vbo.unmap();
    if (vsize2 > 0) {
      if (!_vao2) {
        _vao2.init();
        _vao2.enableAttrib(0); // vec4 (x,y,s,t)
        _vao2.enableAttrib(1); // uint (r,g,b,a 8:8:8:8 packed int)
      }

      _vao2.setAttrib(0, _vbo, 0, sizeof(Vertex2D), 4, GL_FLOAT, GL_FALSE);
      _vao2.setAttribI(1, _vbo, 16, sizeof(Vertex2D), 1, GL_UNSIGNED_INT);
    }

    if (vsize3 > 0) {
      if (!_vao3) {
        _vao3.init();
        _vao3.enableAttrib(0); // vec3 (x,y,z)
        _vao3.enableAttrib(1); // uint (r,g,b,a 8:8:8:8 packed int)
        _vao3.enableAttrib(2); // vec2 (s,t)
        _vao3.enableAttrib(3); // uint (x,y,z 10:10:10 packed int)
      }

      const auto i = GLintptr(vsize2 * sizeof(Vertex2D));
      _vao3.setAttrib(0, _vbo, i+0, sizeof(Vertex3D), 3, GL_FLOAT, GL_FALSE);
      _vao3.setAttribI(1, _vbo, i+12, sizeof(Vertex3D), 1, GL_UNSIGNED_INT);
      _vao3.setAttrib(2, _vbo, i+16, sizeof(Vertex3D), 2, GL_FLOAT, GL_FALSE);
      _vao3.setAttribI(3, _vbo, i+24, sizeof(Vertex3D), 1, GL_UNSIGNED_INT);
    }
  }

#if 0
  std::size_t dlsize = 0;
  for (const DrawList* dlPtr : lists) { dlsize += dlPtr->size(); }
  println_err("dlsize:", dlsize, "  vertices2D:", vsize2,
              "  vertices3D:", vsize3, "  opData:", _opData.size());
#endif
}

template<int VER>
void OpenGLRenderer<VER>::renderFrame(int64_t usecTime)
{
  const std::lock_guard lg{_glMutex};
  if (_opData.empty()) { return; }

  _impl->setCurrentGLContext();

  // set default GL state
  GX_GLCALL(glViewport, 0, 0, _fbWidth, _fbHeight);
  GX_GLCALL(glClearDepth, 1.0);
  GX_GLCALL(glDepthFunc, GL_LEQUAL);
  GX_GLCALL(glBlendFunc, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  GX_GLCALL(glLineWidth, 1.0f);
  GX_GLCALL(glEnable, GL_LINE_SMOOTH);
  GX_GLCALL(glFrontFace, GL_CW);

  // setup textures
  for (auto& t : _textures) {
    TextureEntry& te = t.second;
    te.unit = -1;
    if (te.tex.levels() > 1 && !te.mipmap) {
      te.tex.generateMipmap();
      te.mipmap = true;
    }
  }

  _lastVAO = 0;
  _lastGLCap = -1; // force all capabilities to be set initially
  _uniformBuf.bindBase(GL_UNIFORM_BUFFER, 0);

  UniformData ud{};
  bool udChanged = true, orthoMode = false;

  // draw
  int lastShader = -1;
  int nextTexUnit = 0;
  int texUnit = -1;
  int32_t newCap = BLEND; // default GL capabilities

  const Value* data     = _opData.data();
  const Value* data_end = data + _opData.size();
  for (const Value* d = data; d < data_end; ) {
    const uint32_t op = (d++)->uval;
    switch (op) {
      case OP_cameraT:
        std::memcpy(ud.cameraT.data(), d, sizeof(float)*16); d += 16;
        udChanged = true;
        orthoMode = false;
        break;
      case OP_modColor: {
        const float r = (d++)->fval;
        const float g = (d++)->fval;
        const float b = (d++)->fval;
        const float a = (d++)->fval;
        ud.modColor = {r, g, b, a};
        udChanged = true;
        break;
      }
      case OP_ambient:
        std::memcpy(ud.ambient.data(), d, sizeof(float)*3); d += 3;
        udChanged = true;
        break;
      case OP_light:
        if (ud.lightCount < UniformData::MAX_LIGHTS) {
          LightData& ld = ud.lights[ud.lightCount++];
          std::memcpy(ld.pos.data(), d, sizeof(float)*3); d += 3;
          std::memcpy(ld.color.data(), d, sizeof(float)*3); d += 3;
          udChanged = true;
        } else {
          d += 6;
        }
        break;
      case OP_clearLights:
        ud.lightCount = 0;
        udChanged = true;
        break;
      case OP_lineWidth:
        GX_GLCALL(glLineWidth, (d++)->fval);
        break;
      case OP_clearColor: {
        const float r = (d++)->fval;
        const float g = (d++)->fval;
        const float b = (d++)->fval;
        const float a = (d++)->fval;
        GX_GLCALL(glClearColor, r, g, b, a);
        break;
      }
      case OP_framebuffer:
        // TODO: implement framebuffer setting
        ++d;
        break;
      case OP_viewport: {
        const int32_t x = (d++)->ival;
        const int32_t y = (d++)->ival;
        const int32_t w = (d++)->ival;
        const int32_t h = (d++)->ival;
        GX_GLCALL(glViewport, x, _fbHeight - y - h, w, h);
          // change upperLeft origin to lowerLeft for OpenGL
        break;
      }
      case OP_viewportFull:
        GX_GLCALL(glViewport, 0, 0, _fbWidth, _fbHeight);
        break;
      case OP_capabilities: {
        newCap = (d++)->ival;
        break;
      }
      case OP_clear: {
        const uint32_t mask = (d++)->uval;
        int32_t glCap = newCap;
        if (mask & GL_DEPTH_BUFFER_BIT) { glCap |= DEPTH_UPDATE; }
        if (_lastGLCap != glCap) { setGLCapabilities(glCap); }
        GX_GLCALL(glClear, mask);
        break;
      }
      case OP_drawLines2D: {
        set2DMode(newCap);
        const GLint first = (d++)->ival;
        const GLsizei count = (d++)->ival;
        if (!orthoMode) {
          ud.cameraT = _orthoT;
          udChanged = orthoMode = true;
        }
        if (udChanged) {
          _uniformBuf.setSubData(0, sizeof(ud), &ud);
          udChanged = false;
        }

        if (lastShader != 0) {
          lastShader = 0;
          _sp[0].use();
        }

        GX_GLCALL(glDrawArrays, GL_LINES, first, count);
        break;
      }
      case OP_drawTriangles2D: {
        set2DMode(newCap);
        const GLint first = (d++)->ival;
        const GLsizei count = (d++)->ival;
        const TextureID tid = (d++)->uval;
        if (!orthoMode) {
          ud.cameraT = _orthoT;
          udChanged = orthoMode = true;
        }
        if (udChanged) {
          _uniformBuf.setSubData(0, sizeof(ud), &ud);
          udChanged = false;
        }

        // shader values
        //  0 - flat shader
        //  1 - mono texture shader
        //  2 - color texture shader
        int shader = 0;
        bool setUnit = false;
        if (tid != 0) {
          // shader uses texture - determine texture unit & bind if necessary
          // (FIXME: no max texture units check currently)
          const auto itr = _textures.find(tid);
          if (itr != _textures.end()) {
            auto& [id,entry] = *itr;
            if (entry.unit < 0) {
              entry.unit = nextTexUnit++;
              entry.tex.bindUnit(GLuint(entry.unit));
            }
            setUnit = (entry.unit != texUnit);
            texUnit = entry.unit;
            shader = (entry.channels == 1) ? 1 : 2;
          }
        }

        // shader setup
        if (shader != lastShader) {
          lastShader = shader;
          _sp[shader].use();
          setUnit = bool(_sp[shader].texUnit);
        }
        if (setUnit) { _sp[shader].texUnit.set(texUnit); }

        GX_GLCALL(glDrawArrays, GL_TRIANGLES, first, count);
        break;
      }
      case OP_drawLines3D: {
        set3DMode(newCap);
        const GLint first = (d++)->ival;
        const GLsizei count = (d++)->ival;
        if (udChanged) {
          _uniformBuf.setSubData(0, sizeof(ud), &ud);
          udChanged = false;
        }

        if (lastShader != 3) {
          lastShader = 3;
          _sp[3].use();
        }

        GX_GLCALL(glDrawArrays, GL_LINES, first, count);
        break;
      }
      case OP_drawTriangles3D: {
        set3DMode(newCap);
        const GLint first = (d++)->ival;
        const GLsizei count = (d++)->ival;
        const TextureID tid = (d++)->uval;
        if (udChanged) {
          _uniformBuf.setSubData(0, sizeof(ud), &ud);
          udChanged = false;
        }

        // shader values
        //  3 - flat shader
        //  4 - texture shader
        //  5 - lit flat shader
        //  6 - lit texture shader
        int shader = (ud.lightCount > 0) ? 5 : 3;
        bool setUnit = false;
        if (tid != 0) {
          // shader uses texture - determine texture unit & bind if necessary
          // (FIXME: no max texture units check currently)
          const auto itr = _textures.find(tid);
          if (itr != _textures.end()) {
            auto& [id,entry] = *itr;
            if (entry.unit < 0) {
              entry.unit = nextTexUnit++;
              entry.tex.bindUnit(GLuint(entry.unit));
            }
            setUnit = (entry.unit != texUnit);
            texUnit = entry.unit;
            shader = (ud.lightCount > 0) ? 6 : 4;
          }
        }

        // shader setup
        if (shader != lastShader) {
          lastShader = shader;
          _sp[shader].use();
          setUnit = bool(_sp[shader].texUnit);
        }
        if (setUnit) { _sp[shader].texUnit.set(texUnit); }

        GX_GLCALL(glDrawArrays, GL_TRIANGLES, first, count);
        break;
      }
      default:
        GX_ASSERT(op == OP_null);
        break;
    }
  }

  // swap buffers & finish
  _impl->swapGLBuffers();
  GX_CHECK_GL_ERRORS("GL error");
  clearGLState();

  // frame rate calculation
  ++_frames;
  const int64_t t = secTime();
  if (t - _lastFrameTime >= 1) {
    _frameRate = _frames;
    _frames = 0;
    _lastFrameTime = t;
    //println("frame rate: ", _frameRate);
  }
}

template<int VER>
void OpenGLRenderer<VER>::setGLCapabilities(int32_t cap)
{
  constexpr int CULL = CULL_CW | CULL_CCW;
  GX_ASSERT(cap >= 0);

  if (_lastGLCap < 0)
  {
    // don't assume current state - enable/disable all values
    GX_GLCALL((cap & BLEND) ? glEnable : glDisable, GL_BLEND);
    GX_GLCALL((cap & DEPTH_COMPARE) ? glEnable : glDisable, GL_DEPTH_TEST);
    GX_GLCALL(glDepthMask, (cap & DEPTH_UPDATE) ? GL_TRUE : GL_FALSE);

    if (cap & CULL) {
      GX_GLCALL(glEnable, GL_CULL_FACE);
      setCullFace(cap);
    } else {
      GX_GLCALL(glDisable, GL_CULL_FACE);
    }
  }
  else
  {
    // enable/disable only for changes
    if (!(_lastGLCap & BLEND) && (cap & BLEND)) {
      GX_GLCALL(glEnable, GL_BLEND);
    } else if ((_lastGLCap & BLEND) && !(cap & BLEND)) {
      GX_GLCALL(glDisable, GL_BLEND);
    }

    if (!(_lastGLCap & DEPTH_COMPARE) && (cap & DEPTH_COMPARE)) {
      GX_GLCALL(glEnable, GL_DEPTH_TEST);
    } else if ((_lastGLCap & DEPTH_COMPARE) && !(cap & DEPTH_COMPARE)) {
      GX_GLCALL(glDisable, GL_DEPTH_TEST);
    }

    if (!(_lastGLCap & DEPTH_UPDATE) && (cap & DEPTH_UPDATE)) {
      GX_GLCALL(glDepthMask, GL_TRUE);
    } else if ((_lastGLCap & DEPTH_UPDATE) && !(cap & DEPTH_UPDATE)) {
      GX_GLCALL(glDepthMask, GL_FALSE);
    }

    if (!(_lastGLCap & CULL) && (cap & CULL)) {
      GX_GLCALL(glEnable, GL_CULL_FACE);
    } else if ((_lastGLCap & CULL) && !(cap & CULL)) {
      GX_GLCALL(glDisable, GL_CULL_FACE);
    }

    if ((cap & CULL) && ((_lastGLCap & CULL) != (cap & CULL))) {
      setCullFace(cap);
    }
  }

  _lastGLCap = cap;
}


// **** Functions ****
std::unique_ptr<Renderer> gx::makeOpenGLRenderer(WindowImpl* impl)
{
  if (!impl->setupGLContext()) {
    return {};
  }

  GX_LOG_INFO("GLAD generator version: ", GLAD_GENERATOR_VERSION);
  GX_LOG_INFO("GL_VENDOR: ", getGLString(GL_VENDOR));
  GX_LOG_INFO("GL_RENDERER: ", getGLString(GL_RENDERER));
  GX_LOG_INFO("GL_VERSION: ", getGLString(GL_VERSION));
  GX_LOG_INFO("GL_SHADING_LANGUAGE_VERSION: ",
              getGLString(GL_SHADING_LANGUAGE_VERSION));

  const int major_ver = GLAD_VERSION_MAJOR(GLVersion);
  const int minor_ver = GLAD_VERSION_MINOR(GLVersion);
  const int ver = (major_ver * 10) + minor_ver;
  if (ver < 33) {
    GX_LOG_ERROR("OpenGL 3.3 or higher is required");
    return {};
  }

#ifdef __APPLE__
  GX_LOG_INFO("OpenGL 3.3 GX_LIB Renderer");
  auto ren = std::make_unique<OpenGLRenderer<33>>();
#else
  std::unique_ptr<Renderer> ren;
  if (ver >= 45) {
    GX_LOG_INFO("OpenGL 4.5 GX_LIB Renderer");
    ren = std::make_unique<OpenGLRenderer<45>>();
  } else if (ver >= 43) {
    GX_LOG_INFO("OpenGL 4.3 GX_LIB Renderer");
    ren = std::make_unique<OpenGLRenderer<43>>();
  } else if (ver >= 42) {
    GX_LOG_INFO("OpenGL 4.2 GX_LIB Renderer");
    ren = std::make_unique<OpenGLRenderer<42>>();
  } else {
    GX_LOG_INFO("OpenGL 3.3 GX_LIB Renderer");
    ren = std::make_unique<OpenGLRenderer<33>>();
  }
#endif

  if (!ren->init(impl)) {
    GX_LOG_ERROR("OpenGLRenderer::init() failed");
    return {};
  }

  return ren;
}
