#ifndef __EMSCRIPTEN__
#include "SimNet.h"
#include <algorithm>
#include <array>
#include <queue>

namespace aiverse::net {

namespace {
struct Packet {
    uint64_t at, order;
    Address address;
    std::vector<uint8_t> data;
    bool operator<(const Packet& o) const { return at != o.at ? at > o.at : order > o.order; } // min-heap
};
bool linkLoss(const LinkProfile& profile, uint32_t& burstLeft, Random& rng) {
    if (burstLeft) { --burstLeft; return true; }
    if (profile.burstPercent && rng.below(1000) < profile.burstPercent * 10) {
        burstLeft = profile.burstLength;
        return true;
    }
    return profile.lossPercent && rng.below(100) < profile.lossPercent;
}

uint64_t linkDelay(const LinkProfile& p, Random& rng) {
    return uint64_t(p.latencyMs) + (p.jitterMs ? rng.below(p.jitterMs + 1) : 0);
}

uint32_t duplicateDelay(uint32_t percent, Random& rng) {
    return percent && rng.below(100) < percent ? 1 + rng.below(20) : 0;
}
} // namespace

struct SimNetwork::Endpoint {
    Address addr;
    std::priority_queue<Packet> queue;
    LinkProfile profile;
    uint32_t burstLeft = 0;
    bool suspended = false, closed = false;
};

class SimPort final : public DatagramPort {
public:
    SimPort(SimNetwork& net, std::shared_ptr<SimNetwork::Endpoint> e) : net_(net), e_(std::move(e)) {}
    ~SimPort() override { e_->closed = true; }
    bool sendTo(const Address& to, const uint8_t* data, size_t n) override { net_.send(*e_, to, data, n); return true; }
    int recvFrom(Address& from, uint8_t* buf, size_t cap) override { return net_.recv(*e_, from, buf, cap); }
    uint16_t localPort() const override { return port_; }
    uint16_t port_ = 0;
private:
    SimNetwork& net_;
    std::shared_ptr<SimNetwork::Endpoint> e_;
};

LinkProfile linkPreset(const std::string& name, bool* found) {
    LinkProfile p;
    bool ok = true;
    if (name == "lan") { p.latencyMs = 1; }
    else if (name == "wifi") { p.latencyMs = 20; p.jitterMs = 10; p.lossPercent = 1; }
    else if (name == "4g") { p.latencyMs = 40; p.jitterMs = 30; p.lossPercent = 3; p.burstPercent = 1; p.burstLength = 4; }
    else if (name == "3g") { p.latencyMs = 75; p.jitterMs = 60; p.lossPercent = 10; p.burstPercent = 1; p.burstLength = 6; }
    else if (name == "bad") { p.latencyMs = 75; p.jitterMs = 40; p.lossPercent = 20; p.burstPercent = 1; p.burstLength = 5; p.duplicatePercent = 1; }
    else ok = false;
    if (found) *found = ok;
    return p;
}

Address SimNetwork::address(const std::string& ip, uint16_t port) {
    Address a;
    Address::resolve(ip, port, a, true);
    return a;
}

std::unique_ptr<DatagramPort> SimNetwork::open(const std::string& ip, uint16_t port, LinkProfile profile) {
    auto e = std::make_shared<Endpoint>();
    e->addr = address(ip, port);
    e->profile = profile;
    endpoints_.push_back(e);
    auto p = std::make_unique<SimPort>(*this, e);
    p->port_ = port;
    return p;
}

SimNetwork::Endpoint* SimNetwork::find(const Address& a) {
    for (auto& e : endpoints_) if (!e->closed && e->addr == a) return e.get();
    return nullptr;
}

void SimNetwork::setProfile(const Address& endpoint, LinkProfile p) { if (auto* e = find(endpoint)) e->profile = p; }
void SimNetwork::rebind(const Address& endpoint, const std::string& ip, uint16_t port) {
    if (auto* e = find(endpoint)) { e->addr = address(ip, port); e->queue = {}; }
}
void SimNetwork::setSuspended(const Address& endpoint, bool s) { if (auto* e = find(endpoint)) e->suspended = s; }

bool SimNetwork::lose(Endpoint& e) {
    return e.suspended || linkLoss(e.profile, e.burstLeft, rng_);
}

void SimNetwork::send(Endpoint& from, const Address& to, const uint8_t* data, size_t n) {
    ++stats_.sent;
    stats_.bytes += n;
    Endpoint* dst = find(to);
    if (lose(from) || !dst || lose(*dst)) { ++stats_.dropped; return; }
    const uint64_t at = now_ + linkDelay(from.profile, rng_) + linkDelay(dst->profile, rng_);
    std::vector<uint8_t> bytes(data, data + n);
    const uint32_t dup = from.profile.duplicatePercent + dst->profile.duplicatePercent;
    if (const auto extra = duplicateDelay(dup, rng_)) {
        ++stats_.duplicated;
        dst->queue.push({at + extra, order_++, from.addr, bytes});
    }
    dst->queue.push({at, order_++, from.addr, std::move(bytes)});
}

int SimNetwork::recv(Endpoint& at, Address& from, uint8_t* buf, size_t cap) {
    while (!at.queue.empty() && at.queue.top().at <= now_) {
        Packet p = at.queue.top();
        at.queue.pop();
        if (at.suspended) { ++stats_.dropped; continue; }
        ++stats_.delivered;
        from = p.address;
        const size_t n = std::min(cap, p.data.size());
        std::copy(p.data.begin(), p.data.begin() + long(n), buf);
        return int(n);
    }
    return -1;
}

struct SimulatedPort::Impl {
    static constexpr size_t kMaxPackets = 2048, kMaxBytes = 4 * 1024 * 1024;
    static constexpr size_t kBatch = 512;
    struct Queue {
        std::priority_queue<Packet> packets;
        size_t bytes = 0;
        bool ready(uint64_t now) const { return !packets.empty() && packets.top().at <= now; }
        void pop() {
            bytes -= packets.top().data.size();
            packets.pop();
        }
    };
    Queue incoming, outgoing;
    std::unique_ptr<DatagramPort> port;
    std::array<uint8_t, 65535> buffer;
    Random rng;
    uint64_t now = 0, order = 0;
    LinkProfile profile;
    uint32_t burstLeft = 0;
    bool enabled = false;
    SimNetStats stats;

