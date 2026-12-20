// SPDX-License-Identifier: MIT
#pragma once
#include "box3d/math_functions.h"

static inline float b3MeshPairAxes(const b3Vec3* a,const b3Vec3* b,b3Vec3 centres,b3Vec3* result)
{
    b3Vec3 normal;
    float gap;
#define V b3Vec3
#define unit b3Normalize
#define cp b3Cross
#define dp b3Dot
#define sub b3Sub
#define absolute b3AbsFloat
#define lo b3MinFloat
#define hi b3MaxFloat
#define negate b3Neg
#define AIV_PAIR_AXES(...) __VA_ARGS__
#include "mesh_pair_axes.inl"
#undef AIV_PAIR_AXES
#undef V
#undef unit
#undef cp
#undef dp
#undef sub
#undef absolute
#undef lo
#undef hi
#undef negate
    *result=normal;
    return gap;
}
