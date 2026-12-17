// Geometry of the overlay shapes (world pass) and the screen pass (ImGui draw list).
#include "GameOverlays.h"
#include "GameView.h"
#include "../../game/GameCore.h"
#include "GameOverlayShaders.h"
#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <memory>
#include <cstdint>
#include <utility>

namespace aiverse::game {

using namespace render;

namespace {
constexpr float kPi = 3.14159265358979f;   // same constant as Renderer3D::circleXZ (built-in rings match it exactly)
float3 toF(const Vec3& v) { return {float(v.x.toDouble()), float(v.y.toDouble()), float(v.z.toDouble())}; }
uint32_t scaleAlpha(uint32_t c, float k) {
    const float a = float(c >> 24) * std::clamp(k, 0.0f, 1.0f);
    return (c & 0x00ffffffu) | (uint32_t(a + 0.5f) << 24);
}
GameCore* moduleOf(Simulation* sim) { return sim ? sim->module().getIf<GameCore>() : nullptr; }
ImU32 imCol(float4 c) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, c.w)); }
} // namespace

class GameOverlays::PreparedFrame final {
    friend class GameOverlays;
    GameOverlays* owner=nullptr;
    gfx::BufferHandle previousBuffer;
    size_t previousCapacity=0;
    std::function<void()> restore;
    bool committed=false;
public:
    ~PreparedFrame() noexcept {
        if(committed || !owner)return;
        // Only private handles: no renderer submission may have occurred yet.
        if(owner->vb_!=previousBuffer && owner->vb_.valid()) {
            try {owner->dev_->destroyBuffer(owner->vb_);}catch(...) {}
        }
        owner->vb_=previousBuffer;owner->vbBytes_=previousCapacity;
        restore();owner->preparingFrame_=false;
    }
};
std::shared_ptr<GameOverlays::PreparedFrame> GameOverlays::beginFramePreparation() {
    if(preparingFrame_)throw std::logic_error("nested overlay frame preparation");
    auto frame=std::make_shared<PreparedFrame>();
    frame->restore=[this,
        state=state_,
        quality=quality_,
        scene=scene_,
        grid=grid_,
        vision=vision_,
        view=view_,
        r=r_,
        time=time_,
        lastPreview=lastPreview_,
        zoom=zoom_,
        lift=lift_,
        camTarget=camTarget_,
        camRight=camRight_,
        camUp=camUp_,
        selected=selected_,
        hovered=hovered_,
        bases=bases_,
        lastTick=lastTick_,
        popups=popups_,
        carry=carry_,
        insts=insts_,
        pathPts=pathPts_,
        tmpPts=tmpPts_,
        text=text_,
        canvasWarned=canvasWarned_,
        marks=marks_,
        buckets=buckets_,
        upload=upload_]() mutable noexcept {
        using std::swap;
        swap(state_,state);
        swap(quality_,quality);
        swap(scene_,scene);
        swap(grid_,grid);
        swap(vision_,vision);
        swap(view_,view);
        swap(r_,r);
        swap(time_,time);
        swap(lastPreview_,lastPreview);
        swap(zoom_,zoom);
        swap(lift_,lift);
        swap(camTarget_,camTarget);
        swap(camRight_,camRight);
        swap(camUp_,camUp);
        swap(selected_,selected);
        swap(hovered_,hovered);
        swap(bases_,bases);
        swap(lastTick_,lastTick);
        swap(popups_,popups);
        swap(carry_,carry);
        swap(insts_,insts);
        swap(pathPts_,pathPts);
        swap(tmpPts_,tmpPts);
        swap(text_,text);
        swap(canvasWarned_,canvasWarned);
        swap(marks_,marks);
        swap(buckets_,buckets);
        swap(upload_,upload);
    };
    frame->owner=this;frame->previousBuffer=vb_;frame->previousCapacity=vbBytes_;
    preparingFrame_=true;frameReplacedBuffer_=false;
    return frame;
}
void GameOverlays::commitFramePreparation(const std::shared_ptr<PreparedFrame>& frame) noexcept {
    if(!frame || frame->owner!=this || frame->committed)return;
    if(vb_!=frame->previousBuffer)
        retiredBuffers_.retireBuffer(*dev_,frame->previousBuffer);
    frame->committed=true;preparingFrame_=false;
}

float GameOverlays::radiusFor(const OverlayDef& d, const Inst& in) const {
    const UnitType* t = in.type < rules_->types.size() ? &rules_->types[in.type] : nullptr;
    Entity e = in.obj >= 0 && scene_ ? scene_->objects[size_t(in.obj)].entity : kNullEntity;
    GameCore* m = moduleOf(ctx_.sim);
    const bool live = m && e.valid() && ctx_.sim->world().has<Unit>(e) && ctx_.sim->world().has<Owner>(e);
    float r = d.radius;
    if (t) switch (d.radiusFrom) {
    case OvRadius::Fixed: break;
    case OvRadius::Range: case OvRadius::MinRange:
        if (size_t(d.index) < t->weapons.size()) {
            const WeaponDef& wd = t->weapons[size_t(d.index)];
            r = float((d.radiusFrom == OvRadius::Range ? wd.range : wd.minRange).toDouble()) + float(t->radius.toDouble());
            if (live && d.radiusFrom == OvRadius::Range) r += float(m->stat(*ctx_.sim, e, Stat::Range).toDouble());
        } else r = 0;
        break;
    case OvRadius::Sight: r = live ? float(m->stat(*ctx_.sim, e, Stat::Sight).toDouble()) : float(t->sight.toDouble()); break;
    case OvRadius::Aura: {
        r = 0;
        if (d.index > 0 && size_t(d.index) < t->abilities.size()) r = float(t->abilities[size_t(d.index)].auraRadius.toDouble());
        else for (auto& ab : t->abilities) if (ab.aura) { r = float(ab.auraRadius.toDouble()); break; }
        break;
    }
    case OvRadius::BuildRadius: r = float(rules_->buildRadius) + float(t->radius.toDouble()); break;
    case OvRadius::Selection:
        r = view_ ? view_->selectionRadius(in.type) : t->structure ? std::max(t->footprintW, t->footprintH) * 0.62f : float(t->radius.toDouble()) + 0.15f;
        break;
    case OvRadius::Capture: r = float(t->captureRadius.toDouble()); break;
    case OvRadius::Claim: r = float(t->claimRadius.toDouble()); break;
    case OvRadius::Footprint: r = std::max(t->footprintW, t->footprintH) * 0.5f; break;
    case OvRadius::Ability: r = size_t(d.index) < t->abilities.size() ? float(t->abilities[size_t(d.index)].range.toDouble()) : 0; break;
    case OvRadius::Leash: r = float(t->leash.toDouble()); break;
    }
    else if (d.radiusFrom == OvRadius::BuildRadius) r = float(rules_->buildRadius);
    else if (d.radiusFrom != OvRadius::Fixed) r = 0;
    r = r * d.radiusScale + d.radiusAdd;
    if (in.popup >= 0) r += d.event.grow * in.age;
    return r;
}

