// rt_lamp_proxy.h and foliage_vertex_lamps.h compiled with std::fabs in place of ApexMath::Fabs, under other namespace names
// (lamp_proxy_abs.h). What the two headers include comes first, so that nothing else changes.
#include "lamp_proxy_abs.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <utility>
#include <vector>
#include "features/fast_math.h"
#include "features/lamp_reach.h"
#include "features/open_rooms_above.h"
#include "features/wall_openings.h"
namespace ApexMath {
inline float StdFabs(float x) { return std::fabs(x); }
} // namespace ApexMath
#define Fabs StdFabs
#define RtLampProxy RtLampProxyStdAbs
#define FoliageVertexLamps FoliageVertexLampsStdAbs
#include "features/foliage_vertex_lamps.h"
#include "features/rt_lamp_proxy.h"
#undef Fabs

namespace StdAbs {
static FoliageVertexLamps::EyeAnchors g_anchors;
static RtLampProxy::Tri TriOf(const float* v) {
    RtLampProxy::Tri t;
    std::memcpy(t.v, v, sizeof t.v);
    return t;
}
float Fabs(float x) { return std::fabs(x); }
bool SegTri(const float o[3], const float d[3], const float tri[9], float tMin, float tMax) { return RtLampProxy::SegTri(o, d, TriOf(tri), tMin, tMax); }
int FirstHit(const float* tris, size_t n, const float a[3], const float b[3], float skipA, float skipB, float& tHit) {
    RtLampProxy::Mesh m;
    for (size_t i = 0; i < n; i++) m.tris.push_back(TriOf(tris + 9 * i));
    return RtLampProxy::FirstHit(m, a, b, skipA, skipB, tHit);
}
void AnchorsReset() { g_anchors = {}; }
void Learn(uint32_t mesh, float scale, const float w[3]) { g_anchors.Learn(mesh, scale, w); }
bool Offset(uint32_t mesh, const float* scales, const float (*rel)[3], int n, const float eye[3], float out[3]) { return g_anchors.Offset(mesh, scales, rel, n, eye, out); }
size_t Count() { return g_anchors.Count(); }
} // namespace StdAbs
