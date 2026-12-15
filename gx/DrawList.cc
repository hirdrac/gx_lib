//
// gx/DrawList.cc
// Copyright (C) 2026 Richard Bradley
//

// TODO: use poly center point for sorting

#include "DrawList.hh"
#include "Logger.hh"
#include <vector>
#include <algorithm>
using namespace gx;


namespace {
  [[nodiscard]] uint32_t uval(const Value*& d) {
    return (d++)->uval; }
  [[nodiscard]] float fval(const Value*& d) {
    return (d++)->fval; }
  [[nodiscard]] Vec3 getVec3(const Value*& d) {
    return {fval(d), fval(d), fval(d)}; }
  [[nodiscard]] Vertex3C getVertex3C(const Value*& d) {
    return {fval(d), fval(d), fval(d), uval(d)}; }
  [[nodiscard]] Vertex3T getVertex3T(const Value*& d) {
    return {fval(d), fval(d), fval(d), fval(d), fval(d)}; }
  [[nodiscard]] Vertex3TC getVertex3TC(const Value*& d) {
    return {fval(d), fval(d), fval(d), fval(d), fval(d), uval(d)}; }
  [[nodiscard]] Vertex3CN getVertex3CN(const Value*& d) {
    return {fval(d), fval(d), fval(d), uval(d), uval(d)}; }
  [[nodiscard]] Vertex3TCN getVertex3TCN(const Value*& d) {
    return {fval(d), fval(d), fval(d), fval(d), fval(d), uval(d), uval(d)}; }
}