// GPU part of init (GameView calls it): textures of icons, the batch shader and pipelines.
void GameOverlays::initGpu(gfx::Device& dev) {
    if(dev_ && dev_!=&dev)
        throw std::logic_error("GameOverlays GPU init: device owner mismatch");

    // New resources are private until every pipeline, fallback texture and
    // requested icon is staged. The previous GPU state remains untouched on
    // any allocation error or refused idle barrier.
    render::TextureCache stagedTextures;
    stagedTextures.init(dev);
    std::vector<render::TextureRef> stagedImages(set_.defs.size());
    std::vector<std::string> stagedWarnings=set_.warnings;
    gfx::ShaderHandle stagedShader{};
    gfx::PipelineHandle stagedPipes[4]{};
    gfx::TextureHandle stagedWhite{};
    try {
        gfx::ShaderDesc sd;
        sd.glslVertex=shaders::kOverlayVS;
        sd.glslFragment=shaders::kOverlayFS;
        sd.msl=shaders::kOverlayMSL;
        sd.textureSlots=1; sd.uniformSlots=1; sd.label="overlays";
        stagedShader=dev.createShader(sd);
        if(!stagedShader.valid())
            throw std::runtime_error("GameOverlays GPU init: shader creation failed");
        for(int p=0;p<4;++p) {
            gfx::PipelineDesc pd;
            pd.shader=stagedShader;
            pd.attrs[0]={0,gfx::VertexFormat::Float3,0};
            pd.attrs[1]={1,gfx::VertexFormat::Float2,12};
            pd.attrs[2]={2,gfx::VertexFormat::UByte4N,20};
            pd.attrCount=3; pd.stride=sizeof(BatchVertex);
            pd.indexType=gfx::IndexType::None;
            pd.cull=gfx::CullMode::None;
            pd.blend=(p&1)?gfx::BlendMode::Additive:gfx::BlendMode::Alpha;
            pd.depthTest=!(p&2);
            pd.depthWrite=false;
            pd.label="overlays";
            stagedPipes[p]=dev.createPipeline(pd);
            if(!stagedPipes[p].valid())
                throw std::runtime_error("GameOverlays GPU init: pipeline creation failed");
        }
        const uint32_t whitePixel=0xffffffffu;
        gfx::TextureDesc td;
        td.width=1; td.height=1; td.data=&whitePixel; td.label="overlays white";
        stagedWhite=dev.createTexture(td);
        if(!stagedWhite.valid())
            throw std::runtime_error("GameOverlays GPU init: white texture creation failed");
        for(size_t i=0;i<set_.defs.size();++i) {
            if(set_.defs[i].image.empty())continue;
            stagedImages[i]=stagedTextures.resolve(set_.defs[i].image,false,base_);
            if(!stagedImages[i].valid())
                stagedWarnings.push_back("overlay '"+set_.defs[i].id+"': "+
                    set_.defs[i].image+": "+stagedTextures.lastError());
        }
        // Includes old dynamic VB and icon textures. Never retire GPU-visible
        // state without a completion proof from its owning device.
        if(dev_ && !dev.waitForResourceIdle())
            throw std::runtime_error("GameOverlays GPU init: idle barrier failed");
    } catch(...) {
        // None of the staged handles has been submitted for drawing.
        stagedTextures.shutdown();
        if(stagedWhite.valid())dev.destroyTexture(stagedWhite);
        for(auto p:stagedPipes)if(p.valid())dev.destroyPipeline(p);
        if(stagedShader.valid())dev.destroyShader(stagedShader);
        throw;
    }

    const auto oldShader=shader_;
    const auto oldWhite=white_;
    const auto oldVb=vb_;
    gfx::PipelineHandle oldPipes[4]{};
    for(int p=0;p<4;++p) {
        oldPipes[p]=pipes_[p];
        pipes_[p]=stagedPipes[p];
    }
    shader_=stagedShader;
    white_=stagedWhite;
    vb_={}; vbBytes_=0;
    // TextureCache map nodes own AtlasSprite pointers referred to by
    // TextureRef. Swapping both owners preserves those heap allocations.
    textures_.swap(stagedTextures);
    images_.swap(stagedImages);
    set_.warnings.swap(stagedWarnings);
    buckets_.clear();
    upload_.clear();
    dev_=&dev;

    // Previous resources may be destroyed only after the confirmed idle
    // barrier above; the newly published owner remains valid.
    if(oldVb.valid())dev.destroyBuffer(oldVb);
    for(auto p:oldPipes)if(p.valid())dev.destroyPipeline(p);
    if(oldShader.valid())dev.destroyShader(oldShader);
    if(oldWhite.valid())dev.destroyTexture(oldWhite);
    stagedTextures.shutdown();
}

bool GameOverlays::shutdownAfterGpuIdle(gfx::Device& dev) {
    if(!dev_)return true;
    if(dev_!=&dev)
        throw std::logic_error("GameOverlays GPU shutdown: device owner mismatch");
    if(!dev.waitForResourceIdle())return false;
    shutdown(dev);
    return true;
}

void GameOverlays::shutdown(gfx::Device& dev) {
    if(dev_ && dev_!=&dev)
        throw std::logic_error("GameOverlays GPU shutdown: device owner mismatch");
    // Retired dynamic buffers may still be in use by an earlier frame.
    // A failed barrier must preserve live GPU ownership for retry.
    if(dev_ && !retiredBuffers_.completeForShutdown(dev))
        throw std::runtime_error("GameOverlays shutdown: GPU retirement idle failed");
    for(auto& p:pipes_)if(p.valid()) {dev.destroyPipeline(p);p={};}
    if(shader_.valid())dev.destroyShader(shader_);
    if(vb_.valid())dev.destroyBuffer(vb_);
    if(white_.valid())dev.destroyTexture(white_);
    shader_={}; vb_={}; white_={}; vbBytes_=0;
    textures_.shutdown();
    images_.clear();
    buckets_.clear();
    upload_.clear();
    popups_.clear();
    dev_=nullptr;
}

size_t GameOverlays::cellCap(const OverlayDef& d) const {
    if (d.builtin) return SIZE_MAX;
    return quality_ == OverlayQuality::Low ? 600 : quality_ == OverlayQuality::Medium ? 3000 : 12000;
}

float GameOverlays::groundY(const OverlayDef& d, float x, float z, float anchorGround) const {
    switch (d.style.ground) {
    case OvGround::Follow: return (view_ && grid_ ? view_->heightAt(*grid_, x, z) : 0.0f) + lift_;
    case OvGround::Flat: return anchorGround + lift_;
    case OvGround::Zero: return lift_;
    }
    return lift_;
}

void GameOverlays::appendPlan(PlanPrimitive primitive) {
    if (plan_->size() >= 65536) throw std::runtime_error("Overlay plan is too dense; select fewer overlays");
    plan_->push_back(primitive);
}

template<class Visit> void GameOverlays::visitScreen(const GameScene& s, Visit&& visit) {
    // entity elements object by object (bars of one object stay together, like they always did)
    if (!screenEntityDefs_.empty())
        for (size_t i = 0; i < s.objects.size(); ++i) {
            const SceneObject& o = s.objects[i];
            if (!o.visible || o.isProjectile || o.type >= rules_->types.size()) continue;
            for (uint16_t di : screenEntityDefs_) {
                const OverlayDef& d = set_.defs[di];
                if (!d.enabled) continue;
                const bool pv = previewed(d);
                if (d.anchor == OvAnchor::Selected && !o.selected && !(pv && selected_.empty())) continue;
                if (d.anchor == OvAnchor::Hovered && int(i) != hovered_) continue;
                if (!matches(d.anchorFilter, o) || (!pv && !test(d.when, &o))) continue;
                Inst in;
                in.pos = o.pos; in.obj = int(i); in.type = o.type; in.owner = o.owner;
                visit(d, di, in);
            }
        }
    for (uint16_t di : screenOtherDefs_) {
        const OverlayDef& d = set_.defs[di];
        if (!d.enabled || !gather(d, di, true)) continue;
        for (const Inst& in : insts_) visit(d, di, in);
    }
}

