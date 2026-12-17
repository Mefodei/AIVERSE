// Regression: GCC 13/14 at -O2 vectorised the row loop of mat4::operator* and read a mat4 member with aligned SSE
// (mulps m128) when the member sat 8 mod 16 inside a 16-aligned object (Renderer3D::lightViewProj_ * world crashed
// every Linux GCC client and aiverse_tests on the first model draw). mat4 is 4-aligned; the product must work at every
// member offset and give exactly the reference sums (same products, same order).
#include "engine/render/Math3D.h"
#include <cstdio>
#include <cstring>
#include <new>

using aiverse::render::mat4;

#if defined(_MSC_VER)
#define AIVERSE_TEST_NOINLINE __declspec(noinline)
#else
#define AIVERSE_TEST_NOINLINE __attribute__((noinline))
#endif

// External linkage on purpose: inside an anonymous namespace GCC propagated the call site's alignment and did not
// reproduce the miscompile.
struct alignas(16) Lane { float v[4]; };
// Plain structs (a class template did not reproduce the miscompile with GCC 13).
#define AIVERSE_HOLDER(Name, Pad)                                                                                       \
    struct Name {                                                                                                     \
        Lane lane;       /* makes the holder 16-aligned */                                                            \
        char pad[Pad];   /* member offset 16 + Pad */                                                                 \
        mat4 member;                                                                                                  \
        AIVERSE_TEST_NOINLINE mat4 left(const mat4& w) const { return member * w; }                                   \
        AIVERSE_TEST_NOINLINE mat4 right(const mat4& w) const { return w * member; }                                  \
        /* the crashing shape (Renderer3D::sunCasterVisible): product used in the same function */                    \
        AIVERSE_TEST_NOINLINE float used(const mat4& w) const {                                                       \
            const mat4 x = member * w;                                                                                \
            return x.m[0] + x.m[5] + x.m[10] + x.m[15];                                                               \
        }                                                                                                             \
    };
AIVERSE_HOLDER(Holder4, 4)
AIVERSE_HOLDER(Holder8, 8)
AIVERSE_HOLDER(Holder12, 12)
AIVERSE_HOLDER(Holder16, 16)
#undef AIVERSE_HOLDER
#undef AIVERSE_TEST_NOINLINE

namespace {
mat4 sample(float seed) {
    mat4 r;
    for (int i = 0; i < 16; ++i) r.m[i] = seed + float(i) * 0.37f - float(i * i) * 0.011f;
    return r;
}
mat4 reference(const mat4& a, const mat4& b) {
    volatile float s;   // plain scalar sums in the same order
    mat4 r;
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            s = 0;
            for (int k = 0; k < 4; ++k) s = s + a.m[k * 4 + rr] * b.m[c * 4 + k];
            r.m[c * 4 + rr] = s;
        }
    return r;
}
int failures = 0;
template <class Holder> void check() {
    constexpr std::align_val_t alignment{64};   // std::aligned_alloc does not exist in the MSVC and MinGW runtimes
    void* p = ::operator new(256, alignment);
    auto* h = new (p) Holder{};
    h->member = sample(1.5f + float(sizeof(Holder)));
    const mat4 w = sample(-0.25f);
    const mat4 l = h->left(w), r = h->right(w);
    const mat4 lw = reference(h->member, w), rw = reference(w, h->member);
    const float u = h->used(w);
    volatile float uw = lw.m[0]; uw = uw + lw.m[5]; uw = uw + lw.m[10]; uw = uw + lw.m[15];
    if (std::memcmp(l.m, lw.m, sizeof l.m) || std::memcmp(r.m, rw.m, sizeof r.m) || std::memcmp(&u, (const void*)&uw, sizeof u)) {
        ++failures;
        std::printf("FAIL member offset %d\n", int(reinterpret_cast<char*>(&h->member) - reinterpret_cast<char*>(h)));
    }
    ::operator delete(p, alignment);
}
} // namespace

int main() {
    check<Holder4>(); check<Holder8>(); check<Holder12>(); check<Holder16>();
    std::printf("math3d_alignment: failures=%d\n", failures);
    return failures ? 1 : 0;
}
