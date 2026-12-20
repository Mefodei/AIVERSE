#pragma once
#include <box3d/math_functions.h>
namespace aiverse::physics {
// p and q hold the six world-space vertices at the ends of one motion segment.
inline float meshSweep(const b3Vec3* p,const b3Vec3* q,float skin,b3Vec3& axis){
#define V b3Vec3
#define zero b3Vec3_zero
#define unit b3Normalize
#define cp b3Cross
#define dp b3Dot
#define sub b3Sub
#define absolute b3AbsFloat
#define lo b3MinFloat
#define hi b3MaxFloat
#define negate b3Neg
#define mixPoint b3Lerp
#define AIV_PAIR_AXES(...) __VA_ARGS__
    auto axes=[](const V* a,const V* b,V centres,V& normal){
        float gap;
#include "third_party/box3d/src/mesh_pair_axes.inl"
        return gap;
    };
#define AIV_AXES_BODY gap=axes(a,b,centres,normal);
#define AIV_SWEEP(...) __VA_ARGS__
#include "MeshSweep.inl"
#undef AIV_SWEEP
#undef AIV_AXES_BODY
#undef AIV_PAIR_AXES
#undef V
#undef zero
#undef unit
#undef cp
#undef dp
#undef sub
#undef absolute
#undef lo
#undef hi
#undef negate
#undef mixPoint
    axis=normal;
    return fraction;
}
}

namespace aiverse::physics {
inline b3Vec3 meshImpactImpulse(b3Vec3 relative,b3Vec3 normal,b3Vec3 ra,b3Vec3 rb,
                                float invMass,float invA,float invB,float bounce,float friction){
#define V b3Vec3
#define dp b3Dot
#define cp b3Cross
#define times b3MulSV
#define plus b3Add
#define minusV b3Sub
#define lo b3MinFloat
#define magnitude b3Length
#define AIV_IMPACT(...) __VA_ARGS__
#include "MeshImpact.inl"
#undef AIV_IMPACT
#undef magnitude
#undef lo
#undef minusV
#undef plus
#undef times
#undef cp
#undef dp
#undef V
    return impulse;
}
}
