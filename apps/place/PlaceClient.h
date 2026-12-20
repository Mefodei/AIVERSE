// Place client logic without graphics: replica client, own character predicted with the server's
// stepCharacter in a PredictionWorld (the static + kinematic scene the server sent, proxies of the replicated
// bodies and characters nearby), corrections smoothed (net/Smoothing.h), simple statistics for the HUD and
// the load test. Used by the graphical client and bots.
#pragma once
#include <memory>
#include <deque>
#include <optional>
#include "apps/place/PlacePredict.h"
#include "engine/net/replica/EcsMirrors.h"
#include "apps/place/PlaceProtocol.h"
#include "engine/net/Smoothing.h"
#include "engine/physics/Scene.h"

namespace aiverse::place {

struct PlaceClientStats {
    uint64_t reconciles = 0, corrections = 0;   // corrections: reconciles that moved the prediction > 1 cm
    float lastCorrection = 0, maxCorrection = 0;
    double sumCorrection = 0;
    uint32_t rttMs = 0;
    float snapshotsPerSecond = 0, bytesInPerSecond = 0, bytesOutPerSecond = 0;
    uint64_t spawnDenied = 0;
};

// Input frames are 6 bytes: 8 redundant copies per packet (~4 KB/s up) deliver every frame over SimNet "4g"
// (docs/replica.md § Numbers); a frame lost in every copy is skipped by the server and costs one corrected step.
inline replica::ClientOptions defaultClientOptions() { replica::ClientOptions o; o.inputRedundancy = 8; o.adaptiveDelay = true; return o; }

class PlaceClient {
public:
    explicit PlaceClient(std::unique_ptr<net::Conn> connection, replica::ClientOptions options = defaultClientOptions());
    ~PlaceClient();
    // Once per fixed tick (scene tick rate): poll, reconcile on new snapshots, then send + predict `input`
    // (when ready). Returns false while not ready.
    bool update(uint64_t nowMs, const Input& input);
    void poll(uint64_t nowMs);                 // network only (e.g. between ticks)
    void advanceSmoothing(float dtMs) { smoother_.advance(dtMs); cameraSmoother_.advance(dtMs); if (world_) world_->advanceBodySmoothing(dtMs); }
    void spawnBox();
    uint32_t callRpc(replica::ObjectId id, const std::string& name, const Json& value);
    std::optional<replica::RpcMessage> takeRpc();
    replica::ObjectId entityByName(const std::string& name) const;
    std::optional<Json> fieldValue(replica::ObjectId id, const std::string& key) const;
    struct PredictionStats { uint64_t pending=0, corrections=0, replays=0; };
    // Overlay only explicitly public predicted visual bindings, after interpolation.
    void applyVisualPrediction(replica::ObjectId id, std::array<float,4>& position,
                               std::array<float,4>& rotation, std::array<float,4>& scale) const;
    const PredictionStats& predictionStats() const { return predictionStats_; }
    bool requestValue(replica::ObjectId id, const std::string& key, const Json& value);
    std::optional<int32_t> playerField(replica::ObjectId id, const std::string& key) const;
    bool requestField(const std::string& key, int32_t value); // queued, never predicts acceptance
    // Track an already replicated object by identity, never by reusable name.
    Entity trackMirror(replica::ObjectId id, replica::EcsFields policy);
    Entity trackWorldMirror(replica::ObjectId id);
    void untrackMirror(replica::ObjectId id) { mirrors_.untrack(id); }
    const replica::EcsMirrors& mirrors() const { return mirrors_; }
    void forgetPrivateState();
    // An absent grant is distinct from an empty budget.
    std::optional<unsigned> spawnCredits(replica::ObjectId id) const {
        if (id != own_) return {};
        const auto* grant = ownerState(id);
        if (!grant) return {};
        return grant->payload[0];
    }