std::vector<GameOverlays::PlanPrimitive> GameOverlays::groundPlan(const GameScene& scene, const MapGrid& grid, double time, Json* screen) {
    if (dev_ || plan_) throw std::logic_error("Overlay plan requires a private CPU preview");
    std::vector<PlanPrimitive> primitives;
    plan_ = &primitives;
    struct Reset {
        std::vector<PlanPrimitive>*& target;
        ~Reset() { target = nullptr; }
    } reset{plan_};
    camTarget_ = ctx_.hasCursor ? ctx_.cursor : float3{grid.w * 0.5f, 0, grid.h * 0.5f};
    // A still frame shows a fully entered condition, including overlays with a fade-in.
    double fade = 0;
    for (const auto& def : set_.defs) fade = std::max(fade, double(def.style.fadeIn));
    if (fade > 0) {
        prepare(scene, time - fade, nullptr, grid, float(std::max(grid.w, grid.h)));
        for (size_t index = 0; index < set_.defs.size(); ++index)
            if (set_.defs[index].enabled) gather(set_.defs[index], index, set_.defs[index].style.space == OvSpace::Screen);
    }
    prepare(scene, time, nullptr, grid, float(std::max(grid.w, grid.h)));
    // The north-up plan looks down the Y axis; billboards face its viewer.
    camRight_ = {1, 0, 0};
    camUp_ = {0, 0, -1};
    if (screen) *screen = Json::array();
    marks_.clear();
    for (uint16_t index : worldDefs_) {
        const auto& def = set_.defs[index];
        if (!def.enabled || !gather(def, index, false)) continue;
        for (const auto& instance : insts_) emit(def, index, instance, screen);
    }
    if (screen) {
        visitScreen(scene, [&](const OverlayDef& def, size_t index, const Inst& in) {
            Json item = Json::object();
            const bool hud = def.anchor == OvAnchor::Screen;
            drawScreenInst(def, index, in, 0, 0, nullptr, &item);
            if (!item.has("shape")) return;
            if (screen->size() >= 65536) throw std::runtime_error("Screen overlay plan is too dense");
            item.set("hud", Json::fromBool(hud));
            item.set("x", Json::number(double(hud ? in.sx : in.pos.x)));
            item.set("z", Json::number(double(hud ? in.sy : in.pos.z)));
            screen->push(std::move(item));
        });
    }
    return primitives;
}

void GameOverlays::tri(const OverlayDef& d, float3 a, float3 b, float3 c, uint32_t col, gfx::TextureHandle tex, const float* uv) {
    if ((col >> 24) == 0) return;
    if (plan_) { appendPlan({a, b, c, col, true}); return; }
    const bool batch = d.style.onTop || d.style.additive || tex.valid();
    if (!batch) { if (r_) r_->triangle(a, b, c, col); return; }
    if (!dev_) return;
    Bucket& bk = bucket(tex, uint8_t((d.style.additive ? 1 : 0) | (d.style.onTop ? 2 : 0)));
    static const float kNoUv[6] = {0, 0, 0, 0, 0, 0};
    const float* t = uv ? uv : kNoUv;
    bk.verts.push_back({a, t[0], t[1], col});
    bk.verts.push_back({b, t[2], t[3], col});
    bk.verts.push_back({c, t[4], t[5], col});
}

void GameOverlays::seg(const OverlayDef& d, float3 a, float3 b, uint32_t col) {
    if ((col >> 24) == 0) return;
    const bool batch = d.style.onTop || d.style.additive;
    float w = d.style.thickness;
    if (w <= 0) {
        if (plan_) { appendPlan({a, b, {}, col, false}); return; }
        if (!batch) { if (r_) r_->line(a, b, col); return; }
        w = 0.035f;   // hairline in the batch: a thin ribbon
    }
    float3 n;
    if (d.style.space == OvSpace::Billboard) n = normalize(cross(b - a, cross(camRight_, camUp_)));
    else {
        float dx = b.x - a.x, dz = b.z - a.z, l = std::sqrt(dx * dx + dz * dz);
        if (l < 1e-5f) return;
        n = {-dz / l, 0, dx / l};
    }
    n = n * (w * 0.5f);
    tri(d, a - n, a + n, b + n, col);
    tri(d, a - n, b + n, b - n, col);
}

// Points in world x/z (y given unless `ground`: then y = groundY); dashes and terrain-following
// subdivision applied along the way.
void GameOverlays::polyline(const OverlayDef& d, const float3* pts, size_t n, bool closed, uint32_t col, float ag, bool ground) {
    if (n < 2) return;
    const OvStyle& s = d.style;
    const bool dashed = s.dashOn > 0 && s.dashOff > 0;
    const float period = s.dashOn + s.dashOff;
    const bool follow = ground && s.ground == OvGround::Follow;
    float dist = dashed ? -std::fmod(float(time_) * s.scroll, period) : 0;
    if (dist < 0) dist += period;
    auto at = [&](float3 p) { return ground ? float3{p.x, groundY(d, p.x, p.z, ag), p.z} : p; };
    auto emitPiece = [&](float3 p0, float3 p1) { seg(d, at(p0), at(p1), col); };
    const size_t segs = closed ? n : n - 1;
    for (size_t k = 0; k < segs; ++k) {
        const float3 a = pts[k], b = pts[(k + 1) % n];
        const float len = ground ? std::sqrt((b.x - a.x) * (b.x - a.x) + (b.z - a.z) * (b.z - a.z)) : length(b - a);
        if (len < 1e-6f) continue;
        const int steps = follow ? std::clamp(int(std::ceil(len / 0.5f)), 1, 256) : 1;
        for (int st = 0; st < steps; ++st) {
            const float t0 = float(st) / float(steps), t1 = float(st + 1) / float(steps);
            const float3 p0 = lerp(a, b, t0), p1 = lerp(a, b, t1);
            const float l = len * (t1 - t0);
            if (!dashed) { emitPiece(p0, p1); continue; }
            float done = 0;
            while (done < l) {
                const float ph = std::fmod(dist + done, period);
                const float runLeft = ph < s.dashOn ? s.dashOn - ph : period - ph;
                const float take = std::min(runLeft, l - done);
                if (ph < s.dashOn) emitPiece(lerp(p0, p1, done / l), lerp(p0, p1, (done + take) / l));
                done += std::max(take, 1e-4f);
            }
            dist += l;
        }
    }
}

