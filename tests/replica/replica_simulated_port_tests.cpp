#include "engine/net/SimNet.h"
#include "tests/replica/ReplicaTest.h"
#include <chrono>
#include <thread>

namespace rt {

TEST(simulated_port_udp_loopback_and_live_disable) {
    auto family = SimNetwork::address("127.0.0.1", 1).family();
    auto socket = openUdpPort(0, family, true);
    auto peer = openUdpPort(0, family, true);
    CHECK(socket && peer);
    if (!socket || !peer) return;
    auto here = SimNetwork::address("127.0.0.1", socket->localPort());
    auto there = SimNetwork::address("127.0.0.1", peer->localPort());
    const auto port = socket->localPort();
    SimulatedPort radio(std::move(socket), 4);
    CHECK(radio.localPort() == port);
    Address from;
    uint8_t byte = 0;
    auto receive = [&](DatagramPort& p) {
        for (int i = 0; i < 500; ++i) {
            if (p.recvFrom(from, &byte, 1) == 1) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    };
    uint8_t data = 1;
    CHECK(radio.sendTo(there, &data, 1));
    CHECK(receive(*peer) && from == here && byte == 1);
    CHECK(peer->sendTo(here, &data, 1));
    CHECK(receive(radio) && from == there && byte == 1);

    LinkProfile p;
    p.latencyMs = 40;
    radio.setProfile(p);
    radio.advance(100);
    data = 2;
    CHECK(radio.sendTo(there, &data, 1));
    CHECK(peer->sendTo(here, &data, 1));
    for (int i = 0; i < 500 && radio.stats().sent < 4; ++i) {
        radio.advance(100);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(radio.stats().sent == 4);
    radio.setProfile({});
    radio.advance(139);
    CHECK(peer->recvFrom(from, &byte, 1) == -1);
    CHECK(radio.recvFrom(from, &byte, 1) == -1);
    data = 3;
    CHECK(radio.sendTo(there, &data, 1));
    CHECK(receive(*peer) && byte == 3);
    radio.advance(140);
    CHECK(receive(*peer) && from == here && byte == 2);
    CHECK(radio.recvFrom(from, &byte, 1) == 1 && from == there && byte == 2);
    CHECK(radio.stats().delivered == 5 && radio.stats().bytes == 5);
}

TEST(simulated_port_loss_and_duplicates_both_directions) {
    SimNetwork net;
    SimulatedPort radio(net.open("127.0.0.1", 1), 9);
    auto peer = net.open("127.0.0.1", 2);
    auto here = net.address("127.0.0.1", 1), there = net.address("127.0.0.1", 2);
    Address from;
    uint8_t data = 42, byte = 0;
    LinkProfile p;
    p.lossPercent = 100;
    radio.setProfile(p);
    auto exchange = [&] {
        CHECK(radio.sendTo(there, &data, 1));
        CHECK(peer->sendTo(here, &data, 1));
        radio.advance(100);
    };
    exchange();
    CHECK(radio.stats().dropped == 2);
    CHECK(peer->recvFrom(from, &byte, 1) == -1 && radio.recvFrom(from, &byte, 1) == -1);
    p.lossPercent = 0;
    p.duplicatePercent = 100;
    radio.setProfile(p);
    exchange();
    CHECK(radio.stats().duplicated == 2);
    for (auto now : {100, 120}) {
        radio.advance(now);
        CHECK(peer->recvFrom(from, &byte, 1) == 1 && from == here && byte == data);
        CHECK(radio.recvFrom(from, &byte, 1) == 1 && from == there && byte == data);
    }
    CHECK(radio.stats().delivered == 4 && radio.stats().sent == 4);
}

TEST(simulated_port_seed_matches_mobile_endpoint) {
    SimNetwork reference(42), clean;
    auto preset = linkPreset("bad");
    auto phone = reference.open("127.0.0.1", 1, preset);
    auto sink = reference.open("127.0.0.1", 2);
    SimulatedPort radio(clean.open("127.0.0.1", 1), 42);
    auto peer = clean.open("127.0.0.1", 2);
    auto there = clean.address("127.0.0.1", 2);
    radio.setProfile(preset);
    for (uint8_t i = 0; i < 200; ++i) {
        CHECK(radio.sendTo(there, &i, 1));
        CHECK(phone->sendTo(there, &i, 1));
    }
    for (uint64_t t = 0; t <= 135; ++t) {
        radio.advance(t);
        reference.setTime(t);
        Address from;
        uint8_t a = 0, b = 0;
        while (sink->recvFrom(from, &a, 1) == 1)
            CHECK(peer->recvFrom(from, &b, 1) == 1 && b == a);
        CHECK(peer->recvFrom(from, &b, 1) == -1);
    }
    CHECK(radio.stats().dropped == reference.stats().dropped);
    CHECK(radio.stats().duplicated == reference.stats().duplicated);
    CHECK(radio.stats().delivered == reference.stats().delivered);
}

TEST(simulated_port_bounded_queues_and_pump) {
    SimNetwork net;
    SimulatedPort radio(net.open("127.0.0.1", 1), 7);
    auto peer = net.open("127.0.0.1", 2);
    auto here = net.address("127.0.0.1", 1), there = net.address("127.0.0.1", 2);
    radio.setProfile(linkPreset("lan"));
    uint8_t byte = 42;
    for (int i = 0; i < 2049; ++i) {
        CHECK(radio.sendTo(there, &byte, 1));
        CHECK(peer->sendTo(here, &byte, 1));
    }
    CHECK(radio.stats().dropped == 1);
    radio.advance(0);
    CHECK(radio.stats().sent == 2049 + 512);
    for (int i = 0; i < 4; ++i) radio.advance(0);
    CHECK(radio.stats().sent == 4098 && radio.stats().dropped == 2);
    radio.advance(1);
    CHECK(radio.stats().delivered == 512);
    for (int i = 0; i < 3; ++i) radio.advance(1);
    Address from;
    for (int i = 0; i < 2048; ++i) CHECK(radio.recvFrom(from, &byte, 1) == 1);
    CHECK(radio.stats().delivered == 4096);
    std::vector<uint8_t> large(32768, 0);
    for (int i = 0; i < 129; ++i) CHECK(radio.sendTo(there, large.data(), large.size()));
    CHECK(radio.stats().dropped == 3);
}

} // namespace rt
