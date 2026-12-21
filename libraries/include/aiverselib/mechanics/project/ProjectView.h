#pragma once
#include "PhysicsActions.h"
#include "RulesActions.h"
#include "TimeView.h"
#include <bit>

namespace aiverse::lib::mechanics::authoring {

// GPU-TWIN: exempt — bounded presentation of existing ECS relationships.
// SIMD: exempt — sparse optional markers on authored entities, no gameplay kernel.
// All geometry is transient. A view type omitted by the project produces no marker.
inline void projectViewerBodies(const game::GameCore& host, const World& world, uint8_t viewer,
                                std::vector<game::NativeModule::Body>& out) {
    if (!time_view::admitted(world,viewer)) return;
    appendTimeView(host, world, viewer, out);
    const auto& types = host.rules();
    const auto start = out.size();
    constexpr size_t budget = 128;
    auto marker = [&](int type, Vec3 point, int liftCm, float diameter, float height) {
        if (type < 0 || type > UINT16_MAX || size_t(type) >= types.types.size() || out.size()-start >= budget) return;
        auto& body = out.emplace_back();
        body.type = uint16_t(type);
        body.pos = point;
        body.pos.y += Real::fromRatio(liftCm, 100);
        body.posed = body.hasY = true;
        body.scale[0] = body.scale[2] = diameter;
        body.scale[1] = height;
        body.facing = {1_fx,{},{}};
    };
    auto position = [&](Entity e) -> const Vec3* {
        if (!physics_actions::available(world,e,viewer)) return nullptr;
        return &world.tryGetConst<Transform>(e)->pos;
    };
    auto link = [&](int type, const Vec3& a, const Vec3& b, int liftCm) {
        if (type < 0) return;
        for (int i=1;i<8;++i)
            marker(type, a+(b-a)*Real::fromRatio(i,8), liftCm, 0.125f, 0.13f);
    };

    const int nexus = types.findType("nexus_view");
    if (nexus >= 0) world.eachExistingConst<NexusDamageLink>([&](Entity e, const auto& edge) {
        if (e.index >= edge.peer.index || out.size()-start >= budget) return;
        const auto* reverse = world.tryGetConst<NexusDamageLink>(edge.peer);
        const auto* a = position(e);
        const auto* b = position(edge.peer);
        if (reverse && reverse->peer == e && a && b) link(nexus,*a,*b,37);
    });
    const int oath = types.findType("oath_view");
    if (oath >= 0) world.eachExistingConst<systems::OathState>([&](Entity e, const auto& state) {
        const auto* p = position(e);
        if (!p) return;
        for (size_t i=0;i<state.count;++i)
            if (state.active[i].id == rules_detail::projectOath) marker(oath,*p,116,0.28f,0.42f);
    });
    // Indicate multiple known topics without projecting their values or the case file.
    const int testimony = types.findType("interview_view");
    if (testimony >= 0) world.eachExistingConst<rules_actions::InterviewSlot>([&](Entity e, const auto&) {
        const auto* p = position(e);
        const auto* person = world.tryGetConst<society::Person>(e);
        if (p && person && std::popcount(person->knowledge)>1) marker(testimony,*p,93,0.61f,0.07f);
    });
    const int glyph = types.findType("glyph_view");
    if (glyph >= 0) world.eachExistingConst<systems::GlyphBook>([&](Entity e, const auto& book) {
        const auto* p = position(e);
        if (!p || book.player != viewer) return;
        const auto words = projectGlyphWords(book.revision);
        if (book.entries[0].possible==words.meanings[0] && book.entries[1].possible==words.meanings[1])
            marker(glyph,*p,104,0.69f,0.07f);
    });
    const int north=types.findType("north_view"), south=types.findType("south_view");
    if (north>=0 || south>=0) world.eachExistingConst<MagnetGrip>([&](Entity e, const auto& grip) {
        const auto* p = position(e);
        const auto* magnet = world.tryGetConst<polaris::Magnet>(e);
        if (!p || !magnet || magnet->pole==polaris::Pole::Passive) return;
        const int pole = magnet->pole==polaris::Pole::North ? north : south;
        marker(pole,*p,5,1.36f,0.07f);
        if (grip.player != viewer) return;
        if (const auto* target=position(grip.target)) {
            marker(pole,*target,14,1.08f,0.08f);
            link(types.findType("pull_view"),*p,*target,24);
        }
    });
    const int sound=types.findType("resonance_view");
    if (sound>=0) world.eachExistingConst<ResonanceDrive>([&](Entity e, const auto& drive) {
        const auto* p = position(e);
        if (!p || drive.level<=Real{}) return;
        marker(sound,*p,11,1.5f+float(drive.level.toDouble()),0.08f);
    });
    const int pin=types.findType("umbra_view");
    if (pin>=0) world.eachExistingConst<ShadowHold>([&](Entity e, const auto& hold) {
        if (hold.player!=viewer || !position(e)) return;
        if (const auto* p=position(hold.target)) marker(pin,*p,7,1.52f,0.17f);
    });
}
} // namespace aiverse::lib::mechanics::authoring
