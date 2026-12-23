// A frame of simple solid objects for the web demos. A scene lists its solids in metres (x right, y up, z towards the
// viewer) without a device, so tests read the same list. ShapeView draws the list with Renderer3D.
#pragma once
#include "engine/render/Math3D.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace aiverse::demo {
using render::float3;
using render::mat4;
inline constexpr float kPi = std::numbers::pi_v<float>;

// Colour 0xRRGGBB. `glow` 0..1 is light of its own, `alpha` below 1 is glass.
struct Paint {
    uint32_t rgb = 0xffffff;
    float glow = 0, alpha = 1, gloss = .25f;
    Paint(uint32_t c, float light = 0, float opacity = 1, float shine = .25f) : rgb(c), glow(light), alpha(opacity), gloss(shine) {}
};
enum class Solid : uint8_t { Box, Rounded, Cylinder, Cone, Ball, Ring, Crystal, Wedge };
struct Piece {
    Solid solid;
    mat4 world;
    float3 size; // Rounded: box size and the radius of its edges in `detail`. Ring: tube / radius in `detail`
    float detail;
    Paint paint;
};

class Shapes {
public:
    std::vector<Piece> pieces;
    // Everything added until the end of the scope is placed by `m`.
    class Place {
    public:
        Place(Shapes& s, const mat4& m) : shapes_(s), before_(s.at_) { s.at_ = s.at_ * m; }
        ~Place() { shapes_.at_ = before_; }
        Place(const Place&) = delete;
    private:
        Shapes& shapes_;
        mat4 before_;
    };
    static mat4 at(float3 p, float yaw = 0, float size = 1) { return mat4::translate(p) * mat4::rotateY(yaw) * mat4::scale({size, size, size}); }

    void box(float3 centre, float3 size, Paint p, float yaw = 0, float edge = .05f) {
        if (size.x <= 0 || size.y <= 0 || size.z <= 0) return;
        const float r = std::min({edge, size.x * .45f, size.y * .45f, size.z * .45f});
        add(Solid::Rounded, at(centre, yaw), p, size, r);
    }
    // A box of changing size: sharp edges, one shared mesh.
    void bar(float3 centre, float3 size, Paint p, float yaw = 0) {
        if (size.x > 0 && size.y > 0 && size.z > 0) add(Solid::Box, at(centre, yaw) * mat4::scale(size), p);
    }
    void rod(float3 a, float3 b, float radius, Paint p) { along(Solid::Cylinder, a, b, radius, p); }
    void cone(float3 base, float3 tip, float radius, Paint p) { along(Solid::Cone, base, tip, radius, p); }
    void crystal(float3 bottom, float3 top, float radius, Paint p) { along(Solid::Crystal, bottom, top, radius, p); }
    void ball(float3 c, float radius, Paint p) { add(Solid::Ball, mat4::translate(c) * mat4::scale({radius, radius, radius}), p); }
    void ellipsoid(float3 c, float3 radii, Paint p) { add(Solid::Ball, mat4::translate(c) * mat4::scale(radii), p); }
    void ring(float3 c, float3 axis, float radius, float tube, Paint p) {
        add(Solid::Ring, mat4::translate(c) * turn(axis) * mat4::scale({radius, radius, radius}), p, {}, std::round(tube / radius * 100) * .01f);
    }
    // A plate with three corners, `thick` downwards.
    void wedge(float3 a, float3 b, float3 c, float thick, Paint p) {
        const float3 u = b - a, v = c - a;
        mat4 m;
        for (int i = 0; i < 3; ++i) { m.at(i, 0) = (&u.x)[i]; m.at(i, 1) = i == 1 ? thick : 0; m.at(i, 2) = (&v.x)[i]; m.at(i, 3) = (&a.x)[i]; }
        add(Solid::Wedge, m, p);
    }
    void arrow(float3 a, float3 b, float radius, Paint p) {
        const float3 d = render::normalize(b - a), neck = b - d * (radius * 5);
        rod(a, neck, radius, p); cone(neck, b, radius * 2.6f, p);
    }
    // A small robot that looks along +z before `yaw`. `stride` is the phase of its walk, 0 stands still.
    void robot(float3 feet, float yaw, Paint p, float stride = 0, float size = 1) {
        const Place here(*this, at(feet, yaw, size));
        const Paint dark{0x16202c, 0, p.alpha, .5f}, eye{0xeaf6ff, .9f, p.alpha};
        const float swing = std::sin(stride) * .22f, hop = std::abs(std::sin(stride)) * .04f;
        for (float side : {-1.f, 1.f}) {
            rod({side * .17f, .62f + hop, 0}, {side * .17f, .10f, side * swing}, .085f, p);
            box({side * .17f, .06f, side * swing + .05f}, {.21f, .12f, .34f}, dark);
            rod({side * .40f, 1.12f + hop, 0}, {side * .48f, .70f + hop, -side * swing}, .075f, p);
            ball({side * .48f, .68f + hop, -side * swing}, .10f, dark);
        }
        box({0, .92f + hop, 0}, {.68f, .66f, .46f}, p, 0, .14f);
        ball({0, .96f + hop, .23f}, .08f, eye);
        rod({0, 1.2f + hop, 0}, {0, 1.34f + hop, 0}, .09f, dark);
        box({0, 1.58f + hop, 0}, {.74f, .54f, .56f}, p, 0, .17f);
        box({0, 1.58f + hop, .245f}, {.58f, .30f, .12f}, dark, 0, .06f);
        for (float side : {-1.f, 1.f}) ball({side * .14f, 1.59f + hop, .30f}, .055f, eye);
    }

private:
    static mat4 turn(float3 axis) { // local +y becomes `axis`
        const float3 y = render::normalize(axis), helper = std::abs(y.y) > .99f ? float3{1, 0, 0} : float3{0, 1, 0};
        const float3 x = render::normalize(render::cross(helper, y)), z = render::cross(x, y);
        mat4 m;
        for (int i = 0; i < 3; ++i) { m.at(i, 0) = (&x.x)[i]; m.at(i, 1) = (&y.x)[i]; m.at(i, 2) = (&z.x)[i]; }
        return m;
    }
    void along(Solid s, float3 a, float3 b, float radius, Paint p) {
        const float3 d = b - a;
        const float length = std::sqrt(render::dot(d, d));
        if (length > 1e-4f) add(s, mat4::translate(a) * turn(d) * mat4::scale({radius, length, radius}), p);
    }
    void add(Solid s, const mat4& m, Paint p, float3 size = {1, 1, 1}, float detail = 0) { pieces.push_back({s, at_ * m, size, detail, p}); }
    mat4 at_;
};
} // namespace aiverse::demo