void GameOverlays::ring(const OverlayDef& d, const Inst& in, float radius, uint32_t col, uint32_t fill) {
    if (radius <= 0) return;
    int seg = d.style.segments;
    if (!d.builtin && quality_ == OverlayQuality::Low) seg = std::max(12, seg / 2);
    const float rot = float(time_) * d.style.rotate;
    const float ag = view_ && grid_ ? view_->heightAt(*grid_, in.pos.x, in.pos.z) : 0.0f;
    const bool bill = d.style.space == OvSpace::Billboard;
    tmpPts_.clear();
    const float3 c = bill ? float3{in.pos.x, ag + lift_, in.pos.z} : in.pos;
    for (int i = 0; i <= seg; ++i) {
        const float a = 2 * kPi * i / seg + rot;
        if (bill) tmpPts_.push_back(c + camRight_ * (std::cos(a) * radius) + camUp_ * (std::sin(a) * radius));
        else tmpPts_.push_back({c.x + std::cos(a) * radius, 0, c.z + std::sin(a) * radius});
    }
    if (fill && (fill >> 24)) {
        const int bands = bill || d.style.ground != OvGround::Follow ? 1 : std::clamp(int(std::ceil(radius / 1.5f)), 1, 8);
        auto P = [&](int i, float k) {
            const float3 p = tmpPts_[size_t(i)];
            if (bill) return c + (p - c) * k;
            float3 q{c.x + (p.x - c.x) * k, 0, c.z + (p.z - c.z) * k};
            q.y = groundY(d, q.x, q.z, ag);
            return q;
        };
        for (int b = 0; b < bands; ++b) {
            const float k0 = float(b) / float(bands), k1 = float(b + 1) / float(bands);
            for (int i = 0; i < seg; ++i) {
                if (b == 0) tri(d, P(i, 0), P(i, k1), P(i + 1, k1), fill);
                else { tri(d, P(i, k0), P(i, k1), P(i + 1, k1), fill); tri(d, P(i, k0), P(i + 1, k1), P(i + 1, k0), fill); }
            }
        }
    }
    if (col >> 24) polyline(d, tmpPts_.data(), tmpPts_.size(), false, col, ag, !bill);
}

void GameOverlays::rectShape(const OverlayDef& d, const Inst& in, float x0, float z0, float x1, float z1, uint32_t col, uint32_t fill) {
    const float ag = view_ && grid_ ? view_->heightAt(*grid_, in.pos.x, in.pos.z) : 0.0f;
    if (d.style.space == OvSpace::Billboard) {
        const float3 c{in.pos.x, ag + lift_, in.pos.z};
        const float hw = (x1 - x0) * 0.5f, hh = (z1 - z0) * 0.5f;
        const float3 p[4] = {c - camRight_ * hw - camUp_ * hh, c + camRight_ * hw - camUp_ * hh, c + camRight_ * hw + camUp_ * hh, c - camRight_ * hw + camUp_ * hh};
        if (fill >> 24) { tri(d, p[0], p[1], p[2], fill); tri(d, p[0], p[2], p[3], fill); }
        if (col >> 24) polyline(d, p, 4, true, col, ag, false);
        return;
    }
    if (fill >> 24) {
        if (d.style.ground != OvGround::Follow) {   // one quad (the placement footprint has always been drawn this way)
            const float y = groundY(d, x0, z0, ag);
            tri(d, {x0, y, z0}, {x0, y, z1}, {x1, y, z1}, fill);
            tri(d, {x0, y, z0}, {x1, y, z1}, {x1, y, z0}, fill);
        } else {
            const int nx = std::clamp(int(std::ceil(x1 - x0)), 1, 64), nz = std::clamp(int(std::ceil(z1 - z0)), 1, 64);
            for (int j = 0; j < nz; ++j)
                for (int i = 0; i < nx; ++i) {
                    const float ax = x0 + (x1 - x0) * i / nx, bx = x0 + (x1 - x0) * (i + 1) / nx;
                    const float az = z0 + (z1 - z0) * j / nz, bz = z0 + (z1 - z0) * (j + 1) / nz;
                    const float3 A{ax, groundY(d, ax, az, ag), az}, B{ax, groundY(d, ax, bz, ag), bz}, C{bx, groundY(d, bx, bz, ag), bz}, D{bx, groundY(d, bx, az, ag), az};
                    tri(d, A, B, C, fill); tri(d, A, C, D, fill);
                }
        }
    }
    if (col >> 24) {
        const float3 p[4] = {{x0, 0, z0}, {x1, 0, z0}, {x1, 0, z1}, {x0, 0, z1}};
        polyline(d, p, 4, true, col, ag, true);
    }
}

void GameOverlays::grid(const OverlayDef& d, const Inst& in) {
    if (!grid_) return;
    const MapGrid& g = *grid_;
    const float R = std::max(0.0f, radiusFor(d, in));
    int fw = 1, fh = 1;
    if (in.type < rules_->types.size() && rules_->types[in.type].structure) {
        fw = std::max(1, rules_->types[in.type].footprintW); fh = std::max(1, rules_->types[in.type].footprintH);
    }
    const int m = int(std::round(d.margin));
    fw += 2 * m; fh += 2 * m;
    const int fx0 = int(std::floor(in.pos.x - fw * 0.5f + 0.01f)), fz0 = int(std::floor(in.pos.z - fh * 0.5f + 0.01f));
    const int ri = int(std::ceil(R));
    const float ag = view_ ? view_->heightAt(g, in.pos.x, in.pos.z) : 0.0f;
    auto distTo = [&](int x, int y) {
        const float cx = x + 0.5f, cz = y + 0.5f;
        const float dx = std::max(0.0f, std::max(fx0 - cx, cx - float(fx0 + fw))), dz = std::max(0.0f, std::max(fz0 - cz, cz - float(fz0 + fh)));
        return d.square ? std::max(dx, dz) : std::sqrt(dx * dx + dz * dz);
    };
    auto included = [&](int x, int y) {
        if (x < fx0 - ri || y < fz0 - ri || x >= fx0 + fw + ri || y >= fz0 + fh + ri || !g.inside(x, y)) return false;
        return distTo(x, y) <= R + (d.square ? 0.0f : 0.5f) - 1e-4f || (x >= fx0 && x < fx0 + fw && y >= fz0 && y < fz0 + fh);
    };
    const OvStyle& s = d.style;
    const float baseA = animAlpha(d, in);
    const uint32_t lineCol = s.hasLine ? rgbaf({s.lineColor.x, s.lineColor.y, s.lineColor.z, s.lineColor.w * baseA}) : 0;
    const size_t cap = cellCap(d);
    size_t count = 0;
    const float inset = 0.04f;
    for (int y = fz0 - ri; y < fz0 + fh + ri; ++y)
        for (int x = fx0 - ri; x < fx0 + fw + ri; ++x) {
            if (!included(x, y)) continue;
            if (++count > cap) return;
            const bool inFoot = x >= fx0 && x < fx0 + fw && y >= fz0 && y < fz0 + fh;
            float k = 1;
            if (!(inFoot && d.highlightFootprint && in.type != kNoType)) {
                k = in.type != kNoType ? s.outerAlpha : 1.0f;
                if (s.falloff && R > 0 && !d.square) { const float t = distTo(x, y) / (R + 1); k *= std::max(0.0f, 1 - t * t); }
            }
            const int p = d.pred == OvPred::None ? -1 : d.pred == OvPred::Ok ? (in.ok ? 1 : 0) : (cellTest(d.pred, x, y) ? 1 : 0);
            if (s.fill) {
                float4 c = colorFor(d, in, p);
                const bool has = p < 0 || (s.hasColor & (1u << (p ? kColTrue : kColFalse))) || (p == 1 && !(s.hasColor & 3));
                if (has && c.w > 0) {
                    c.w *= k;
                    const uint32_t col = rgbaf(c);
                    const float ax = x + inset, bx = x + 1 - inset, az = y + inset, bz = y + 1 - inset;
                    const float3 A{ax, groundY(d, ax, az, ag), az}, B{ax, groundY(d, ax, bz, ag), bz}, C{bx, groundY(d, bx, bz, ag), bz}, D{bx, groundY(d, bx, az, ag), az};
                    tri(d, A, B, C, col); tri(d, A, C, D, col);
                }
            }
            if (lineCol >> 24) {
                const uint32_t lc = scaleAlpha(lineCol, k);
                const float3 e[4] = {{float(x), 0, float(y)}, {x + 1.0f, 0, float(y)}, {x + 1.0f, 0, y + 1.0f}, {float(x), 0, y + 1.0f}};
                polyline(d, e, 2, false, lc, ag, true);                                    // top
                const float3 l[2] = {e[3], e[0]};
                polyline(d, l, 2, false, lc, ag, true);                                    // left
                if (!included(x + 1, y)) polyline(d, e + 1, 2, false, lc, ag, true);       // right
                if (!included(x, y + 1)) polyline(d, e + 2, 2, false, lc, ag, true);       // bottom
            }
        }
}

