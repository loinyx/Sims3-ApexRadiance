#pragma once
// The functions of rt_lamp_proxy.h and foliage_vertex_lamps.h that take an absolute value, as compiled in std_abs.cpp: the same
// headers with std::fabs in place of ApexMath::Fabs
#include <cstddef>
#include <cstdint>
namespace StdAbs {
float Fabs(float x);
bool SegTri(const float o[3], const float d[3], const float tri[9], float tMin, float tMax);
int FirstHit(const float* tris, size_t n, const float a[3], const float b[3], float skipA, float skipB, float& tHit);
void AnchorsReset();
void Learn(uint32_t mesh, float scale, const float w[3]);
bool Offset(uint32_t mesh, const float* scales, const float (*rel)[3], int n, const float eye[3], float out[3]);
size_t Count();
} // namespace StdAbs
