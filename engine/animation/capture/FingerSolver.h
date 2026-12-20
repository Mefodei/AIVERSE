#pragma once
// MIMIC (video mocap) — fingers from 21-point hand landmarks (MediaPipe Hands / COCO-WholeBody order:
// 0 wrist; thumb 1-4; index 5-8; middle 9-12; ring 13-16; pinky 17-20; each finger base → tip).
//
// Runs after the body solve (PoseSolver): the rig hand already has its rotation, so finger directions are taken
// relative to the captured hand frame (wrist → middle base, index base → pinky base) and re-expressed in the rig
// hand's frame. Each finger bone is swung onto its captured segment direction (fingers are hinges; twist is kept from
// the bind pose). A distal bone without a child node follows its captured tip direction with its parent's bind axis.
// Finger chains come from the host or from suggestFingerChains (names: thumb/index/middle/ring/pinky|little, or the
// hand's child chains in node order). Per hand and frame the solve is independent: GPU twin GpuCapture.h (fingers kernel, tolerance).
#include "PoseSolver.h"
#include <cctype>

namespace aiverse::animation::capture {

// Rig finger bones: [hand side][finger 0..4 thumb..pinky][bone 0..2], -1 when absent.
struct FingerChains {
    std::array<std::array<std::array<int, 3>, 5>, 2> node{};
    FingerChains() { for (auto& s : node) for (auto& f : s) f = {-1, -1, -1}; }
    bool any(int side) const { for (const auto& f : node[size_t(side)]) if (f[0] >= 0) return true; return false; }
};

inline FingerChains suggestFingerChains(const render::Model& m, int leftHand, int rightHand) {
    FingerChains c;
    auto lower = [](std::string s) { for (auto& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch))); return s; };
    for (int s = 0; s < 2; ++s) {
        const int hand = s ? rightHand : leftHand;
        if (hand < 0 || size_t(hand) >= m.nodes.size()) continue;
        std::vector<std::array<int, 3>> chains;
        std::vector<std::string> names;
        for (int child : m.nodes[size_t(hand)].children) {
            std::array<int, 3> ch{child, -1, -1};
            int n = child;
            for (int k = 1; k < 3; ++k) {
                if (m.nodes[size_t(n)].children.empty()) break;
                n = m.nodes[size_t(n)].children.front();
                ch[size_t(k)] = n;
            }
            if (ch[1] < 0) continue;   // not a finger chain (e.g. a weapon socket)
            chains.push_back(ch);
            names.push_back(lower(m.nodes[size_t(child)].name));
        }
        const char* keys[5][2] = {{"thumb", "thumb"}, {"index", "pointer"}, {"middle", "mid"}, {"ring", "ring"}, {"pinky", "little"}};
        bool named = false;
        for (size_t i = 0; i < chains.size(); ++i)
            for (int f = 0; f < 5; ++f)
                if (names[i].find(keys[f][0]) != std::string::npos || names[i].find(keys[f][1]) != std::string::npos) {
                    if (c.node[size_t(s)][size_t(f)][0] < 0) c.node[size_t(s)][size_t(f)] = chains[i];
                    named = true;
                    break;
                }
        if (!named) for (size_t i = 0; i < chains.size() && i < 5; ++i) c.node[size_t(s)][i] = chains[i];
    }
    return c;
}