void GameOverlays::cells(const OverlayDef& d, const Inst& in) {
    if (!grid_) return;
    const MapGrid& g = *grid_;
    float R = radiusFor(d, in);
    if (R <= 1) R = 24;
    const int cx = int(std::floor(in.pos.x)), cz = int(std::floor(in.pos.z)), ri = int(std::ceil(R));
    const int x0 = std::max(0, cx - ri), x1 = std::min(g.w - 1, cx + ri), y0 = std::max(0, cz - ri), y1 = std::min(g.h - 1, cz + ri);
    const OvStyle& s = d.style;
    const float ag = view_ ? view_->heightAt(g, in.pos.x, in.pos.z) : 0.0f;
    const size_t cap = cellCap(d);
    size_t count = 0;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const float dx = x + 0.5f - in.pos.x, dz = y + 0.5f - in.pos.z, dd = std::sqrt(dx * dx + dz * dz);
            if (dd > R) continue;
            const float k = s.falloff ? std::max(0.0f, 1 - (dd / R) * (dd / R)) : 1.0f;
            const bool p = cellTest(d.pred, x, y);
            if (d.pred == OvPred::TerritoryEdge) {
                if (!p) continue;
                const uint8_t own = g.territory[size_t(g.index(x, y))];
                Inst ci = in;
                ci.owner = own;
                const uint32_t col = scaleAlpha(rgbaf(colorFor(d, ci, -1)), k);
                const int nb[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
                const float3 corner[4] = {{float(x), 0, float(y)}, {x + 1.0f, 0, float(y)}, {x + 1.0f, 0, y + 1.0f}, {float(x), 0, y + 1.0f}};
                for (int e = 0; e < 4; ++e) {
                    const int nx = x + nb[e][0], ny = y + nb[e][1];
                    if (g.inside(nx, ny) && g.territory[size_t(g.index(nx, ny))] == own) continue;
                    if (++count > cap) return;
                    // inset the edge into the owner's cell so two owners' borders sit side by side
                    float3 a = corner[e], b = corner[(e + 1) % 4];
                    const float in2 = std::max(0.02f, s.thickness * 0.5f);
                    a.x -= nb[e][0] * in2; b.x -= nb[e][0] * in2; a.z -= nb[e][1] * in2; b.z -= nb[e][1] * in2;
                    const float3 pts[2] = {a, b};
                    polyline(d, pts, 2, false, col, ag, true);
                }
                continue;
            }
            const int pr = p ? 1 : 0;
            if (!p && !(s.hasColor & (1u << kColFalse))) continue;
            if (++count > cap) return;
            Inst ci = in;
            if (s.playerColor && g.territory.size() > size_t(g.index(x, y))) ci.owner = g.territory[size_t(g.index(x, y))];
            const uint32_t col = scaleAlpha(rgbaf(colorFor(d, ci, pr)), k);
            const float3 A{float(x), groundY(d, float(x), float(y), ag), float(y)}, B{float(x), groundY(d, float(x), y + 1.0f, ag), y + 1.0f};
            const float3 C{x + 1.0f, groundY(d, x + 1.0f, y + 1.0f, ag), y + 1.0f}, D{x + 1.0f, groundY(d, x + 1.0f, float(y), ag), float(y)};
            if (s.fill) { tri(d, A, B, C, col); tri(d, A, C, D, col); }
            if (s.outline) { const float3 q[4] = {A, D, C, B}; polyline(d, q, 4, true, col, ag, true); }
        }
}

void GameOverlays::icon(const OverlayDef& d, size_t di, const Inst& in, float size, uint32_t col) {
    if (di >= images_.size() || !images_[di].valid()) return;
    const TextureRef& t = images_[di];
    const float ag = view_ && grid_ ? view_->heightAt(*grid_, in.pos.x, in.pos.z) : 0.0f;
    const float h = size * 0.5f, rot = float(time_) * d.style.rotate;
    float3 ax, ay, c;
    if (d.style.space == OvSpace::Billboard) { c = {in.pos.x, ag + lift_, in.pos.z}; ax = camRight_ * h; ay = camUp_ * h; }
    else {
        c = in.pos;
        ax = {std::cos(rot) * h, 0, std::sin(rot) * h};
        ay = {-std::sin(rot) * h, 0, std::cos(rot) * h};
    }
    const int n = d.style.space == OvSpace::Billboard || d.style.ground != OvGround::Follow ? 1 : std::clamp(int(std::ceil(size / 1.5f)), 1, 4);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            auto P = [&](int a, int b) {
                const float u = float(a) / n * 2 - 1, v = float(b) / n * 2 - 1;
                float3 p = c + ax * u + ay * v;
                if (d.style.space != OvSpace::Billboard) p.y = groundY(d, p.x, p.z, ag);
                return p;
            };
            // image top row at -v (billboards: screen up)
            auto U = [&](int a) { return t.u(float(a) / n); };
            auto V = [&](int b) { return d.style.space == OvSpace::Billboard ? t.v(1 - float(b) / n) : t.v(float(b) / n); };
            const float uv0[6] = {U(i), V(j), U(i + 1), V(j), U(i + 1), V(j + 1)};
            const float uv1[6] = {U(i), V(j), U(i + 1), V(j + 1), U(i), V(j + 1)};
            tri(d, P(i, j), P(i + 1, j), P(i + 1, j + 1), col, t.tex, uv0);
            tri(d, P(i, j), P(i + 1, j + 1), P(i, j + 1), col, t.tex, uv1);
        }
}

void GameOverlays::arrowHead(const OverlayDef& d, float3 a, float3 b, uint32_t col, float ag) {
    float dx = b.x - a.x, dz = b.z - a.z, l = std::sqrt(dx * dx + dz * dz);
    if (l < 1e-4f) return;
    dx /= l; dz /= l;
    const float hl = std::min(d.head, l), hw = hl * 0.55f;
    const float3 tip{b.x, 0, b.z}, base{b.x - dx * hl, 0, b.z - dz * hl};
    float3 L{base.x - dz * hw, 0, base.z + dx * hw}, R{base.x + dz * hw, 0, base.z - dx * hw};
    auto at = [&](float3 p) { p.y = groundY(d, p.x, p.z, ag); return p; };
    if (d.style.thickness > 0) tri(d, at(tip), at(L), at(R), col);
    else { seg(d, at(tip), at(L), col); seg(d, at(tip), at(R), col); }
}