bool DrawList::sort3D(const Mat4& cameraT)
{
  uint32_t v = 0, p = 0;
  const Value* dEnd = data() + size();

  // count vertices/polys
  for (const Value* d = data(); d < dEnd;) {
    const DrawCmd cmd{d->uval};
    switch (cmd) {
      case DrawCmd::noop:         d += 1; break;
      case DrawCmd::triangle3:    d += 10; v += 3; ++p; break;
      case DrawCmd::triangle3T:   d += 16; v += 3; ++p; break;
      case DrawCmd::triangle3C:   d += 13; v += 3; ++p; break;
      case DrawCmd::triangle3TC:  d += 19; v += 3; ++p; break;
      case DrawCmd::triangle3CN:  d += 16; v += 3; ++p; break;
      case DrawCmd::triangle3TCN: d += 22; v += 3; ++p; break;
      case DrawCmd::quad3:        d += 13; v += 4; ++p; break;
      case DrawCmd::quad3T:       d += 21; v += 4; ++p; break;
      case DrawCmd::quad3C:       d += 17; v += 4; ++p; break;
      case DrawCmd::quad3TC:      d += 25; v += 4; ++p; break;
      case DrawCmd::quad3CN:      d += 21; v += 4; ++p; break;
      case DrawCmd::quad3TCN:     d += 29; v += 4; ++p; break;

      case DrawCmd::normal:       d += 2; break;
      case DrawCmd::color:        d += 2; break;

      default:
        GX_LOG_ERROR("unsupported primitive for 3D sorting: ", int(cmd));
        return false;
    }
  }

  // build vertex/poly data
  std::vector<Vertex3TCN> vertices;
  vertices.reserve(v);

  struct Poly { DrawCmd cmd; uint32_t vStart; float z; };
  std::vector<Poly> polys;
  polys.reserve(p);

  uint32_t color = 0;
  uint32_t normal = 0;
  v = 0;
  for (const Value* d = data(); d < dEnd;) {
    const DrawCmd cmd{uval(d)};
    switch (cmd) {
      case DrawCmd::triangle3: {
        const auto v0 = getVec3(d), v1 = getVec3(d), v2 = getVec3(d);
        vertices.push_back({v0.x, v0.y, v0.z, 0, 0, color, normal});
        vertices.push_back({v1.x, v1.y, v1.z, 0, 0, color, normal});
        vertices.push_back({v2.x, v2.y, v2.z, 0, 0, color, normal});
        polys.push_back(
          {DrawCmd::triangle3CN, v, multPoint(v0, cameraT).z});
        v += 3;
        break;
      }
      case DrawCmd::triangle3T: {
        const auto v0 = getVertex3T(d), v1 = getVertex3T(d),
          v2 = getVertex3T(d);
        vertices.push_back({v0.x, v0.y, v0.z, v0.s, v0.t, color, normal});
        vertices.push_back({v1.x, v1.y, v1.z, v1.s, v1.t, color, normal});
        vertices.push_back({v2.x, v2.y, v2.z, v2.s, v2.t, color, normal});
        polys.push_back(
          {DrawCmd::triangle3TCN, v, multPoint({v0.x, v0.y, v0.z}, cameraT).z});
        v += 3;
        break;
      }
      case DrawCmd::triangle3C: {
        const auto v0 = getVertex3C(d), v1 = getVertex3C(d),
          v2 = getVertex3C(d);
        vertices.push_back({v0.x, v0.y, v0.z, 0, 0, v0.c, normal});
        vertices.push_back({v1.x, v1.y, v1.z, 0, 0, v1.c, normal});
        vertices.push_back({v2.x, v2.y, v2.z, 0, 0, v2.c, normal});
        polys.push_back(
          {DrawCmd::triangle3CN, v, multPoint({v0.x, v0.y, v0.z}, cameraT).z});
        v += 3;
        break;
      }
      case DrawCmd::triangle3TC: {
        const auto v0 = getVertex3TC(d), v1 = getVertex3TC(d),
          v2 = getVertex3TC(d);
        vertices.push_back({v0.x, v0.y, v0.z, v0.s, v0.t, v0.c, normal});
        vertices.push_back({v1.x, v1.y, v1.z, v1.s, v1.t, v1.c, normal});
        vertices.push_back({v2.x, v2.y, v2.z, v2.s, v2.t, v2.c, normal});
        polys.push_back(
          {DrawCmd::triangle3TCN, v, multPoint({v0.x, v0.y, v0.z}, cameraT).z});
        v += 3;
        break;
      }
      case DrawCmd::triangle3CN: {
        const auto v0 = getVertex3CN(d), v1 = getVertex3CN(d),
          v2 = getVertex3CN(d);
        vertices.push_back({v0.x, v0.y, v0.z, 0, 0, v0.c, v0.n});
        vertices.push_back({v1.x, v1.y, v1.z, 0, 0, v1.c, v1.n});
        vertices.push_back({v2.x, v2.y, v2.z, 0, 0, v2.c, v2.n});
        polys.push_back(
          {DrawCmd::triangle3CN, v, multPoint({v0.x, v0.y, v0.z}, cameraT).z});
        v += 3;
        break;
      }
      case DrawCmd::triangle3TCN: {
        const auto v0 = getVertex3TCN(d), v1 = getVertex3TCN(d),
          v2 = getVertex3TCN(d);
        vertices.push_back(v0);
        vertices.push_back(v1);
        vertices.push_back(v2);
        polys.push_back(
          {DrawCmd::triangle3TCN, v, multPoint({v0.x, v0.y, v0.z}, cameraT).z});
        v += 3;
        break;
      }
      case DrawCmd::quad3: {
        const auto v0 = getVec3(d), v1 = getVec3(d),
          v2 = getVec3(d), v3 = getVec3(d);
        vertices.push_back({v0.x, v0.y, v0.z, 0, 0, color, normal});
        vertices.push_back({v1.x, v1.y, v1.z, 0, 0, color, normal});
        vertices.push_back({v2.x, v2.y, v2.z, 0, 0, color, normal});
        vertices.push_back({v3.x, v3.y, v3.z, 0, 0, color, normal});
        polys.push_back(
          {DrawCmd::quad3CN, v, multPoint(v0, cameraT).z});
        v += 4;
        break;
      }
      case DrawCmd::quad3T: {
        const auto v0 = getVertex3T(d), v1 = getVertex3T(d),
          v2 = getVertex3T(d), v3 = getVertex3T(d);
        vertices.push_back({v0.x, v0.y, v0.z, v0.s, v0.t, color, normal});
        vertices.push_back({v1.x, v1.y, v1.z, v1.s, v1.t, color, normal});
        vertices.push_back({v2.x, v2.y, v2.z, v2.s, v2.t, color, normal});
        vertices.push_back({v3.x, v3.y, v3.z, v3.s, v3.t, color, normal});
        polys.push_back(
          {DrawCmd::quad3TCN, v, multPoint({v0.x, v0.y, v0.z}, cameraT).z});
        v += 4;
        break;
      }
      case DrawCmd::quad3C: {
        const auto v0 = getVertex3C(d), v1 = getVertex3C(d),
          v2 = getVertex3C(d), v3 = getVertex3C(d);
        vertices.push_back({v0.x, v0.y, v0.z, 0, 0, v0.c, normal});
        vertices.push_back({v1.x, v1.y, v1.z, 0, 0, v1.c, normal});
        vertices.push_back({v2.x, v2.y, v2.z, 0, 0, v2.c, normal});
        vertices.push_back({v3.x, v3.y, v3.z, 0, 0, v3.c, normal});
        polys.push_back(
          {DrawCmd::quad3CN, v, multPoint({v0.x, v0.y, v0.z}, cameraT).z});
        v += 4;
        break;
      }
      case DrawCmd::quad3TC: {
        const auto v0 = getVertex3TC(d), v1 = getVertex3TC(d),
          v2 = getVertex3TC(d), v3 = getVertex3TC(d);
        vertices.push_back({v0.x, v0.y, v0.z, v0.s, v0.t, v0.c, normal});
        vertices.push_back({v1.x, v1.y, v1.z, v1.s, v1.t, v1.c, normal});
        vertices.push_back({v2.x, v2.y, v2.z, v2.s, v2.t, v2.c, normal});
        vertices.push_back({v3.x, v3.y, v3.z, v3.s, v3.t, v3.c, normal});
        polys.push_back(
          {DrawCmd::quad3TCN, v, multPoint({v0.x, v0.y, v0.z}, cameraT).z});
        v += 4;
        break;
      }
      case DrawCmd::quad3CN: {
        const auto v0 = getVertex3CN(d), v1 = getVertex3CN(d),
          v2 = getVertex3CN(d), v3 = getVertex3CN(d);
        vertices.push_back({v0.x, v0.y, v0.z, 0, 0, v0.c, v0.n});
        vertices.push_back({v1.x, v1.y, v1.z, 0, 0, v1.c, v1.n});
        vertices.push_back({v2.x, v2.y, v2.z, 0, 0, v2.c, v2.n});
        vertices.push_back({v3.x, v3.y, v3.z, 0, 0, v3.c, v3.n});
        polys.push_back(
          {DrawCmd::quad3CN, v, multPoint({v0.x, v0.y, v0.z}, cameraT).z});
        v += 4;
        break;
      }
      case DrawCmd::quad3TCN: {
        const auto v0 = getVertex3TCN(d), v1 = getVertex3TCN(d),
          v2 = getVertex3TCN(d), v3 = getVertex3TCN(d);
        vertices.push_back(v0);
        vertices.push_back(v1);
        vertices.push_back(v2);
        vertices.push_back(v3);
        polys.push_back(
          {DrawCmd::quad3TCN, v, multPoint({v0.x, v0.y, v0.z}, cameraT).z});
        v += 4;
        break;
      }

      case DrawCmd::normal:
        normal = uval(d); break;
      case DrawCmd::color:
        color = uval(d); break;

      default:
        break; // must be noop
    }
  }

  // sort polys by descending Z order
  std::sort(polys.begin(), polys.end(),
            [](auto& a, auto& b) { return a.z > b.z; });

  // repopulate drawlist with sorted polys
  _data.clear();
  for (auto& poly : polys) {
    const auto i = poly.vStart;
    const auto& v0 = vertices[i];
    const auto& v1 = vertices[i+1];
    const auto& v2 = vertices[i+2];
    switch (poly.cmd) {
      default: break;
      case DrawCmd::triangle3CN:
        add(DrawCmd::triangle3CN,
            v0.x, v0.y, v0.z, v0.c, v0.n,
            v1.x, v1.y, v1.z, v1.c, v1.n,
            v2.x, v2.y, v2.z, v2.c, v2.n);
        break;
      case DrawCmd::triangle3TCN:
        add(DrawCmd::triangle3TCN,
            v0.x, v0.y, v0.z, v0.s, v0.t, v0.c, v0.n,
            v1.x, v1.y, v1.z, v1.s, v1.t, v1.c, v1.n,
            v2.x, v2.y, v2.z, v2.s, v2.t, v2.c, v2.n);
        break;
      case DrawCmd::quad3CN: {
        const auto& v3 = vertices[i+3];
        add(DrawCmd::quad3CN,
            v0.x, v0.y, v0.z, v0.c, v0.n,
            v1.x, v1.y, v1.z, v1.c, v1.n,
            v2.x, v2.y, v2.z, v2.c, v2.n,
            v3.x, v3.y, v3.z, v3.c, v3.n);
        break;
      }
      case DrawCmd::quad3TCN: {
        const auto& v3 = vertices[i+3];
        add(DrawCmd::quad3TCN,
            v0.x, v0.y, v0.z, v0.s, v0.t, v0.c, v0.n,
            v1.x, v1.y, v1.z, v1.s, v1.t, v1.c, v1.n,
            v2.x, v2.y, v2.z, v2.s, v2.t, v2.c, v2.n,
            v3.x, v3.y, v3.z, v3.s, v3.t, v3.c, v3.n);
        break;
      }
    }
  }

  return true;
}