// Swings the finger bones of `pose` (local pose, body already solved) onto the captured hands.
inline void solveFingers(const render::Model& m, render::Pose& pose, const FingerChains& chains, int leftHand, int rightHand,
                         const std::array<const HandPose*, 2>& hands, float minConfidence = 0.3f) {
    using namespace solve_detail;
    render::Pose bind; render::bindPose(m, bind);
    std::vector<render::mat4> bindWorld; render::worldMatrices(m, bind, bindWorld);
    std::vector<render::mat4> world; render::worldMatrices(m, pose, world);
    auto P0 = [&](int n) { return positionOf(bindWorld[size_t(n)]); };
    for (int s = 0; s < 2; ++s) {
        const int hand = s ? rightHand : leftHand;
        const HandPose* h = hands[size_t(s)];
        if (hand < 0 || !h || !h->present(minConfidence) || !chains.any(s)) continue;
        const auto& F = chains.node[size_t(s)];
        if (F[1][0] < 0 || F[2][0] < 0 || F[4][0] < 0) continue;   // index, middle, pinky define the hand frame
        // Captured and bind hand frames: wrist → middle base, index base → pinky base.
        auto capFrame = frameOf(h->point[9] - h->point[0], h->point[5] - h->point[17]);
        auto bindFrame = frameOf(P0(F[2][0]) - P0(hand), P0(F[1][0]) - P0(F[4][0]));
        if (!capFrame || !bindFrame) continue;
        const quat handNow = render::rotationOf(world[size_t(hand)]), handBind = render::rotationOf(bindWorld[size_t(hand)]);
        const quat capToRig = handNow * conj(handBind) * *bindFrame * conj(*capFrame);
        // Finger chains in order; world rotations are updated as we go so children see their posed parents.
        for (int f = 0; f < 5; ++f) {
            const auto& chain = F[size_t(f)];
            if (chain[0] < 0) continue;
            const int base = f == 0 ? 1 : 1 + 4 * f;   // first landmark of the finger
            for (int k = 0; k < 3; ++k) {
                const int node = chain[size_t(k)];
                if (node < 0) break;
                const int parent = m.nodes[size_t(node)].parent;
                const int next = k < 2 ? chain[size_t(k + 1)] : -1;
                // bind direction of the bone in world space
                const float3 bindDir = next >= 0 ? P0(next) - P0(node)
                                                 : (k > 0 ? P0(node) - P0(chain[size_t(k - 1)]) : P0(node) - P0(hand));
                const float3 capDir = capToRig.rotate(h->point[size_t(base + k + 1)] - h->point[size_t(base + k)]);
                // current world rotation of the bone with its bind local rotation under the posed parent
                const quat parentWorld = parent >= 0 ? render::rotationOf(world[size_t(parent)]) : quat{};
                const quat boneBindWorld = render::rotationOf(bindWorld[size_t(node)]);
                const quat parentBindWorld = parent >= 0 ? render::rotationOf(bindWorld[size_t(parent)]) : quat{};
                const quat fk = parentWorld * conj(parentBindWorld) * boneBindWorld;
                const float3 dirNow = (fk * conj(boneBindWorld)).rotate(bindDir);
                const float3 a = render::normalize(dirNow), b = render::normalize(capDir);
                const float d = render::dot(a, b);
                quat swing{};
                if (d < 0.99999f) {
                    const float3 cr = render::cross(a, b);
                    swing = render::length(cr) < 1e-6f ? quat::axisAngle(std::abs(a.x) < 0.9f ? render::cross(a, {1, 0, 0}) : render::cross(a, {0, 1, 0}), 3.14159265f)
                                                        : render::qnormalize(quat{cr.x, cr.y, cr.z, 1.f + d});
                }
                const quat target = render::qnormalize(swing * fk);
                pose[size_t(node)].r = render::qnormalize(conj(parentWorld) * target);
                // refresh this node's world matrix for its children
                render::worldMatrices(m, pose, world);
            }
        }
    }
}

// Keep the existing body-only API. Use the same binding and sample indices
// for both solvers. Direction vectors are relative to the observed palm, so
// image observations stay planar even after the body has been lifted.
// GPU-TWIN: exempt — dispatch to existing pose and finger kernels.
// SIMD: exempt — per-clip routing and validity checks.
inline PoseSolveResult solveTrackWithFingers(
    const CaptureTrack& t, const render::Model& rig, std::map<std::string, std::string> roles,
    const PoseSolveSettings& s = {},
    const std::function<std::map<std::string, std::string>(const render::Model&)>& suggestRoles = {}) {
    if (t.hands.empty()) return solveTrack(t, rig, std::move(roles), s, suggestRoles);
    if (t.hands.size() != t.frames.size()) {
        PoseSolveResult r;
        r.error = "hand frame count differs from body frame count";
        return r;
    }
    auto fingers = [&](const RigBinding& binding, std::vector<render::Pose>& poses) {
        const int left = binding.at(SolveRole::LeftHand), right = binding.at(SolveRole::RightHand);
        const FingerChains chains = suggestFingerChains(rig, left, right);
        if (!chains.any(0) && !chains.any(1)) return;
        // A collapsed segment (common in a 2D projection) has no direction.
        // Never feed it into the antiparallel fallback in the swing solver.
        auto usable = [&](const HandPose& hand) -> const HandPose* {
            if (!hand.present(s.minConfidence)) return nullptr;
            for (size_t base = 1; base < kHandPoints; base += 4)
                for (size_t j = base; j < base + 3; ++j) {
                    const float length = render::length(hand.point[j + 1] - hand.point[j]);
                    if (!std::isfinite(length) || length < 1e-6f) return nullptr;
                }
            return &hand;
        };
        for (size_t i = 0; i < poses.size(); ++i) {
            const auto& hands = t.hands[i];
            const std::array<const HandPose*, 2> valid{usable(hands[0]), usable(hands[1])};
            if (valid[0] || valid[1]) solveFingers(rig, poses[i], chains, left, right, valid, s.minConfidence);
        }
    };
    return solve_detail::solveAndBake(t, rig, std::move(roles), s, suggestRoles, fingers);
}

} // namespace aiverse::animation::capture