    Impl(std::unique_ptr<DatagramPort> p, uint64_t seed) : port(std::move(p)), rng(seed) {}

    void count(size_t n) {
        ++stats.sent;
        stats.bytes += n;
    }

    bool transmit(const Address& to, const uint8_t* data, size_t n) {
        if (!port->sendTo(to, data, n)) { ++stats.dropped; return false; }
        ++stats.delivered;
        return true;
    }

    void enqueue(Queue& q, uint64_t delay, const Address& address, const uint8_t* data, size_t n) {
        if (q.packets.size() >= kMaxPackets || n > kMaxBytes - q.bytes) {
            ++stats.dropped;
            return;
        }
        Packet p{now + std::min(delay, UINT64_MAX - now), order++, address, {}};
        if (n) p.data.assign(data, data + n);
        q.packets.push(std::move(p));
        q.bytes += n;
    }

    // One radio link, including a shared burst state, as for a SimNetwork endpoint.
    // Simulated losses and tail drops look like successful UDP sends to the caller.
    bool route(bool outbound, const Address& address, const uint8_t* data, size_t n) {
        count(n);
        if (!enabled) return transmit(address, data, n);
        if (linkLoss(profile, burstLeft, rng)) { ++stats.dropped; return true; }
        const auto delay = linkDelay(profile, rng);
        const auto extra = duplicateDelay(profile.duplicatePercent, rng);
        auto& q = outbound ? outgoing : incoming;
        if (outbound && !delay) {
            if (!transmit(address, data, n)) return false;
        } else enqueue(q, delay, address, data, n);
        if (extra) {
            ++stats.duplicated;
            enqueue(q, delay + extra, address, data, n);
        }
        return true;
    }
};

SimulatedPort::SimulatedPort(std::unique_ptr<DatagramPort> port, uint64_t seed)
    : impl_(std::make_unique<Impl>(std::move(port), seed)) {}
SimulatedPort::~SimulatedPort() = default;

uint16_t SimulatedPort::localPort() const { return impl_->port ? impl_->port->localPort() : 0; }
const SimNetStats& SimulatedPort::stats() const { return impl_->stats; }

void SimulatedPort::setProfile(LinkProfile profile) {
    auto& i = *impl_;
    if (profile.burstPercent != i.profile.burstPercent || profile.burstLength != i.profile.burstLength)
        i.burstLeft = 0;
    i.profile = profile;
    i.enabled = profile.lossPercent || profile.burstPercent || profile.latencyMs ||
                profile.jitterMs || profile.duplicatePercent;
}

void SimulatedPort::advance(uint64_t nowMs) {
    auto& i = *impl_;
    if (!i.port) return;
    i.now = std::max(i.now, nowMs);
    for (size_t j = 0; j < Impl::kBatch && i.outgoing.ready(i.now); ++j) {
        const auto& p = i.outgoing.packets.top();
        i.transmit(p.address, p.data.data(), p.data.size());
        i.outgoing.pop();
    }
    if (!i.enabled) return;
    for (size_t j = 0; j < Impl::kBatch; ++j) {
        Address from;
        int n = i.port->recvFrom(from, i.buffer.data(), i.buffer.size());
        if (n < 0) break;
        i.route(false, from, i.buffer.data(), size_t(n));
    }
}

bool SimulatedPort::sendTo(const Address& to, const uint8_t* data, size_t n) {
    auto& i = *impl_;
    if (!i.port || (n && !data) || (i.enabled && n > i.buffer.size())) return false;
    return i.route(true, to, data, n);
}

int SimulatedPort::recvFrom(Address& from, uint8_t* buf, size_t cap) {
    auto& i = *impl_;
    if (i.incoming.ready(i.now)) {
        const auto& p = i.incoming.packets.top();
        from = p.address;
        const size_t n = std::min(cap, p.data.size());
        if (n) std::copy_n(p.data.begin(), n, buf);
        i.incoming.pop();
        ++i.stats.delivered;
        return int(n);
    }
    if (i.enabled || !i.port) return -1;
    const int n = i.port->recvFrom(from, buf, cap);
    if (n >= 0) { i.count(size_t(n)); ++i.stats.delivered; }
    return n;
}

} // namespace aiverse::net
#endif
