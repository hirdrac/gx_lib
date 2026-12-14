//
// gx/DrawList.hh
// Copyright (C) 2026 Richard Bradley
//

#pragma once
#include "Color.hh"
#include "Normal.hh"
#include "Types.hh"
#include <vector>


namespace gx {
  enum CapabilityEnum : int32_t {
    // values for capabilities bitfield
    BLEND = 1,         // use alpha channel for blending
    DEPTH_COMPARE = 2, // do depth buffer check for rendering
    DEPTH_UPDATE = 4,  // update depth buffer when drawing
    DEPTH_TEST = DEPTH_COMPARE | DEPTH_UPDATE,
    CULL_CW = 8,       // cull front face (clockwise)
    CULL_CCW = 16,     // cull back back (counter-clockwise)
  };

  enum class DrawCmd : uint32_t {
    noop = 0,     // <cmd> (1)

    // state / control commands
    framebuffer,  // <cmd id> (2)
    viewport,     // <cmd x y w h> (5)
    viewportFull, // <cmd> (1)
    color,        // <cmd c> (2)
    texture,      // <cmd id> (2)
    lineWidth,    // <cmd w> (2)
    modColor,     // <cmd r g b a> (5)
    capabilities, // <cmd c> (2)
    clearView,    // <cmd r g b a> (5)

    // 2D drawing
    line2,        // <cmd (x y)x2> (5)
    line2C,       // <cmd (x y c)x2> (7)
    lineStart2,   // <cmd x y> (3)
    lineTo2,      // <cmd x y> (3)
    lineStart2C,  // <cmd x y c> (4)
    lineTo2C,     // <cmd x y c> (4)
    triangle2,    // <cmd (x y)x3> (7)
    triangle2T,   // <cmd (x y s t)x3> (13)
    triangle2C,   // <cmd (x y c)x3> (10)
    triangle2TC,  // <cmd (x y s t c)x3> (16)
    quad2,        // <cmd (x y)x4> (9)
    quad2T,       // <cmd (x y s t)x4> (17)
    quad2C,       // <cmd (x y c)x4> (13)
    quad2TC,      // <cmd (x y s t c)x4> (21)
    rectangle,    // <cmd (x y)x2> (5)
    rectangleT,   // <cmd (x y s t)x2> (9)

    // 3D state / control
    normal,       // <cmd n> (2)
    camera,       // <cmd val*32> <33>
    ambient,      // <cmd r, g, b> (4)
    light,        // <cmd x y z r g b> (7)
    clearLights,  // <cmd> (1)

    // 3D drawing
    line3,        // <cmd (x y z)x2> (7)
    line3C,       // <cmd (x y z c)x2> (9)
    lineStart3,   // <cmd x y z> (4)
    lineTo3,      // <cmd x y z> (4)
    lineStart3C,  // <cmd x y z c> (5)
    lineTo3C,     // <cmd x y z c> (5)
    triangle3,    // <cmd (x y z)x3> (10)
    triangle3T,   // <cmd (x y z s t)x3> (16)
    triangle3C,   // <cmd (x y z c)x3> (13)
    triangle3TC,  // <cmd (x y z s t c)x3> (19)
    triangle3CN,  // <cmd (x y z c n)x3> (16)
    triangle3TCN, // <cmd (x y z s t c n)x3> (22)
    quad3,        // <cmd (x y z)x4> (13)
    quad3T,       // <cmd (x y z s t)x4> (21)
    quad3C,       // <cmd (x y z c)x4> (17)
    quad3TC,      // <cmd (x y z s t c)x4> (25)
    quad3CN,      // <cmd (x y z c n)x4> (21)
    quad3TCN,     // <cmd (x y z s t c n)x4> (29)
  };

  struct Vertex2C { float x, y; uint32_t c; };
  struct Vertex2T { float x, y, s, t; };
  struct Vertex2TC { float x, y, s, t; uint32_t c; };

  struct Vertex3C { float x, y, z; uint32_t c; };
  struct Vertex3T { float x, y, z, s, t; };
  struct Vertex3TC { float x, y, z, s, t; uint32_t c; };
  struct Vertex3CN { float x, y, z; uint32_t c, n; };
  struct Vertex3TCN { float x, y, z, s, t; uint32_t c, n; };