bool GameOverlays::resolveTo(const OverlayDef& d, const Inst& in, float3& out) const {
    const SceneObject* o = in.obj >= 0 && scene_ ? &scene_->objects[size_t(in.obj)] : nullptr;
    World* w = ctx_.sim ? &ctx_.sim->world() : nullptr;
    switch (d.to) {
    case OvTo::None: return false;
    case OvTo::Target: if (o && o->hasTarget) { out = o->target; return true; } return false;
    case OvTo::Cursor: if (ctx_.hasCursor) { out = ctx_.cursor; return true; } return false;
    case OvTo::Point: out = {d.toPoint[0], 0, d.toPoint[1]}; return true;
    case OvTo::Rally:
        if (w && o && o->entity.valid())
            if (auto* pr = w->tryGet<Production>(o->entity); pr && pr->hasRally) { out = toF(pr->rally); return true; }
        return false;
    case OvTo::Order:
        if (w && o && o->entity.valid())
            if (auto* od = w->tryGet<Orders>(o->entity); od && !od->queue.empty()) {
                const Order& ord = od->queue.front();
                if (ord.target.valid()) if (auto* tt = w->tryGet<Transform>(ord.target)) { out = toF(tt->pos); return true; }
                out = toF(ord.point);
                return ord.point.x != Real{} || ord.point.z != Real{};
            }
        return false;
    }
    return false;
}

void GameOverlays::emit(const OverlayDef& d, size_t di, const Inst& in, Json* icons) {
    const OvStyle& s = d.style;
    lift_ = s.lift + (in.popup >= 0 ? d.event.rise * in.age : 0.0f);
    const int pred = d.pred == OvPred::None || d.shape == OvShape::Grid || d.shape == OvShape::Cells ? -1
                   : d.pred == OvPred::Ok ? (in.ok ? 1 : 0)
                   : (cellTest(d.pred, int(std::floor(in.pos.x)), int(std::floor(in.pos.z))) ? 1 : 0);
    const float4 c = colorFor(d, in, pred);
    const uint32_t col = rgbaf(c);
    const float aa = animAlpha(d, in);
    const uint32_t lineCol = s.hasLine ? rgbaf({s.lineColor.x, s.lineColor.y, s.lineColor.z, s.lineColor.w * aa}) : col;
    const uint32_t fillCol = s.hasFill ? rgbaf({s.fillColor.x, s.fillColor.y, s.fillColor.z, s.fillColor.w * aa})
                           : s.outline && d.shape != OvShape::Circle ? scaleAlpha(col, 0.3f) : col;
    if (s.space == OvSpace::Minimap) {
        float r = d.shape == OvShape::Rect ? std::max(d.size[0], d.size[1]) * 0.5f : radiusFor(d, in);
        marks_.push_back({in.pos.x, in.pos.z, r, col, d.shape == OvShape::Ring});
        return;
    }
    const float ag = view_ && grid_ ? view_->heightAt(*grid_, in.pos.x, in.pos.z) : 0.0f;
    switch (d.shape) {
    case OvShape::Ring: ring(d, in, radiusFor(d, in), col, s.fill ? fillCol : 0); break;
    case OvShape::Circle: ring(d, in, radiusFor(d, in), s.outline ? lineCol : 0, s.fill ? fillCol : 0); break;
    case OvShape::Rect: {
        float x0, z0, x1, z1;
        if (d.anchor == OvAnchor::Area) { x0 = in.rect[0]; z0 = in.rect[1]; x1 = x0 + in.rect[2]; z1 = z0 + in.rect[3]; }
        else {
            const float g = in.popup >= 0 ? d.event.grow * in.age : 0.0f;
            x0 = in.pos.x - d.size[0] * 0.5f - g; x1 = in.pos.x + d.size[0] * 0.5f + g;
            z0 = in.pos.z - d.size[1] * 0.5f - g; z1 = in.pos.z + d.size[1] * 0.5f + g;
        }
        rectShape(d, in, x0, z0, x1, z1, s.outline ? (s.fill ? lineCol : col) : 0, s.fill ? fillCol : 0);
        break;
    }
    case OvShape::Footprint: {
        if (in.type >= rules_->types.size()) break;
        const UnitType& t = rules_->types[in.type];
        const float fw = float(std::max(1, t.footprintW)) + 2 * d.margin, fh = float(std::max(1, t.footprintH)) + 2 * d.margin;
        const float x0 = in.pos.x - fw * 0.5f, z0 = in.pos.z - fh * 0.5f;
        rectShape(d, in, x0, z0, x0 + fw, z0 + fh, s.outline ? (s.fill ? lineCol : col) : 0, s.fill ? fillCol : 0);
        break;
    }
    case OvShape::Grid: grid(d, in); break;
    case OvShape::Cells: cells(d, in); break;
    case OvShape::Line: case OvShape::Arrow: case OvShape::Path: {
        if (in.pathCount >= 2) {
            const float3* p = pathPts_.data() + in.pathBegin;
            polyline(d, p, in.pathCount, false, col, ag, true);
            if (d.shape == OvShape::Arrow) arrowHead(d, p[in.pathCount - 2], p[in.pathCount - 1], col, ag);
            break;
        }
        float3 to;
        if (!resolveTo(d, in, to)) break;
        const float3 p[2] = {in.pos, to};
        polyline(d, p, 2, false, col, ag, true);
        if (d.shape == OvShape::Arrow) arrowHead(d, p[0], p[1], col, ag);
        break;
    }
    case OvShape::Icon: {
        const float size = d.size[0] + (in.popup >= 0 ? d.event.grow * in.age : 0.0f);
        if (!icons) { icon(d, di, in, size, col); break; }
        if (icons->size() >= 65536) throw std::runtime_error("Overlay plan is too dense; select fewer overlays");
        Json item = Json::object();
        item.set("shape", Json::string("icon"));
        item.set("image", Json::string(d.image));
        item.set("color", Json::number(int64_t(col)));
        item.set("size", Json::number(double(size)));
        item.set("x", Json::number(double(in.pos.x)));
        item.set("z", Json::number(double(in.pos.z)));
        item.set("angle", Json::number(s.space == OvSpace::Billboard ? 0.0 : double(float(time_) * s.rotate)));
        item.set("additive", Json::fromBool(s.additive));
        item.set("before", Json::number(int64_t(plan_->size())));
        icons->push(std::move(item));
        break;
    }
    case OvShape::Text: case OvShape::Bar: break;   // screen pass
    }
}

// ------------------------------------------------------------------ world pass

void GameOverlays::drawWorld(Renderer3D& r, const GameScene& s, double time, const std::vector<uint8_t>* vision, const MapGrid& grid, const GameView& view) {
    if (!rules_) return;
    r_ = &r;
    view_ = &view;
    if (!qualityForced_)
        quality_ = r.materialQuality() == MaterialQuality::Low ? OverlayQuality::Low
                 : r.materialQuality() == MaterialQuality::Medium ? OverlayQuality::Medium : OverlayQuality::High;
    const Camera& cam = r.camera();
    camTarget_ = cam.target;
    const float cp = std::cos(cam.pitch), sp = std::sin(cam.pitch);
    const float3 fwd = normalize(float3{-std::sin(cam.yaw) * cp, -sp, -std::cos(cam.yaw) * cp});
    camRight_ = normalize(float3{std::cos(cam.yaw), 0, -std::sin(cam.yaw)});
    camUp_ = normalize(cross(camRight_, fwd));
    prepare(s, time, vision, grid, cam.distance);
    marks_.clear();
    for (auto& b : buckets_) b.verts.clear();
    for (uint16_t di : worldDefs_) {
        const OverlayDef& d = set_.defs[di];
        if (!d.enabled || !gather(d, di, false)) continue;
        for (const Inst& in : insts_) emit(d, di, in);
    }
    flush(r);
    r_ = nullptr;
}

