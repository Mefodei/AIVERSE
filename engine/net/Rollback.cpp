#include "Rollback.h"
#include "LockstepMode.h"
#include "../sim/LocalInputHistory.h"
#include <algorithm>
#include <chrono>

namespace aiverse::net {

static bool canonicalLess(const Command& a, const Command& b) {
    return a.player != b.player ? a.player < b.player : a.seq < b.seq;
}

RollbackSession::RollbackSession(Simulation& sim, SessionConfig cfg, std::vector<uint8_t> controlled, SendFrame sendFrame,
                                 SendChecksum sendChecksum)
    : sim_(sim), cfg_(cfg), window_(controlled.empty() ? 0 : cfg.rollbackWindow), controlled_(std::move(controlled)),
      sendFrame_(std::move(sendFrame)), sendChecksum_(std::move(sendChecksum)) {
    requireLockstepMode();   // float build: refuse before touching the simulation (LockstepMode.h)
    if (!sim_.canAttachSession(WorldRole::LockstepPeer))
        throw std::invalid_argument("incompatible rollback simulation");
    previousCowSnapshots_=sim_.world().cowSnapshotsEnabled();
    if(cfg_.incrementalWorldSnapshots)sim_.world().enableCowSnapshots(true);
    ring_.resize(window_ + 2);
    ringTick_.assign(ring_.size(), UINT32_MAX);
    confirmedNext_ = sim_.tick();
    // A resumed peer can verify progress after two new steps. Keep the tick
    // fixed across prediction rollbacks and publish only after confirmation.
    // If a regular checkpoint is nearer, use it and keep its ring slot intact.
    if (cfg_.retainCheckpoints && confirmedNext_ && cfg_.checksumInterval &&
        cfg_.checksumInterval - confirmedNext_ % cfg_.checksumInterval > 2)
        resumeCheckTick_ = confirmedNext_ + 2;
    nextFrame_ = sim_.tick() + cfg_.inputDelay;
    sim_.bindSession(WorldRole::LockstepPeer, [this](Command&& c) { return submitLocal(std::move(c)); });
}

RollbackSession::~RollbackSession() {
    sim_.setCommandSink(nullptr);
    if(cfg_.incrementalWorldSnapshots && !previousCowSnapshots_) {
        // Release shared snapshots before returning World to legacy deep-copy mode.
        ring_.clear();
        sim_.world().enableCowSnapshots(false);
    }
}

uint32_t RollbackSession::submitLocal(Command&& c) {
    if (std::find(controlled_.begin(), controlled_.end(), c.player) == controlled_.end()) return 0; // not ours: ignore
    collecting_.push_back(std::move(c));
    return std::max(nextFrame_, sim_.tick() + cfg_.inputDelay);
}

void RollbackSession::confirm(uint32_t first, uint32_t count, const std::vector<Command>& cmds) {
    if (first + count <= confirmedNext_) return;           // duplicate (e.g. history after a resume)
    if (first > confirmedNext_) { broken_ = true; return; }
    std::map<uint32_t, std::vector<Command>> byTick;
    for (auto& c : cmds) if (c.tick >= first && c.tick < first + count) byTick[c.tick].push_back(c);
    for (uint32_t t = confirmedNext_; t < first + count; ++t) {
        auto& list = byTick[t];
        std::sort(list.begin(), list.end(), canonicalLess);
        if (t < sim_.tick()) {
            auto it = applied_.find(t);
            const std::vector<Command> none;
            if (!(list == (it != applied_.end() ? it->second : none))) rollbackTo_ = std::min(rollbackTo_, t);
            if (it != applied_.end()) applied_.erase(it);
        }
        confirmed_[t] = std::move(list);
        local_.erase(t);
    }
    confirmedNext_ = first + count;
    // Confirmed inputs below the oldest tick we could still roll back to are no longer needed.
    const uint32_t keepFrom = std::min({sim_.tick(), rollbackTo_, confirmedNext_});
    while (!confirmed_.empty() && confirmed_.begin()->first + 1 < keepFrom) confirmed_.erase(confirmed_.begin());
}

void RollbackSession::serverTime(uint32_t serverTick, uint32_t rttMs, uint64_t nowMs) {
    serverTick_ = serverTick; rtt_ = rttMs; serverAt_ = nowMs; haveServerTime_ = true;
}

void RollbackSession::clockRate(uint32_t serverTick, uint32_t rateQ16, uint32_t rttMs, uint64_t nowMs) {
    // the server's clock was re-based at serverTick: take it as a clock sample at the old rate first
    serverTick_ = serverTick; rtt_ = rttMs; serverAt_ = nowMs; haveServerTime_ = true;
    rate_ = double(rateQ16) / 65536.0;
}

int32_t RollbackSession::drift(uint64_t nowMs) const {
    if (!haveServerTime_) return 0;
    const double tickMs = 1000.0 / sim_.tickRate();
    const double est = serverTick_ + (double(nowMs - serverAt_) + rtt_ * 0.5) / tickMs * rate_;
    return int32_t(double(sim_.tick()) - est);
}

bool RollbackSession::stepTick(bool resim) {
    // Readiness and input injection are one Simulation owner operation.
    const uint32_t s = sim_.tick();
    const bool advanced=sim_.stepWithInput([&]{
    if (!resim) {
        // Close the frame for tick s + delay: everything issued until now executes then.
        const uint32_t f = s + cfg_.inputDelay;
        if (f >= nextFrame_ && !controlled_.empty()) {
            std::map<uint8_t, uint32_t> seq;
            for (auto& c : collecting_) { c.tick = f; c.seq = ++seq[c.player]; }
            std::sort(collecting_.begin(), collecting_.end(), canonicalLess);
            sendFrame_(f, collecting_);
            if (f >= confirmedNext_) local_[f] = collecting_;
            collecting_.clear();
            nextFrame_ = f + 1;
        }
    }
    std::vector<Command> inputs;
    if (s < confirmedNext_) {
        if (auto it = confirmed_.find(s); it != confirmed_.end()) inputs = it->second;
    } else {
        const size_t slot = s % ring_.size();
        sim_.saveState(ring_[slot]);
        ringTick_[slot] = s;
        if (auto it = local_.find(s); it != local_.end()) inputs = it->second;
        applied_[s] = inputs;
        ++stats_.predictedTicks;
    }
    for (auto& c : inputs) sim_.injectSessionFrame(c);
    });
    if(!advanced)return false;
    const uint32_t now = sim_.tick();
    if(now==s){broken_=true;return false;}
    if (cfg_.checksumInterval && (now % cfg_.checksumInterval == 0 || now == resumeCheckTick_)) {
        hashes_[now] = sim_.checksum();
        if (cfg_.retainCheckpoints) {
            auto& state = recovery_[(now / cfg_.checksumInterval) % 2];
            if (!state || state.use_count() > 1) state = std::make_shared<SimSnapshot>();
            sim_.saveState(*state);
        }
    }
    if (!result_ && !candResult_) {
        if (int r = sim_.result()) { candResult_ = r; candTick_ = now; candHash_ = sim_.checksum(); }
    }
    return true;
}

std::shared_ptr<const SimSnapshot> RollbackSession::checkpoint(uint32_t tick, uint64_t hash) const {
    if (broken_ || !tick || tick > confirmedNext_ || rollbackTo_ != UINT32_MAX) return {};
    for (const auto& state : recovery_) {
        if (!state || state->tick != tick) continue;
        for (auto it = confirmedChecksums_.rbegin(); it != confirmedChecksums_.rend() && it->first >= tick; ++it)
            if (it->first == tick && it->second == hash) return state;
    }
    return {};
}

void RollbackSession::rollback() {
    const uint32_t from = rollbackTo_;
    rollbackTo_ = UINT32_MAX;
    const uint32_t target = sim_.tick();
    if (from >= target) return;
    const size_t slot = from % ring_.size();
    if (ringTick_[slot] != from) { broken_ = true; return; }
    if (rollbackHook_) rollbackHook_(true);
    // Already submitted inputs are replayed below. Keep the local producer
    // clock at the send frontier even when the predicted world rolls back.
    if (const auto* history = sim_.world().resourceConst<LocalInputHistory>(); history && history->carryToPrediction)
        history->carryToPrediction(sim_.world(), ring_[slot].world);
    sim_.loadState(ring_[slot]);
    ++stats_.rollbacks;
    stats_.maxRollback = std::max(stats_.maxRollback, target - from);
    for (auto it = hashes_.begin(); it != hashes_.end();) it = it->first > from ? hashes_.erase(it) : std::next(it);
    if (candResult_ && candTick_ > from) candResult_ = 0;
    while (sim_.tick() < target) {
        if(!stepTick(true)){broken_=true;break;}
        ++stats_.resimulatedTicks;
    }
    if (rollbackHook_) rollbackHook_(false);
}

double RollbackSession::renderAlpha() const {
    // A stall or the catch-up budget can leave one or more full ticks queued. Never extrapolate.
    return std::clamp(acc_ * sim_.tickRate(), 0.0, 1.0);
}

int RollbackSession::update(double seconds, uint64_t nowMs) {
    if (broken_) return 0;
    if (rollbackTo_ != UINT32_MAX) rollback();
    if(broken_)return 0;

    const double tickLen = 1.0 / sim_.tickRate();
    // Pace to the server clock: speed up when behind, slow down when ahead.
    const int32_t d = drift(nowMs);
    double speed = 1.0;
    if (d < -2) speed = std::min(1.0 + 0.1 * double(-d), 2.0);
    else if (d > 2) speed = std::max(1.0 - 0.1 * double(d), 0.5);
    acc_ += seconds * speed * rate_;
    if (sendClockRate_ && !controlled_.empty()) {
        // report the game speed of the simulation (deterministic state; a misprediction is corrected by the next report)
        const double want = sim_.module().speedScale(sim_);
        const uint32_t q = uint32_t(std::min(4.0, std::max(0.25, want)) * 65536.0 + 0.5);
        if (q != sentRate_) { sentRate_ = q; sendClockRate_(sim_.tick(), q); }
    }

    int stepped = 0;
    const bool farBehind = d < -int32_t(sim_.tickRate()); // more than a second: reconnect / resume
    if (farBehind) {
        const auto t0 = std::chrono::steady_clock::now();
        while (canStep() && drift(nowMs) < 0) {
            if(!stepTick(false)){++stats_.stallUpdates;break;}
            ++stepped;
            if ((stepped & 15) == 0 && std::chrono::steady_clock::now() - t0 > std::chrono::milliseconds(cfg_.catchUpBudgetMs)) break;
        }
        acc_ = 0;
    } else {
        while (acc_ >= tickLen && stepped < 8) {
            if (!canStep()) { ++stats_.stallUpdates; acc_ = std::min(acc_, tickLen); break; }
            if(!stepTick(false)){++stats_.stallUpdates;acc_=std::min(acc_,tickLen);break;}
            ++stepped;
            acc_ -= tickLen;
        }
        if (acc_ > tickLen * 4) acc_ = tickLen * 4;
    }

    if (!result_ && candResult_ && candTick_ <= confirmedNext_ && rollbackTo_ == UINT32_MAX) {
        result_ = candResult_; resultTick_ = candTick_; resultHash_ = candHash_;
    }
    // Checksums of states that can no longer change.
    while (!hashes_.empty() && hashes_.begin()->first <= confirmedNext_ && rollbackTo_ == UINT32_MAX) {
        sendChecksum_(hashes_.begin()->first, hashes_.begin()->second);
        confirmedChecksums_.push_back(*hashes_.begin());   // match recording (lockstep/MatchRecord.h)
        hashes_.erase(hashes_.begin());
    }
    return stepped;
}

} // namespace aiverse::net