  class Value {
   public:
    union {
      int32_t  ival;
      uint32_t uval;
      float    fval;
    };

    Value(int32_t i) : ival{i} { }
    Value(uint32_t u) : uval{u} { }
    Value(float f) : fval{f} { }
  };
  static_assert(sizeof(Value) == 4);
}

class gx::DrawList
{
 public:
  using storage_type = std::vector<Value>;

  // vector-like types & functions
  using const_iterator = storage_type::const_iterator;
  using size_type = storage_type::size_type;

  [[nodiscard]] const_iterator begin() const { return _data.begin(); }
  [[nodiscard]] const_iterator end() const { return _data.end(); }

  [[nodiscard]] const Value* data() const { return _data.data(); }
  [[nodiscard]] size_type size() const { return _data.size(); }

  [[nodiscard]] bool empty() const { return _data.empty(); }
  void clear() { _data.clear(); }

  [[nodiscard]] size_type capacity() const { return _data.capacity(); }
  void reserve(size_type cap) { _data.reserve(cap); }

  void append(const DrawList& dl) {
    _data.insert(_data.end(), dl.begin(), dl.end()); }
  void swap(DrawList& dl) noexcept {
    _data.swap(dl._data); }

  // other functions
  bool sort3D(const Mat4& cameraT);
    // sorts 3D primitives from back to front

  // raw draw commands
  void framebuffer(int32_t id) { add(DrawCmd::framebuffer, id); }
  void viewport(int32_t x, int32_t y, int32_t w, int32_t h) {
    add(DrawCmd::viewport, x, y, w, h); }
  void viewportFull() {
    add(DrawCmd::viewportFull); }

  void color(uint32_t c) { add(DrawCmd::color, c); }
  void color(float r, float g, float b, float a = 1.0f) {
    color(packRGBA8(r, g, b, a)); }
  void color(const Vec3& c, float a = 1.0f) { color(packRGBA8(c, a)); }
  void color(const Vec4& c) { color(packRGBA8(c)); }

  void texture(uint32_t t) {
    add(DrawCmd::texture, t); }

  void normal(uint32_t n) { add(DrawCmd::normal, n); }
  void normal(float x, float y, float z) { normal(packNormal(x,y,z)); }
  void normal(const Vec3& n) { normal(packNormal(n)); }

  void lineWidth(float w) {
    add(DrawCmd::lineWidth, w); }

  void modColor(float r, float g, float b, float a = 1.0f) {
    add(DrawCmd::modColor, r, g, b, a); }
  void modColor(const Vec3& c, float a = 1.0f) {
    modColor(c.r, c.g, c.b, a); }
  void modColor(const Vec4& c) {
    modColor(c.r, c.g, c.b, c.a); }

  void capabilities(int32_t c) {
    add(DrawCmd::capabilities, c); }
  void camera(const Mat4& m1, const Mat4& m2) {
    add(DrawCmd::camera, m1, m2); }
  void ambient(float r, float g, float b) {
    add(DrawCmd::ambient, r, g, b); }
  void ambient(const Vec3& c) {
    ambient(c.r, c.g, c.b); }
  void light(const Vec3& pt, const Vec3& c) {
    add(DrawCmd::light, pt.x, pt.y, pt.z, c.r, c.g, c.b); }
  void clearLights() { add(DrawCmd::clearLights); }

  void clearView(float r, float g, float b, float a = 1.0f) {
    add(DrawCmd::clearView, r, g, b, a); }
  void clearView(const Vec3& c, float a = 1.0f) {
    clearView(c.r, c.g, c.b, a); }
  void clearView(const Vec4& c) {
    clearView(c.r, c.g, c.b, c.a); }