GameOverlays::Bucket& GameOverlays::bucket(gfx::TextureHandle tex, uint8_t pipe) {
    if (!tex.valid()) tex = white_;
    for (auto& b : buckets_) if (b.tex == tex && b.pipe == pipe) return b;
    buckets_.push_back({tex, pipe, {}});
    return buckets_.back();
}

void GameOverlays::flush(Renderer3D& r) {
    if (!dev_ || !shader_.valid()) return;
    size_t total = 0;
    for (auto& b : buckets_) total += b.verts.size();
    if (!total) return;
    upload_.clear();
    for (auto& b : buckets_) upload_.insert(upload_.end(), b.verts.begin(), b.verts.end());
    const size_t bytes = upload_.size() * sizeof(BatchVertex);
    if (preparingFrame_ || !vb_.valid() || bytes > vbBytes_) {
        if(preparingFrame_ && frameReplacedBuffer_)
            throw std::logic_error("overlay frame prepared more than once");
        if(bytes>SIZE_MAX/2)
            throw std::overflow_error("GameOverlays: vertex upload size overflow");
        const size_t capacity=std::max<size_t>(bytes*2,64*1024);
        gfx::BufferDesc bd;
        bd.type=gfx::BufferType::Vertex;
        bd.usage=gfx::Usage::Dynamic;
        bd.snapshotUpdates=true;
        bd.size=capacity;
        bd.label="overlays";
        const auto replacement=dev_->createBuffer(bd);
        if(!replacement.valid())
            throw std::runtime_error("GameOverlays: vertex buffer allocation failed");
        // Safe inside a frame: ownership is deferred to a frame-boundary GPU
        // token rather than destroying memory referenced by prior cameras.
        if(!preparingFrame_)retiredBuffers_.retireBuffer(*dev_,vb_);
        vb_=replacement;
        if(preparingFrame_)frameReplacedBuffer_=true;
        vbBytes_=capacity;
    }
    // Capture each submitted camera's data and RHI handles. A queued
    // drawCustom callback must NOT read this->upload_, buckets_, vb_ or
    // pipelines_: another camera can overwrite them before it executes.
    struct Command {
        gfx::PipelineHandle pipe;
        gfx::TextureHandle texture;
        uint32_t first=0,count=0;
    };
    std::vector<Command> commands;
    commands.reserve(buckets_.size());
    uint32_t first=0;
    for(const auto& b:buckets_) {
        if(b.verts.size()>UINT32_MAX-first)
            throw std::overflow_error("GameOverlays: draw vertex index overflow");
        const uint32_t count=uint32_t(b.verts.size());
        if(count && pipes_[b.pipe].valid())
            commands.push_back({pipes_[b.pipe],b.tex,first,count});
        first+=count;
    }
    const auto snapshot=std::make_shared<const std::vector<BatchVertex>>(upload_);
    const mat4 vp=r.viewProj();
    const gfx::BufferHandle buffer=vb_;
    const bool prepared=preparingFrame_;
    if(prepared)dev_->updateBuffer(buffer,snapshot->data(),bytes);
    r.queueSunVsmGameplayOverlay([snapshot,commands=std::move(commands),vp,buffer,bytes,prepared](gfx::Device& dev) {
        if(!prepared)dev.updateBuffer(buffer,snapshot->data(),bytes);
        for(const auto& cmd:commands) {
            dev.setPipeline(cmd.pipe);
            dev.setUniforms(0,vp.m,sizeof vp.m);
            dev.setVertexBuffer(buffer);
            dev.setTexture(0,cmd.texture);
            dev.draw(cmd.count,cmd.first);
        }
    });
}

// ------------------------------------------------------------------ screen pass

void GameOverlays::drawScreen(const Camera& cam, const GameScene& s, float w, float h, float ox, float oy, void* drawList, const GameView& view) {
    if (!rules_ || !grid_) return;
    view_ = &view;
    if (scene_ != &s) prepare(s, time_, vision_, *grid_, cam.distance);
    zoom_ = cam.distance;
    ImDrawList* dl = drawList ? static_cast<ImDrawList*>(drawList) : ImGui::GetBackgroundDrawList();
    int cached = -1;
    float2 sp;
    bool visible = false;
    visitScreen(s, [&](const OverlayDef& d, size_t di, const Inst& in) {
        if (d.anchor == OvAnchor::Entities || d.anchor == OvAnchor::Hovered || d.anchor == OvAnchor::Selected) {
            if (cached != in.obj) {
                cached = in.obj;
                visible = view.overlayTop(cam, s.objects[size_t(cached)], size_t(cached), w, h, sp);
            }
            if (!visible) return;
        } else if (d.anchor == OvAnchor::Screen) {
            sp = {in.sx < 0 ? w + in.sx : in.sx, in.sy < 0 ? h + in.sy : in.sy};
        } else {
            const float rise = in.popup >= 0 ? d.event.rise * in.age : 0.0f;
            const float3 p{in.pos.x, view.heightAt(*grid_, in.pos.x, in.pos.z) + d.style.lift + rise, in.pos.z};
            if (!cam.worldToScreen(p, w, h, sp)) return;
        }
        drawScreenInst(d, di, in, sp.x + ox, sp.y + oy, dl);
    });
}

