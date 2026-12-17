#include "GameLights.h"
#include "GameView.h"
#include "../../game/GameCore.h"

#include <algorithm>
#include <cmath>

namespace aiverse::game {

using namespace render;

namespace {
float3 toF(const Vec3& v) { return {float(v.x.toDouble()), float(v.y.toDouble()), float(v.z.toDouble())}; }
float3 mix3(float3 a, float3 b, float t) { return a + (b - a) * t; }
} // namespace

void GameLights::consumeEvents(const GameScene& s, double time, const std::vector<uint8_t>* vision, const MapGrid& grid, const GameView& view) {
    if (s.tick == lastTick_) return; // the scene is rebuilt every frame, events change once per tick
    lastTick_ = s.tick;
    if (s.events.empty() || !combatFlashes_) return;   // particle effects with "light" modules light combat instead
    const EventObjects objects(s.objects, EventObjects::Duplicate::Last);
    auto type = [&](Entity e) -> int {
        const auto* object = objects.find(e.packed());
        return object ? int(object->type) : -1;
    };
    auto seen = [&](float3 p) {
        if (!vision || vision->empty()) return true;
        int x = int(std::floor(p.x)), y = int(std::floor(p.z));
        return grid.inside(x, y) && (*vision)[size_t(grid.index(x, y))] == 2;
    };
    auto spawn = [&](const Flash& f, float3 p, float height) {
        if (!f.on || f.radius <= 0 || !seen(p)) return;
        p.y = view.heightAt(grid, p.x, p.z) + height;
        active_.spawn({p, f.color, f.radius, f.intensity, float(time), std::max(f.time, 0.03f), std::max(f.halo, 0.0f)});
    };
    for (const SimEvent& e : s.events) {
        const float3 p = toF(e.pos);
        switch (weaponCueEventType(e.type, e.flags)) {
        case kEvAttack: if (int t = type(e.a); t >= 0) {
            const auto& weapons=rules_->types[size_t(t)].weapons;
            const bool muzzleFx=std::any_of(weapons.begin(),weapons.end(),[](const auto& w){return !w.attackLight;});
            if(muzzleFx)break;
            float3 at, dir;
            if (view.muzzleOf(e.a, at, dir)) {   // the model's muzzle: the flash lights the gun, not the body
                const Flash& f = types_[size_t(t)].attack;
                if (f.on && f.radius > 0 && seen(at)) active_.spawn({at, f.color, f.radius, f.intensity, float(time), std::max(f.time, 0.03f), std::max(f.halo, 0.0f)});
            } else spawn(types_[size_t(t)].attack,p,0.8f);
        } break;
        case kEvHit:    if (int t = type(e.b); t >= 0) spawn(types_[size_t(t)].hit, p, 0.5f); break;
        case kEvDied:
            if (e.value >= 0 && size_t(e.value) < types_.size()) spawn(types_[size_t(e.value)].death, p, 0.9f);
            break;
        case kEvAbility: {
            const int t = type(e.a);
            const auto* list = t >= 0 ? &types_[size_t(t)].abilities : nullptr;
            if (list && e.value >= 0 && size_t(e.value) < list->size()) spawn((*list)[size_t(e.value)], p, 1.0f);
            else spawn({true, {0.55f, 0.75f, 1.0f}, 3.0f, 2.2f, 0.4f, 0.8f}, p, 1.0f);
            break;
        }
        default: break;
        }
    }
}

void GameLights::addContactShadows(Renderer3D& r, const GameScene& s, const MapGrid& grid, const GameView& view) {
    LightSystem& ls = r.lights;
    if (!ls.contactShadows()) return;
    // Real sun shadows already ground the units on Medium/High; without them (Off/Low) a soft blob
    // does that job. Buildings always get an AO skirt: shadow maps don't give ambient occlusion.
    const ShadowQuality sq = r.shadowQuality();
    const float unitK = sq == ShadowQuality::Off ? 0.5f : sq == ShadowQuality::Low ? 0.38f : 0.2f;
    const float buildK = sq == ShadowQuality::Off ? 0.45f : 0.3f;
    for (const SceneObject& o : s.objects) {
        if (!o.visible || o.isProjectile || o.type >= types_.size()) continue;
        const UnitType& t = rules_->types[o.type];
        if (t.layer & kLayerAir) continue; // flyers have their own height blob
        if (view.isSprite(o.type)) continue; // sprites: projected blobs / cast shadows (Rts2DView); a flat decal would z-fight on slopes
        const float c = types_[o.type].contact;
        if (c == 0) continue;
        const float scale = float(t.view.getFx("scale", Real::fromInt(1)).toDouble());
        const float3 g{o.pos.x, view.heightAt(grid, o.pos.x, o.pos.z), o.pos.z};
        if (t.structure) {
            const float k = (c < 0 ? buildK : c) * std::clamp(o.build, 0.3f, 1.0f);
            const bool box = types_[o.type].contactBox;
            const float pad = box ? 0.35f : 0.55f;   // an ellipse needs more room to cover the corners
            ls.addContactShadow(g, float(t.footprintW) * 0.5f * scale + pad, float(t.footprintH) * 0.5f * scale + pad, k, box, 0.45f);
        } else {
            const float rad = std::max(float(t.radius.toDouble()) * 1.3f, 0.22f) * scale;
            ls.addContactShadow(g, rad, rad, c < 0 ? unitK : c);
        }
    }
}

void GameLights::draw(Renderer3D& r, const GameScene& s, double time, const std::vector<uint8_t>* vision, const MapGrid& grid, const GameView& view) {
    if (types_.empty()) return;
    updateSky(r.lighting, s.seconds, s.cycle);
    LightSystem& ls = r.lights;
    addContactShadows(r, s, grid, view);
    ls.setNightGlow(night_ * 1.5f + dusk_ * 0.4f);
    ls.setWaterReflections(waterRefl_);
    {   // 2D sprites: warm at dusk, dark blue at night (the lit 3D scene gets this from the sun / sky)
        const float3 duskTint{1.0f, 0.84f, 0.7f}, nightTint{0.3f, 0.34f, 0.52f};
        const float3 t = mix3(mix3({1, 1, 1}, duskTint, dusk_), nightTint, night_ * 0.9f);
        ls.setUnlitTint(lightning_ > 0 ? mix3(t, {1, 1, 1.05f}, lightning_) : t);
    }
    {   // clouds drift with the wind in game time; a storm covers the sky
        const float clouds = preview_ ? previewClouds_ : clouds_, storm = preview_ ? previewStorm_ : storm_;
        const float cover = (cycle_ || preview_) ? std::max(clouds, storm * 0.85f) : 0.0f;
        const float t = float(preview_ && s.seconds == 0 ? time : s.seconds);   // editor preview drifts in real time
        ls.setClouds(cover, std::min(cloudStrength_ + storm * 0.3f, 0.9f), cloudScale_, -windX_ * t, -windZ_ * t);
    }
    if (ls.quality() == LightQuality::Off) { active_.clear(); lastTick_ = s.tick; return; }
    consumeEvents(s, time, vision, grid, view);
    const float tt = float(time);
    // Constant lights matter at night; by day they only warm their surroundings a little.
    const bool cycle = cycle_ || preview_ || s.cycle >= 0;
    const float glowK = cycle ? 0.55f + 0.45f * std::max(night_, dusk_) : 1.0f;
    const float haloK = cycle ? 0.15f + 0.85f * std::max(night_, dusk_ * 0.7f) : 0.35f;
    for (size_t oi = 0; oi < s.objects.size(); ++oi) {
        const SceneObject& o = s.objects[oi];
        if (!o.visible) continue;
        if (o.isProjectile) {
            if (o.firerType >= types_.size()) continue;
            const Flash& f = types_[o.firerType].projectile;
            if (!f.on) continue;
            float3 point = o.pos;
            view.projectileDrawPoint(o.entity, point);
            PointLight l{point, f.radius, f.color, f.intensity, 0.5f};
            l.halo = std::max(f.halo, 0.0f);
            l.haloAlpha = 0.8f;
            ls.add(l);
            continue;
        }
        if (o.type >= types_.size()) continue;
        const TypeLights& L = types_[o.type];
        if (L.glows.empty()) continue;
        const UnitType& t = rules_->types[o.type];
        const float scale = float(t.view.getFx("scale", Real::fromInt(1)).toDouble());
        const float3 ground{o.pos.x, view.heightAt(grid, o.pos.x, o.pos.z) + ((t.layer & kLayerAir) ? 2.4f : 0.0f), o.pos.z};
        const float yaw = std::atan2(o.facing.z, o.facing.x), ph = o.pos.x * 1.7f + o.pos.z * 2.3f;
        const uint32_t base = (o.entity.valid() ? o.entity.index : uint32_t(oi)) * 8u + 1u;   // stable per object
        for (size_t gi = 0; gi < L.glows.size(); ++gi) {
            const Glow& g = L.glows[gi];
            if (o.build < 1.0f && !g.whileBuilding) continue;
            PointLight l = glowLight(g, ground, yaw, scale, tt, ph);
            const float lvl = glowLevel(g, tt, ph + float(gi), o.hp, !o.unpowered, std::max(night_, dusk_));
            if (lvl <= 0.01f) continue;
            l.intensity *= lvl; l.halo *= std::sqrt(lvl);
            l.key = base + uint32_t(gi);
            l.haloAlpha = haloK * std::min(l.intensity / std::max(g.intensity, 0.01f), 1.3f);
            l.beam = g.spot ? g.beam * haloK * lvl : 0.0f;   // shafts show at dusk and night
            l.intensity *= glowK;
            ls.add(l);
        }
    }
    for (size_t mi = 0; mi < mapLights_.size(); ++mi) { // decorative lights: once the cell has been explored
        const MapLight& m = mapLights_[mi];
        if (vision && !vision->empty()) {
            int x = int(std::floor(m.x)), y = int(std::floor(m.z));
            if (!grid.inside(x, y) || (*vision)[size_t(grid.index(x, y))] == 0) continue;
        }
        const float mph = m.x * 1.7f + m.z * 2.3f;
        const float lvl = glowLevel(m, tt, mph, 1.0f, true, std::max(night_, dusk_));
        if (lvl <= 0.01f) continue;
        PointLight l = glowLight(m, {m.x, view.heightAt(grid, m.x, m.z), m.z}, 0.0f, 1.0f, tt, mph);
        l.intensity *= lvl; l.halo *= std::sqrt(lvl);
        l.intensity *= glowK;
        if (m.bake == 2 && r.bakedActive()) l.intensity = 0;   // in the lightmap already (agent-lightbake)
        l.priority = 0.3f;
        l.key = 0x40000000u + uint32_t(mi);
        l.haloAlpha = haloK;
        l.beam = m.spot ? m.beam * haloK * lvl : 0.0f;
        ls.add(l);
    }
    active_.emit(float(time), [&](const PointLight& light) { ls.add(light); });
}

} // namespace aiverse::game