  void line2(Vec2 a, Vec2 b) {
    add(DrawCmd::line2, a.x, a.y, b.x, b.y); }
  void line2C(const Vertex2C& a, const Vertex2C& b) {
    add(DrawCmd::line2C, a.x, a.y, a.c, b.x, b.y, b.c); }
  void lineStart2(Vec2 a) {
    add(DrawCmd::lineStart2, a.x, a.y); }
  void lineTo2(Vec2 a) {
    add(DrawCmd::lineTo2, a.x, a.y); }
  void lineStart2C(const Vertex2C& a) {
    add(DrawCmd::lineStart2C, a.x, a.y, a.c); }
  void lineTo2C(const Vertex2C& a) {
    add(DrawCmd::lineTo2C, a.x, a.y, a.c); }
  void triangle2(Vec2 a, Vec2 b, Vec2 c) {
    add(DrawCmd::triangle2, a.x, a.y, b.x, b.y, c.x, c.y); }
  void triangle2T(const Vertex2T& a, const Vertex2T& b, const Vertex2T& c) {
    add(DrawCmd::triangle2T, a.x, a.y, a.s, a.t, b.x, b.y, b.s, b.t,
        c.x, c.y, c.s, c.t); }
  void triangle2C(const Vertex2C& a, const Vertex2C& b, const Vertex2C& c) {
    add(DrawCmd::triangle2C, a.x, a.y, a.c, b.x, b.y, b.c, c.x, c.y, c.c); }
  void triangle2TC(const Vertex2TC& a, const Vertex2TC& b, const Vertex2TC& c) {
    add(DrawCmd::triangle2TC, a.x, a.y, a.s, a.t, a.c,
        b.x, b.y, b.s, b.t, b.c, c.x, c.y, c.s, c.t, c.c); }
  void quad2(Vec2 a, Vec2 b, Vec2 c, Vec2 d) {
    add(DrawCmd::quad2, a.x, a.y, b.x, b.y, c.x, c.y, d.x, d.y); }
  void quad2T(const Vertex2T& a, const Vertex2T& b, const Vertex2T& c,
              const Vertex2T& d) {
    add(DrawCmd::quad2T, a.x, a.y, a.s, a.t, b.x, b.y, b.s, b.t,
        c.x, c.y, c.s, c.t, d.x, d.y, d.s, d.t); }
  void quad2C(const Vertex2C& a, const Vertex2C& b, const Vertex2C& c,
              const Vertex2C& d) {
    add(DrawCmd::quad2C, a.x, a.y, a.c, b.x, b.y, b.c, c.x, c.y, c.c,
        d.x, d.y, d.c); }
  void quad2TC(const Vertex2TC& a, const Vertex2TC& b, const Vertex2TC& c,
               const Vertex2TC& d) {
    add(DrawCmd::quad2TC, a.x, a.y, a.s, a.t, a.c, b.x, b.y, b.s, b.t, b.c,
        c.x, c.y, c.s, c.t, c.c, d.x, d.y, d.s, d.t, d.c); }
  void rectangle(Vec2 a, Vec2 b) {
    add(DrawCmd::rectangle, a.x, a.y, b.x, b.y); }
  void rectangleT(const Vertex2T& a, const Vertex2T& b) {
    add(DrawCmd::rectangleT, a.x, a.y, a.s, a.t, b.x, b.y, b.s, b.t); }