void GameOverlays::drawScreenInst(const OverlayDef& d, size_t di, const Inst& in, float x, float y, void* dlp, Json* preview) {
    ImDrawList* dl = static_cast<ImDrawList*>(dlp);
    const OvStyle& s = d.style;
    x += s.offsetX; y += s.offsetY;
    const float4 c = colorFor(d, in, d.pred == OvPred::Ok ? (in.ok ? 1 : 0) : -1);
    const ImU32 col = imCol(c);
    auto bgColor = [&]() {
        float4 b = s.backgroundPlayer ? overlayPlayerColor(in.owner) : s.background;
        if (s.backgroundPlayer) b.w = 1;
        return imCol({b.x * s.backgroundShade, b.y * s.backgroundShade, b.z * s.backgroundShade, b.w * s.backgroundAlpha * in.alpha});
    };
    if (preview) {
        preview->set("dx", Json::number(double(s.offsetX)));
        preview->set("dy", Json::number(double(s.offsetY)));
        preview->set("rounding", Json::number(double(s.rounding)));
    }
    switch (d.shape) {
    case OvShape::Text: {
        const std::string& txt = format(d, in);
        if (txt.empty()) break;
        if (preview) {
            preview->set("shape", Json::string("text"));
            preview->set("text", Json::string(txt));
            preview->set("size", Json::number(double(d.size[0])));
            preview->set("color", Json::number(int64_t(col)));
            if (s.shadow) preview->set("shadow", Json::number(int64_t(imCol({0, 0, 0, c.w * 0.75f}))));
            if (s.hasBackground) preview->set("background", Json::number(int64_t(bgColor())));
            preview->set("padX", Json::number(double(s.padX)));
            preview->set("padY", Json::number(double(s.padY)));
            break;
        }
        ImFont* font = ImGui::GetFont();
        const float size = ImGui::GetFontSize() * d.size[0];
        const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, txt.c_str());
        // HUD anchors: the point is the box corner (negative coordinates: right / bottom edge); elsewhere centred
        ImVec2 at(x - ts.x * 0.5f, y - ts.y * 0.5f);
        if (d.anchor == OvAnchor::Screen) {
            at.x = d.point[0] < 0 ? x - ts.x - s.padX : x + s.padX;
            at.y = d.point[1] < 0 ? y - ts.y - s.padY : y + s.padY;
        }
        if (s.hasBackground)
            dl->AddRectFilled(ImVec2(at.x - s.padX, at.y - s.padY), ImVec2(at.x + ts.x + s.padX, at.y + ts.y + s.padY), bgColor(), s.rounding);
        if (s.shadow) dl->AddText(font, size, ImVec2(at.x + 1, at.y + 1), imCol({0, 0, 0, c.w * 0.75f}), txt.c_str());
        dl->AddText(font, size, at, col, txt.c_str());
        break;
    }
    case OvShape::Bar: {
        if (in.obj < 0 || !scene_) break;
        const SceneObject& o = scene_->objects[size_t(in.obj)];
        const float bw = rules_->types[o.type].structure ? d.barWStructure : d.barW, bh = d.barH;
        const ImVec2 a(x - bw * 0.5f, y), b(x + bw * 0.5f, y + bh);
        const float f = std::clamp(valueOf(d, o), 0.0f, 1.0f);
        float4 fc = c;
        if (!s.stops.empty()) {
            fc = s.stops.back().second;
            for (auto& [v, sc] : s.stops) if (f <= v) { fc = sc; break; }
            fc.w *= animAlpha(d, in);
        }
        if (preview) {
            preview->set("shape", Json::string("bar"));
            preview->set("w", Json::number(double(bw))); preview->set("h", Json::number(double(bh)));
            preview->set("fraction", Json::number(double(f))); preview->set("color", Json::number(int64_t(imCol(fc))));
            preview->set("border", Json::number(double(s.border)));
            if (s.hasBackground) preview->set("background", Json::number(int64_t(bgColor())));
            break;
        }
        if (s.hasBackground) dl->AddRectFilled(ImVec2(a.x - s.border, a.y - s.border), ImVec2(b.x + s.border, b.y + s.border), bgColor());
        dl->AddRectFilled(a, ImVec2(a.x + bw * f, b.y), imCol(fc));
        break;
    }
    case OvShape::Icon: {
        const float size = d.size[0] + (in.popup >= 0 ? d.event.grow * in.age : 0.0f);
        if (preview) {
            preview->set("shape", Json::string("icon"));
            preview->set("image", Json::string(d.image));
            preview->set("color", Json::number(int64_t(col)));
            preview->set("size", Json::number(double(size)));
            break;
        }
        if (di >= images_.size() || !images_[di].valid()) break;
        const TextureRef& t = images_[di];
        const float hs = size * 0.5f;
        dl->AddImage(ImTextureRef(ImTextureID(t.tex.id)), ImVec2(x - hs, y - hs), ImVec2(x + hs, y + hs), ImVec2(t.u0, t.v0), ImVec2(t.u1, t.v1), col);
        break;
    }
    case OvShape::Circle: case OvShape::Ring: {
        const float r = radiusFor(d, in);
        if (r <= 0) break;
        if (preview) {
            preview->set("shape", Json::string("circle")); preview->set("radius", Json::number(double(r)));
            preview->set("segments", Json::number(int64_t(s.segments)));
            if (d.shape == OvShape::Circle || s.fill) preview->set("fill", Json::number(int64_t(s.hasFill ? imCol(s.fillColor) : col)));
            if (d.shape == OvShape::Ring || s.outline) preview->set("line", Json::number(int64_t(s.hasLine ? imCol(s.lineColor) : col)));
            preview->set("thickness", Json::number(double(s.thickness > 0 ? s.thickness : 1.5f)));
            break;
        }
        if (d.shape == OvShape::Circle || s.fill) dl->AddCircleFilled(ImVec2(x, y), r, s.hasFill ? imCol(s.fillColor) : col, s.segments);
        if (d.shape == OvShape::Ring || s.outline) dl->AddCircle(ImVec2(x, y), r, s.hasLine ? imCol(s.lineColor) : col, s.segments, s.thickness > 0 ? s.thickness : 1.5f);
        break;
    }
    case OvShape::Rect: {
        const float g = in.popup >= 0 ? d.event.grow * in.age : 0.0f;
        const ImVec2 a(x - d.size[0] * 0.5f - g, y - d.size[1] * 0.5f - g), b(x + d.size[0] * 0.5f + g, y + d.size[1] * 0.5f + g);
        if (preview) {
            preview->set("shape", Json::string("rect"));
            preview->set("w", Json::number(double(b.x-a.x))); preview->set("h", Json::number(double(b.y-a.y)));
            if (s.fill) preview->set("fill", Json::number(int64_t(s.hasFill ? imCol(s.fillColor) : col)));
            if (s.outline) preview->set("line", Json::number(int64_t(s.hasLine ? imCol(s.lineColor) : col)));
            preview->set("thickness", Json::number(double(s.thickness > 0 ? s.thickness : 1.5f)));
            break;
        }
        if (s.fill) dl->AddRectFilled(a, b, s.hasFill ? imCol(s.fillColor) : col, s.rounding);
        if (s.outline) dl->AddRect(a, b, s.hasLine ? imCol(s.lineColor) : col, s.rounding, 0, s.thickness > 0 ? s.thickness : 1.5f);
        break;
    }
    default: break;
    }
}

} // namespace aiverse::game

namespace aiverse::game {
void GameOverlays::drawCanvas(const std::vector<ViewDrawBatch>& batches, float ox, float oy, void* drawList) {
    if (batches.empty() || !dev_) return;
    ImDrawList* dl = drawList ? static_cast<ImDrawList*>(drawList) : ImGui::GetBackgroundDrawList();
    std::vector<size_t> order(batches.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return batches[a].layer < batches[b].layer; });
    for (size_t bi : order) {
        const ViewDrawBatch& b = batches[bi];
        const size_t n = b.verts.size() / 3 * 3;
        if (n == 0) continue;
        TextureRef t;
        const bool textured = !b.image.empty();
        if (textured) {
            t = textures_.resolve(b.image, false, base_);
            if (!t.valid()) {
                if (std::find(canvasWarned_.begin(), canvasWarned_.end(), b.image) == canvasWarned_.end()) {
                    canvasWarned_.push_back(b.image);
                    std::fprintf(stderr, "view.draw: %s: %s\n", b.image.c_str(), textures_.lastError().c_str());
                }
                continue;
            }
            dl->PushTexture(ImTextureRef(ImTextureID(t.tex.id)));
        }
        const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
        const size_t chunk = 3 * 8000;   // 16-bit indices: the backend renders with vertex offsets per command
        for (size_t s = 0; s < n; s += chunk) {
            const size_t c = std::min(chunk, n - s);
            dl->PrimReserve(int(c), int(c));
            for (size_t k = 0; k < c; ++k) {
                const ViewDrawVertex& v = b.verts[s + k];
                const uint32_t rgba = v.rgba;
                const ImU32 col = IM_COL32((rgba >> 24) & 255, (rgba >> 16) & 255, (rgba >> 8) & 255, rgba & 255);
                dl->PrimWriteIdx(ImDrawIdx(dl->_VtxCurrentIdx));
                dl->PrimWriteVtx(ImVec2(v.x + ox, v.y + oy), textured ? ImVec2(t.u(v.u), t.v(v.v)) : white, col);
            }
        }
        if (textured) dl->PopTexture();
    }
}
} // namespace aiverse::game
