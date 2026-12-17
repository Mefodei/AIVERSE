#include "Animation.h"
#include "SunShadowBakedSource.h"

#include <algorithm>
#include <cmath>

namespace aiverse::render {

namespace {
constexpr float kPi = 3.14159265358979f;

float3 lerp3(float3 a, float3 b, float t) { return a + (b - a) * t; }

constexpr int kMaxComps = kMaxMorphTargets; // no silent clip-channel truncation
int channelComps(const AnimChannel& c) {
    return c.path == AnimChannel::Rotation ? 4 : c.path == AnimChannel::Weights ? std::min<int>(c.comps, kMaxComps) : 3;
}

// Value of channel c at time t (channelComps(c) floats into out).
void sampleChannel(const AnimChannel& c, float t, float* out) {
    const int comps = channelComps(c);
    const int stored = c.path == AnimChannel::Weights ? c.comps : comps;
    const bool cubic = c.interp == AnimChannel::CubicSpline;
    const size_t stride = size_t(stored) * (cubic ? 3 : 1);
    const size_t valOff = cubic ? size_t(stored) : 0; // cubic keys: in-tangent, value, out-tangent
    const size_t n = c.times.size();
    auto val = [&](size_t k, int i) { return c.values[k * stride + valOff + size_t(i)]; };
    if (t <= c.times[0] || n == 1) { for (int i = 0; i < comps; ++i) out[i] = val(0, i); return; }
    if (t >= c.times[n - 1]) { for (int i = 0; i < comps; ++i) out[i] = val(n - 1, i); return; }
    size_t k = size_t(std::upper_bound(c.times.begin(), c.times.end(), t) - c.times.begin()) - 1;
    const float t0 = c.times[k], t1 = c.times[k + 1], dt = t1 - t0;
    const float u = dt > 0 ? (t - t0) / dt : 0;
    if (c.interp == AnimChannel::Step) { for (int i = 0; i < comps; ++i) out[i] = val(k, i); return; }
    if (cubic) {
        const float u2 = u * u, u3 = u2 * u;
        const float h00 = 2 * u3 - 3 * u2 + 1, h10 = u3 - 2 * u2 + u, h01 = -2 * u3 + 3 * u2, h11 = u3 - u2;
        for (int i = 0; i < comps; ++i) {
            const float p0 = val(k, i), p1 = val(k + 1, i);
            const float m0 = c.values[k * stride + 2 * size_t(stored) + size_t(i)] * dt;   // out-tangent of k
            const float m1 = c.values[(k + 1) * stride + size_t(i)] * dt;                 // in-tangent of k+1
            out[i] = h00 * p0 + h10 * m0 + h01 * p1 + h11 * m1;
        }
        if (c.path == AnimChannel::Rotation) {
            quat q = qnormalize(quat{out[0], out[1], out[2], out[3]});
            out[0] = q.x; out[1] = q.y; out[2] = q.z; out[3] = q.w;
        }
        return;
    }
    if (c.path == AnimChannel::Rotation) {
        quat q = nlerp({val(k, 0), val(k, 1), val(k, 2), val(k, 3)}, {val(k + 1, 0), val(k + 1, 1), val(k + 1, 2), val(k + 1, 3)}, u);
        out[0] = q.x; out[1] = q.y; out[2] = q.z; out[3] = q.w;
        return;
    }
    for (int i = 0; i < comps; ++i) out[i] = val(k, i) + (val(k + 1, i) - val(k, i)) * u;
}

float wrapAngle(float a) {
    while (a > kPi) a -= 2 * kPi;
    while (a < -kPi) a += 2 * kPi;
    return a;
}
} // namespace

void bindPose(const Model& m, Pose& pose) {
    pose.resize(m.nodes.size());
    for (size_t i = 0; i < m.nodes.size(); ++i) {
        pose[i].t = m.nodes[i].t; pose[i].r = m.nodes[i].r; pose[i].s = m.nodes[i].s;
        for (int k = 0; k < kMaxMorphTargets; ++k) pose[i].w[k] = m.nodes[i].weights[k];
    }
}

void sampleClip(const AnimClip& clip, float t, Pose& pose, float w, const std::vector<uint8_t>* mask) {
    if (w <= 0) return;
    for (const auto& c : clip.channels) {
        if (c.node < 0 || c.node >= int(pose.size()) || c.times.empty()) continue;
        if (mask && (size_t(c.node) >= mask->size() || !(*mask)[size_t(c.node)])) continue;
        float v[kMaxComps];
        sampleChannel(c, t, v);
        NodePose& p = pose[size_t(c.node)];
        switch (c.path) {
            case AnimChannel::Translation: p.t = w >= 1 ? float3{v[0], v[1], v[2]} : lerp3(p.t, {v[0], v[1], v[2]}, w); break;
            case AnimChannel::Scale: p.s = w >= 1 ? float3{v[0], v[1], v[2]} : lerp3(p.s, {v[0], v[1], v[2]}, w); break;
            case AnimChannel::Rotation: p.r = w >= 1 ? quat{v[0], v[1], v[2], v[3]} : nlerp(p.r, {v[0], v[1], v[2], v[3]}, w); break;
            case AnimChannel::Weights:
                for (int k = 0; k < std::min<int>(channelComps(c), kMaxMorphTargets); ++k) p.w[k] += (v[k] - p.w[k]) * std::min(w, 1.0f);
                break;
        }
    }
}

void worldMatrices(const Model& m, const Pose& pose, std::vector<mat4>& world) {
    world.resize(m.nodes.size());
    for (int n : m.order) {
        const NodePose& p = pose[size_t(n)];
        mat4 l = mat4::trs(p.t, p.r, p.s);
        const int parent = m.nodes[size_t(n)].parent;
        world[size_t(n)] = parent >= 0 ? world[size_t(parent)] * l : l;
    }
}

void paletteMatrices(const Model& m, const Skin& skin, const Primitive& prim, const std::vector<mat4>& world, std::vector<mat4>& out) {
    out.resize(prim.jointPalette.size());
    for (size_t i = 0; i < prim.jointPalette.size(); ++i) {
        const size_t j = prim.jointPalette[i];
        out[i] = modelSkinJointMatrix(skin,j,world);
    }
    (void)m;
}

std::vector<uint8_t> subtreeMask(const Model& m, int root) {
    std::vector<uint8_t> mask(m.nodes.size(), 0);
    if (root < 0 || root >= int(m.nodes.size())) { std::fill(mask.begin(), mask.end(), 1); return mask; }
    std::vector<int> stack{root};
    while (!stack.empty()) {
        int n = stack.back(); stack.pop_back();
        if (mask[size_t(n)]) continue;
        mask[size_t(n)] = 1;
        for (int c : m.nodes[size_t(n)].children) stack.push_back(c);
    }
    return mask;
}

void sampleClipAdditive(const AnimClip& clip, float t, Pose& pose, float w) {
    if (w <= 0) return;
    for (const auto& c : clip.channels) {
        if (c.node < 0 || c.node >= int(pose.size()) || c.times.empty()) continue;
        float v[kMaxComps], r[kMaxComps];
        sampleChannel(c, t, v);
        sampleChannel(c, c.times[0], r);
        NodePose& p = pose[size_t(c.node)];
        switch (c.path) {
            case AnimChannel::Translation: p.t += float3{v[0] - r[0], v[1] - r[1], v[2] - r[2]} * w; break;
            case AnimChannel::Scale:
                p.s = mul(p.s, float3{1 + (v[0] / (r[0] != 0 ? r[0] : 1) - 1) * w, 1 + (v[1] / (r[1] != 0 ? r[1] : 1) - 1) * w, 1 + (v[2] / (r[2] != 0 ? r[2] : 1) - 1) * w});
                break;
            case AnimChannel::Rotation: { // delta = inverse(ref) * value, scaled by w
                quat ref{-r[0], -r[1], -r[2], r[3]}, val{v[0], v[1], v[2], v[3]};
                quat d = nlerp(quat{}, ref * val, w);
                p.r = qnormalize(p.r * d);
                break;
            }
            case AnimChannel::Weights:
                for (int k = 0; k < std::min<int>(channelComps(c), kMaxMorphTargets); ++k) p.w[k] += (v[k] - r[k]) * w;
                break;
        }
    }
}

quat rotationOf(const mat4& m) {
    float3 c0 = normalize(float3{m.at(0, 0), m.at(1, 0), m.at(2, 0)}), c1 = normalize(float3{m.at(0, 1), m.at(1, 1), m.at(2, 1)}),
           c2 = normalize(float3{m.at(0, 2), m.at(1, 2), m.at(2, 2)});
    const float tr = c0.x + c1.y + c2.z;
    quat r;
    if (tr > 0) { float k = std::sqrt(tr + 1) * 2; r = {(c1.z - c2.y) / k, (c2.x - c0.z) / k, (c0.y - c1.x) / k, k / 4}; }
    else if (c0.x > c1.y && c0.x > c2.z) { float k = std::sqrt(1 + c0.x - c1.y - c2.z) * 2; r = {k / 4, (c1.x + c0.y) / k, (c2.x + c0.z) / k, (c1.z - c2.y) / k}; }
    else if (c1.y > c2.z) { float k = std::sqrt(1 + c1.y - c0.x - c2.z) * 2; r = {(c1.x + c0.y) / k, k / 4, (c2.y + c1.z) / k, (c2.x - c0.z) / k}; }
    else { float k = std::sqrt(1 + c2.z - c0.x - c1.y) * 2; r = {(c2.x + c0.z) / k, (c2.y + c1.z) / k, k / 4, (c0.y - c1.x) / k}; }
    return qnormalize(r);
}

namespace {
float3 posOf(const mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }
quat inverse(const quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
// world matrices of a node and its subtree after its local pose changed
void refreshSubtree(const Model& m, const Pose& pose, std::vector<mat4>& world, int root) {
    std::vector<int> stack{root};
    while (!stack.empty()) {
        int n = stack.back(); stack.pop_back();
        const NodePose& p = pose[size_t(n)];
        const int parent = m.nodes[size_t(n)].parent;
        mat4 l = mat4::trs(p.t, p.r, p.s);
        world[size_t(n)] = parent >= 0 ? world[size_t(parent)] * l : l;
        for (int c : m.nodes[size_t(n)].children) stack.push_back(c);
    }
}
} // namespace

void solveTwoBoneIK(const Model& m, Pose& pose, std::vector<mat4>& world, int a, int b, int c, float3 target, float3 pole, float weight) {
    const int n = int(pose.size());
    auto finite = [](float3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
    if (a < 0 || b < 0 || c < 0 || a >= n || b >= n || c >= n || a == b || b == c || a == c ||
        m.nodes.size() != pose.size() || world.size() != pose.size() ||
        m.nodes[size_t(b)].parent != a || m.nodes[size_t(c)].parent != b ||
        !finite(target) || !finite(pole) || !std::isfinite(weight) || weight <= 0) return;
    const float3 pa = posOf(world[size_t(a)]), pb = posOf(world[size_t(b)]), pc = posOf(world[size_t(c)]);
    const float upper = length(pb-pa), lower = length(pc-pb);
    if (upper < 1e-5f || lower < 1e-5f) return;
    float3 direction = target-pa;
    if (length(direction) < 1e-6f) direction = pc-pa;
    if (length(direction) < 1e-6f) direction = pb-pa;
    direction = normalize(direction);
    const float distance = std::clamp(length(target-pa), std::abs(upper-lower)+1e-6f, upper+lower-1e-6f);
    float3 bend = pole-pa-direction*dot(pole-pa,direction);
    if (length(bend) < 1e-6f) bend = pb-pa-direction*dot(pb-pa,direction);
    if (length(bend) < 1e-6f) {
        const float3 axis = std::abs(direction.y) < .9f ? float3{0,1,0} : float3{1,0,0};
        bend = axis-direction*dot(axis,direction);
    }
    bend = normalize(bend);
    const float along = (upper*upper-lower*lower+distance*distance)/(2*distance);
    const float height = std::sqrt(std::max(0.f,upper*upper-along*along));
    const float3 knee = pa+direction*along+bend*height, end = pa+direction*distance;
    const quat oldA=pose[size_t(a)].r, oldB=pose[size_t(b)].r;
    auto between = [](float3 from, float3 to) {
        from=normalize(from); to=normalize(to);
        const float d=std::clamp(dot(from,to),-1.f,1.f);
        if(d < -.99999f) {
            const float3 axis=std::abs(from.y)<.9f?float3{0,1,0}:float3{1,0,0};
            return quat::axisAngle(normalize(cross(from,axis)),kPi);
        }
        const float3 axis=cross(from,to);
        return qnormalize(quat{axis.x,axis.y,axis.z,1+d});
    };
    auto rotate = [&](int node, quat delta) {
        const quat global=rotationOf(world[size_t(node)]);
        pose[size_t(node)].r=qnormalize(pose[size_t(node)].r*inverse(global)*delta*global);
        refreshSubtree(m,pose,world,node);
    };
    rotate(a,between(pb-pa,knee-pa));
    rotate(b,between(posOf(world[size_t(c)])-posOf(world[size_t(b)]),end-posOf(world[size_t(b)])));
    weight=std::clamp(weight,0.f,1.f);
    pose[size_t(a)].r=nlerp(oldA,pose[size_t(a)].r,weight);
    pose[size_t(b)].r=nlerp(oldB,pose[size_t(b)].r,weight);
    refreshSubtree(m,pose,world,a);
}

bool prepareAnimationBake(Model& m, float fps, int maxRows) {
    if (!m.baked.pending.empty()) return true;
    int skin = -1;
    for (const auto& nd : m.nodes) if (nd.skin >= 0 && nd.mesh >= 0) { skin = nd.skin; break; }
    if (skin < 0 || m.baked.tex.valid()) return m.baked.tex.valid();
    const Skin& sk = m.skins[size_t(skin)];
    const int joints = int(sk.joints.size()), width = joints * 3;
    if (joints == 0 || width > 2048) return false;
    float total = 0;
    for (const auto& c : m.clips) total += c.duration;
    const int fixedRows = 1 + 2 * int(m.clips.size());
    if (total > 0 && fixedRows + int(std::ceil(total * fps)) > maxRows) fps = std::max(4.0f, float(maxRows - fixedRows) / total);
    Model::Baked b;
    b.skin = skin; b.joints = joints; b.fps = fps;
    int rows = 1;
    for (const auto& c : m.clips) {
        Model::Baked::Clip bc;
        bc.firstRow = rows;
        bc.frames = std::max(1, int(std::ceil(c.duration * fps)) + 1);
        rows += bc.frames;
        b.clips.push_back(bc);
    }
    if (rows > maxRows) return false;
    b.rows = rows;
    std::vector<float> data(size_t(rows) * size_t(width) * 4, 0.0f);
    Pose pose;
    std::vector<mat4> world;
    auto writeRow = [&](int row) {
        for (int j = 0; j < joints; ++j) {
            const int node = sk.joints[size_t(j)];
            const mat4 jm = (node >= 0 && size_t(node) < world.size() ? world[size_t(node)] : mat4{}) * sk.inverseBind[size_t(j)];
            float* dst = &data[(size_t(row) * size_t(width) + size_t(j) * 3) * 4];
            for (int r = 0; r < 3; ++r)
                for (int col = 0; col < 4; ++col) dst[r * 4 + col] = jm.at(r, col);
        }
    };
    world = m.bindWorld;
    writeRow(0);
    for (size_t ci = 0; ci < m.clips.size(); ++ci) {
        const AnimClip& clip = m.clips[ci];
        for (int f = 0; f < b.clips[ci].frames; ++f) {
            bindPose(m, pose);
            sampleClip(clip, std::min(float(f) / fps, clip.duration), pose);
            worldMatrices(m, pose, world);
            writeRow(b.clips[ci].firstRow + f);
        }
    }
    b.pending = std::move(data);
    m.baked = std::move(b);
    return true;
}

bool bakeAnimations(gfx::Device& dev, Model& m, float fps, int maxRows) {
    if (m.baked.tex.valid()) return true;
    if (!prepareAnimationBake(m, fps, maxRows)) return false;
    gfx::TextureDesc td;
    td.width = m.baked.joints * 3; td.height = m.baked.rows;
    td.format = gfx::PixelFormat::RGBA32F;
    td.filter = gfx::Filter::Nearest;
    td.data = m.baked.pending.data();
    td.label = "baked animation";
    m.baked.tex = dev.createTexture(td);
    if (!m.baked.tex.valid()) return false;
    // Capture only the successfully uploaded exact atlas before CPU release.
    m.sunVsmBakedCatalog=captureSunVsmBakedCatalog(m);
    std::vector<float>().swap(m.baked.pending);
    return true;
}

int bakedRow(const Model& m, int clip, float time, bool loop) {
    if (clip < 0 || clip >= int(m.baked.clips.size())) return 0;
    const auto& c = m.baked.clips[size_t(clip)];
    int f = int(time * m.baked.fps + 0.5f);
    f = loop && c.frames > 1 ? f % (c.frames - 1) : std::min(f, c.frames - 1); // last frame == first frame for loops
    return c.firstRow + std::max(0, f);
}

// ---------------------------------------------------------------- Animator

void Animator::setModel(AnimatorPlayback& playback, const Model* m) {
    if (m == playback.model_) return;
    playback.model_ = m;
    for (auto& l : playback.layers_) l = Layer{};
}

void Animator::play(AnimatorPlayback& playback, int layer, int clip, const Play& p) {
    if (!valid(layer) || !playback.model_) return;
    if (clip >= int(playback.model_->clips.size())) clip = -1;
    Layer& L = playback.layers_[layer];
    L.target = 1;
    L.weightRate = p.fade > 0 ? 1.0f / p.fade : 1000.0f;
    if (layer == 0) L.weight = 1;
    if (clip == L.cur.clip && clip >= 0 && !p.restart) {
        L.cur.loop = p.loop; L.cur.speed = p.speed;
        return;
    }
    if (L.cur.clip >= 0 && L.weight > 0.01f) { L.prev = L.cur; L.fade = 0; L.fadeDur = p.fade; }
    else { L.prev = Track{}; L.fade = 1; }
    if (p.fade <= 0) L.fade = 1;
    L.cur = Track{clip, 0, p.speed, p.loop};
    if(clip>=0 && std::isfinite(p.startTime)) {
        const float duration=playback.model_->clips[size_t(clip)].duration;
        if(duration>0)L.cur.time=p.loop?std::fmod(std::max(0.f,p.startTime),duration):std::clamp(p.startTime,0.f,duration);
    }
}

void Animator::stop(AnimatorPlayback& playback, int layer, float fade) {
    if (!valid(layer)) return;
    Layer& L = playback.layers_[layer];
    if (layer == 0) { // base layer: fade back to the bind pose
        if (L.cur.clip >= 0) { L.prev = L.cur; L.fade = 0; L.fadeDur = fade; if (fade <= 0) L.fade = 1; }
        L.cur = Track{};
        return;
    }
    L.target = 0;
    L.weightRate = fade > 0 ? 1.0f / fade : 1000.0f;
}

void Animator::setMask(AnimatorPlayback& playback, int layer, int rootNode) {
    if (!valid(layer) || !playback.model_) return;
    playback.layers_[layer].mask = rootNode < 0 ? std::vector<uint8_t>{} : subtreeMask(*playback.model_, rootNode);
}

void Animator::advance(const AnimatorPlayback& playback, Track& t, float dt) {
    if (t.clip < 0) return;
    const float dur = playback.model_->clips[size_t(t.clip)].duration;
    float rate = 1;
    if (t.clip2 >= 0 && t.w2 > 0 && dur > 0) { // phase-synchronized blend: the mixed cycle length drives both
        const float d2 = playback.model_->clips[size_t(t.clip2)].duration;
        const float mixed = dur + (d2 - dur) * t.w2;
        if (mixed > 0) rate = dur / mixed;
    }
    t.time += dt * t.speed * rate;
    if (dur <= 0) { t.time = 0; return; }
    if (t.loop) { t.time = std::fmod(t.time, dur); if (t.time < 0) t.time += dur; }
    else t.time = std::clamp(t.time, 0.0f, dur);
}

bool Animator::seek(AnimatorPlayback& playback, int layer,float seconds) {
    if(!valid(layer) || !playback.model_ || !std::isfinite(seconds))return false;
    Layer& L=playback.layers_[layer];
    if(L.cur.clip<0 || L.cur.clip>=int(playback.model_->clips.size()))return false;
    const float duration=playback.model_->clips[size_t(L.cur.clip)].duration;
    if(duration<=0)return false;
    L.cur.time=L.cur.loop?
        std::fmod(std::max(seconds,0.f),duration):
        std::clamp(seconds,0.f,duration);
    L.prev=Track{};L.fade=1.f;
    return true;
}

void Animator::setBlend(AnimatorPlayback& playback, int layer, int clip2, float weight) {
    if (!valid(layer) || !playback.model_) return;
    Track& t = playback.layers_[layer].cur;
    t.clip2 = clip2 >= 0 && clip2 < int(playback.model_->clips.size()) ? clip2 : -1;
    t.w2 = std::clamp(weight, 0.0f, 1.0f);
}

void Animator::setAdditive(AnimatorPlayback& playback, int slot, int clip, float weight, float fade) {
    if (slot < 0 || !playback.model_) return;
    if (int(playback.additive_.size()) <= slot) playback.additive_.resize(size_t(slot) + 1);
    Additive& a = playback.additive_[size_t(slot)];
    if (a.clip != clip) { a.clip = clip >= 0 && clip < int(playback.model_->clips.size()) ? clip : -1; a.time = 0; }
    a.target = weight;
    a.rate = fade > 0 ? 1.0f / fade : 1000.0f;
}

Animator::BaseSample Animator::baseSample(const AnimatorPlayback& playback) {
    BaseSample s;
    const Layer& L = playback.layers_[0];
    auto t2 = [&](const Track& t) { // time in clip2 at the same phase
        const float d1 = playback.model_->clips[size_t(t.clip)].duration, d2 = playback.model_->clips[size_t(t.clip2)].duration;
        return d1 > 0 ? t.time / d1 * d2 : 0.0f;
    };
    if (L.prev.clip >= 0 && L.fade < 1) {
        s.clipA = L.prev.clip; s.timeA = L.prev.time; s.loopA = L.prev.loop;
        s.clipB = L.cur.clip; s.timeB = L.cur.time; s.loopB = L.cur.loop; s.w = L.fade;
    } else if (L.cur.clip >= 0 && L.cur.clip2 >= 0 && L.cur.w2 > 0) {
        s.clipA = L.cur.clip; s.timeA = L.cur.time; s.clipB = L.cur.clip2; s.timeB = t2(L.cur); s.w = L.cur.w2;
    } else {
        s.clipA = s.clipB = L.cur.clip; s.timeA = s.timeB = L.cur.time; s.loopA = s.loopB = L.cur.loop; s.w = 1;
    }
    return s;
}

void Animator::sampleTrack(const AnimatorPlayback& playback, const Track& t, Pose& pose, float w, const std::vector<uint8_t>* mask) {
    if (t.clip < 0) return;
    sampleClip(playback.model_->clips[size_t(t.clip)], t.time, pose, w, mask);
    if (t.clip2 >= 0 && t.w2 > 0) {
        const float d1 = playback.model_->clips[size_t(t.clip)].duration, d2 = playback.model_->clips[size_t(t.clip2)].duration;
        sampleClip(playback.model_->clips[size_t(t.clip2)], d1 > 0 ? t.time / d1 * d2 : 0.0f, pose, w * t.w2, mask);
    }
}

void Animator::update(AnimatorPlayback& playback, float dt) {
    if (!playback.model_) return;
    for (auto& a : playback.additive_) {
        if (a.clip >= 0) {
            const float dur = playback.model_->clips[size_t(a.clip)].duration;
            a.time = dur > 0 ? std::fmod(a.time + dt, dur) : 0;
        }
        const float d = a.target - a.weight, step = dt * a.rate;
        a.weight = std::fabs(d) <= step ? a.target : a.weight + (d > 0 ? step : -step);
    }
    for (int i = 0; i < kLayers; ++i) {
        Layer& L = playback.layers_[i];
        advance(playback, L.cur, dt);
        advance(playback, L.prev, dt);
        if (L.fade < 1) {
            L.fade = L.fadeDur > 0 ? std::min(1.0f, L.fade + dt / L.fadeDur) : 1.0f;
            if (L.fade >= 1) L.prev = Track{};
        }
        if (i > 0) {
            float d = L.target - L.weight, step = dt * L.weightRate;
            L.weight = std::fabs(d) <= step ? L.target : L.weight + (d > 0 ? step : -step);
            if (L.weight <= 0 && L.target <= 0) { L.cur = Track{}; L.prev = Track{}; }
        }
    }
}

void Animator::evaluate(const AnimatorPlayback& playback, Pose& pose) {
    if (!playback.model_) return;
    bindPose(*playback.model_, pose);
    for (int i = 0; i < kLayers; ++i) {
        const Layer& L = playback.layers_[i];
        const float w = i == 0 ? 1.0f : L.weight;
        if (w <= 0.001f) continue;
        const std::vector<uint8_t>* mask = L.mask.empty() ? nullptr : &L.mask;
        if (L.prev.clip >= 0 && L.fade < 1) {
            sampleTrack(playback, L.prev, pose, i == 0 ? 1.0f : w * (1 - L.fade), mask);
            sampleTrack(playback, L.cur, pose, w * L.fade, mask);
        } else {
            sampleTrack(playback, L.cur, pose, w, mask);
        }
        if (i == 0 && L.cur.clip < 0 && L.prev.clip >= 0 && L.fade < 1) {
            // fading out to bind: blend the bind values back in
            Pose bind;
            bindPose(*playback.model_, bind);
            for (size_t n = 0; n < pose.size(); ++n) {
                pose[n].t = lerp3(pose[n].t, bind[n].t, L.fade);
                pose[n].s = lerp3(pose[n].s, bind[n].s, L.fade);
                pose[n].r = nlerp(pose[n].r, bind[n].r, L.fade);
            }
        }
    }
    for (const auto& a : playback.additive_)
        if (a.clip >= 0 && a.weight > 0.001f) sampleClipAdditive(playback.model_->clips[size_t(a.clip)], a.time, pose, a.weight);
}

bool Animator::finished(const AnimatorPlayback& playback, int layer) {
    if (!valid(layer) || !playback.model_) return true;
    const Track& t = playback.layers_[layer].cur;
    if (t.clip < 0) return true;
    return !t.loop && t.time >= playback.model_->clips[size_t(t.clip)].duration - 1e-4f;
}

// ---------------------------------------------------------------- procedural

void applyProcedural(const std::vector<ProcAnim>& mods, const ProcInputs& in, std::vector<ProcRuntime>& rt, Pose& pose, mat4& objectXf) {
    rt.resize(mods.size());
    for (size_t i = 0; i < mods.size(); ++i) {
        const ProcAnim& a = mods[i];
        ProcRuntime& r = rt[i];
        const bool active = a.when == 0 || (in.state & a.when);
        {
            const float target = active ? 1.0f : 0.0f, step = a.fade > 0 ? in.dt / a.fade : 1.0f;
            r.weight = std::fabs(target - r.weight) <= step ? target : r.weight + (target > r.weight ? step : -step);
        }
        float env = 1;
        if (a.on >= 0 && a.on < kProcEvCount) {
            const float age = in.eventAge[a.on];
            if (age >= 1e8f) env = 0;
            else if (a.special == ProcAnim::Fall) env = std::clamp(age / std::max(a.decay, 0.01f), 0.0f, 1.0f);
            else env = age < a.attack ? age / std::max(a.attack, 1e-4f) : std::exp(-(age - a.attack) * a.decay);
        }
        const float x = a.by == ProcAnim::ByDistance ? in.distance : in.time;
        float v = 0, angle = 0;
        switch (a.special) {
            case ProcAnim::Aim:
            case ProcAnim::AimPitch: {
                const float want = a.special == ProcAnim::Aim ? in.aimYaw : in.aimPitch;
                const float target = in.hasTarget ? std::clamp(wrapAngle(want), -a.limit, a.limit) : 0.0f;
                const float d = wrapAngle(target - r.aim), step = a.turnSpeed * in.dt;
                r.aim = std::fabs(d) <= step ? target : r.aim + (d > 0 ? step : -step);
                angle = v = r.aim;
                break;
            }
            case ProcAnim::Lean:
                v = angle = std::clamp(in.turnRate * a.amp, -a.limit, a.limit) * r.weight;
                break;
            case ProcAnim::Steer:   // steered wheels: the host's steering angle (list it before the wheel's spin)
                v = angle = std::clamp(in.steer * a.amp, -a.limit, a.limit);
                break;
            case ProcAnim::Suspension:   // a wheel hub follows its spring (VehicleBodyPresentation.h): translate by the lift
                v = a.wheel >= 0 && a.wheel < int(in.wheelCount) && in.wheelLift ? in.wheelLift[a.wheel] * a.amp : 0.0f;
                angle = 0;
                break;
            case ProcAnim::Fall:
                v = angle = a.amp * env * env * r.weight;
                break;
            case ProcAnim::Align: { // tilt the object onto the terrain (vehicles, buildings on slopes)
                float3 n = normalize(in.groundNormal), up{0, 1, 0};
                float3 ax = cross(up, n);
                const float sn = length(ax);
                quat target = sn > 1e-5f ? quat::axisAngle(ax * (1 / sn), std::atan2(sn, dot(up, n)) * (a.amp > 0 ? a.amp : 1) * r.weight) : quat{};
                r.align = nlerp(r.align, target, std::min(1.0f, in.dt * (a.turnSpeed > 0 ? a.turnSpeed : 8)));
                if (a.node >= 0 && a.node < int(pose.size())) pose[size_t(a.node)].r = qnormalize(r.align * pose[size_t(a.node)].r);
                else if (a.node < 0) objectXf = objectXf * mat4::rotate(r.align);
                continue;
            }
            case ProcAnim::None: {
                if (r.weight <= 0 && a.spin == 0) continue;
                const float cyc = x * a.freq + a.phase + (a.randomPhase ? in.phase : 0.0f);
                const float f = cyc - std::floor(cyc);
                float w = 0;
                switch (a.wave) {
                    case ProcAnim::Sine: w = std::sin(2 * kPi * cyc); break;
                    case ProcAnim::Abs: w = std::fabs(std::sin(kPi * cyc)); break;
                    case ProcAnim::Saw: w = f * 2 - 1; break;
                    case ProcAnim::Triangle: w = 1 - 4 * std::fabs(f - 0.5f); break;
                    case ProcAnim::Square: w = f < 0.5f ? 1.0f : -1.0f; break;
                    case ProcAnim::Const: w = 1; break;
                }
                float amp = a.amp * env * r.weight;
                if (a.scaleBySpeed) amp *= std::min(in.speed / std::max(a.speedRef, 1e-3f), 2.0f);
                v = amp * w;
                angle = v + a.spin * x;
                break;
            }
        }
        if (a.node >= 0 && a.node < int(pose.size())) {
            NodePose& np = pose[size_t(a.node)];
            switch (a.channel) {
                case ProcAnim::Translate: np.t += a.axis * v; break;
                case ProcAnim::Rotate: np.r = qnormalize(np.r * quat::axisAngle(a.axis, angle)); break;
                case ProcAnim::Scale: np.s = mul(np.s, float3{1, 1, 1} + a.axis * v); break;
            }
        } else if (a.node < 0) {
            switch (a.channel) {
                case ProcAnim::Translate: objectXf = objectXf * mat4::translate(a.axis * v); break;
                case ProcAnim::Rotate: objectXf = objectXf * mat4::rotate(quat::axisAngle(a.axis, angle)); break;
                case ProcAnim::Scale: objectXf = objectXf * mat4::scale(float3{1, 1, 1} + a.axis * v); break;
            }
        }
    }
}

} // namespace aiverse::render