  void line3(const Vec3& a, const Vec3& b) {
    add(DrawCmd::line3, a.x, a.y, a.z, b.x, b.y, b.z); }
  void line3C(const Vertex3C& a, const Vertex3C& b) {
    add(DrawCmd::line3C, a.x, a.y, a.z, a.c, b.x, b.y, b.z, b.c); }
  void lineStart3(const Vec3& a) {
    add(DrawCmd::lineStart3, a.x, a.y, a.z); }
  void lineTo3(const Vec3& a) {
    add(DrawCmd::lineTo3, a.x, a.y, a.z); }
  void lineStart3C(const Vertex3C& a) {
    add(DrawCmd::lineStart3C, a.x, a.y, a.z, a.c); }
  void lineTo3C(const Vertex3C& a) {
    add(DrawCmd::lineTo3C, a.x, a.y, a.z, a.c); }
  void triangle3(const Vec3& a, const Vec3& b, const Vec3& c) {
    add(DrawCmd::triangle3, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z); }
  void triangle3T(const Vertex3T& a, const Vertex3T& b, const Vertex3T& c) {
    add(DrawCmd::triangle2T, a.x, a.y, a.z, a.s, a.t, b.x, b.y, b.z, b.s, b.t,
        c.x, c.y, c.z, c.s, c.t); }
  void triangle3C(const Vertex3C& a, const Vertex3C& b, const Vertex3C& c) {
    add(DrawCmd::triangle3C, a.x, a.y, a.z, a.c, b.x, b.y, b.z, b.c,
        c.x, c.y, c.z, c.c); }
  void triangle3TC(const Vertex3TC& a, const Vertex3TC& b, const Vertex3TC& c) {
    add(DrawCmd::triangle3TC, a.x, a.y, a.z, a.s, a.t, a.c,
        b.x, b.y, b.z, b.s, b.t, b.c, c.x, c.y, c.z, c.s, c.t, c.c); }
  void triangle3CN(const Vertex3CN& a, const Vertex3CN& b, const Vertex3CN& c) {
    add(DrawCmd::triangle3CN, a.x, a.y, a.z, a.c, a.n,
        b.x, b.y, b.z, b.c, b.n, c.x, c.y, c.z, c.c, c.n); }
  void triangle3TCN(const Vertex3TCN& a, const Vertex3TCN& b,
                    const Vertex3TCN& c) {
    add(DrawCmd::triangle3TCN, a.x, a.y, a.z, a.s, a.t, a.c, a.n,
        b.x, b.y, b.z, b.s, b.t, b.c, b.n, c.x, c.y, c.z, c.s, c.t, c.c, c.n); }
  void quad3(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
    add(DrawCmd::quad3,
        a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z, d.x, d.y, d.z); }
  void quad3T(const Vertex3T& a, const Vertex3T& b, const Vertex3T& c,
              const Vertex3T& d) {
    add(DrawCmd::quad3T, a.x, a.y, a.z, a.s, a.t, b.x, b.y, b.z, b.s, b.t,
        c.x, c.y, c.z, c.s, c.t, d.x, d.y, d.z, d.s, d.t); }
  void quad3C(const Vertex3C& a, const Vertex3C& b, const Vertex3C& c,
              const Vertex3C& d) {
    add(DrawCmd::quad3C,
        a.x, a.y, a.z, a.c, b.x, b.y, b.z, b.c,
        c.x, c.y, c.z, c.c, d.x, d.y, d.z, d.c); }
  void quad3TC(const Vertex3TC& a, const Vertex3TC& b,
               const Vertex3TC& c, const Vertex3TC& d) {
    add(DrawCmd::quad3TC,
        a.x, a.y, a.z, a.s, a.t, a.c, b.x, b.y, b.z, b.s, b.t, b.c,
        c.x, c.y, c.z, c.s, c.t, c.c, d.x, d.y, d.z, d.s, d.t, d.c); }
  void quad3CN(const Vertex3CN& a, const Vertex3CN& b,
               const Vertex3CN& c, const Vertex3CN& d) {
    add(DrawCmd::quad3CN,
        a.x, a.y, a.z, a.c, a.n, b.x, b.y, b.z, b.c, b.n,
        c.x, c.y, c.z, c.c, c.n, d.x, d.y, d.z, d.c, d.n); }
  void quad3TCN(const Vertex3TCN& a, const Vertex3TCN& b,
                const Vertex3TCN& c, const Vertex3TCN& d) {
    add(DrawCmd::quad3TCN,
        a.x, a.y, a.z, a.s, a.t, a.c, a.n, b.x, b.y, b.z, b.s, b.t, b.c, b.n,
        c.x, c.y, c.z, c.s, c.t, c.c, c.n, d.x, d.y, d.z, d.s, d.t, d.c, d.n); }

 private:
  storage_type _data;

  void add(DrawCmd cmd, const Mat4& m1, const Mat4& m2) {
    _data.push_back(uint32_t(cmd));
    _data.insert(_data.end(), m1.begin(), m1.end());
    _data.insert(_data.end(), m2.begin(), m2.end());
  }

  template<class... Args>
  void add(DrawCmd cmd, const Args&... args) {
    if constexpr (sizeof...(args) == 0) {
      _data.push_back(uint32_t(cmd));
    } else {
      _data.insert(_data.end(), {uint32_t(cmd), args...});
    }
  }
};

// non-member functions
namespace gx {
  inline void swap(DrawList& a, DrawList& b) noexcept { a.swap(b); }
}