    bool ready() const;                        // scene received, own character known
    bool connected() const { return client_.connected(); }
    replica::Client& replica() { return client_; }
    const replica::Client& replica() const { return client_; }
    const Schema& schema() const { return schema_; }
    replica::ObjectId own() const { return own_; }
    const physics::CharacterState& predicted() const;
    b3Vec3 drawPosition() const;               // predicted + smoothed correction (the character drawn)
    // What the camera follows: the same corrections faded in more slowly (kCameraHalfLifeMs), so a correction
    // never moves the view by more than ~7 % of it per frame.
    b3Vec3 cameraPosition() const;
    static constexpr float kCameraHalfLifeMs = 150;
    const Json* scene() const { return world_ ? &sceneJson_ : nullptr; }
    const std::vector<BodyLook>& staticLooks() const { return looks_; }
    // The prediction world: static and kinematic bodies by their scene ids (+ unnamed proxies).
    physics::Scene* staticScene() { return world_ ? &world_->scene() : nullptr; }
    bool predictedBodyPose(replica::ObjectId id, b3Vec3& position, b3Quat& rotation) const {
        return ready() && client_.connected() && simulateBodies && client_.classOf(id)==schema_.body &&
               world_->bodyPose(client_,id,predicted().position,position,rotation);
    }
    BodyPredictionStats bodyPredictionStats() const { return world_ ? world_->bodyStats() : BodyPredictionStats{}; }
    PredictionWorld* predictionWorld() { return world_.get(); }
    // Yaw the ground turned the own character by (rotating platforms) since the last call: add it to the look yaw.
    float takeGroundTurn() { float t = groundTurn_; groundTurn_ = 0; return t; }
    // Prediction world options (PredictionWorld::simulateBodies / stepOthers), applied at the next snapshot.
    bool simulateBodies = true, stepOthers = true;
    const PlaceClientStats& stats() const { return stats_; }
    const physics::CharacterParams& params() const { return params_; }
    float dt() const { return world_ ? world_->scene().dt() : 1.0f / 60; }

private:
    const replica::OwnerState* ownerState(replica::ObjectId id) const {
        auto* grant = privateState_.get(id);
        if (!client_.connected() || !client_.slot() || !id || (id!=own_ && client_.classOf(id)!=schema_.entity) || !client_.exists(id) ||
            client_.ownerOf(id)!=client_.slot() || !grant || grant->payload.empty()) return {};
        return grant;
    }
    struct Assignment {
        replica::ObjectId id;
        uint64_t lease;
        uint32_t seq;
        std::string key;
        Json value;
    };
    std::deque<Assignment> pending_;
    uint32_t sequence_ = 0;
    PredictionStats predictionStats_;
    void reconcileFields();
    Json predictionRules(replica::ObjectId id, uint32_t* ack=nullptr) const;
    void reconcile();
    void findOwn();
    void rewindWorld(const physics::CharacterState& from);
    physics::CharacterState authoritative() const;
    uint32_t appliedInput() const;             // the server's kCharInput, widened next to the newest sent frame

    Schema schema_;
    replica::Client client_;
    void syncMirrors();
    replica::EcsReplicaCache privateState_;
    replica::RpcInbox rpcInbox_;
    replica::EcsMirrors mirrors_;
    physics::CharacterParams params_;
    Json sceneJson_;
    std::unique_ptr<PredictionWorld> world_;
    std::vector<BodyLook> looks_;
    std::unique_ptr<replica::Predictor<physics::CharacterState, Input>> predictor_;
    net::CorrectionSmoother smoother_, cameraSmoother_;
    replica::ObjectId own_ = 0;
    uint32_t reconciledTick_ = 0, lastSent_ = 0;
    float groundTurn_ = 0;
    uint64_t nowMs_ = 0, lastPing_ = 0, windowStart_ = 0, windowSnapshots_ = 0, windowIn_ = 0, windowOut_ = 0;
    PlaceClientStats stats_;
};
}
