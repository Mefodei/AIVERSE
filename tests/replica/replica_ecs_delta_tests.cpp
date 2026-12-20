#include "engine/net/replica/EcsEntities.h"
#include "tests/replica/ReplicaTest.h"

namespace rt {

TEST(reliable_delta_codec_bounds_and_schema) {
    Schema a, b;
    ClassDef def{"fields", {{"state", FieldKind::Bytes}}};
    a.add(def);
    def.fields[0].delta = true;
    b.add(def);
    CHECK(a.hash() != b.hash());
    def.fields[0].kind = FieldKind::Int;
    bool rejected = false;
    try { Schema s; s.add(def); } catch (const std::runtime_error&) { rejected = true; }
    CHECK(rejected);

    std::string base(4096, 'z');
    std::string current = base;
    current.replace(700, 10, std::string("x\0y",3));
    ByteWriter w;
    CHECK(wire::writeFieldDelta(w, base, current) && w.buf.size() == 17);
    Value decoded;
    auto read = [&](const std::string& from, size_t n) {
        ByteReader r(w.buf.data(), n);
        return wire::readFieldDelta(r, from, decoded);
    };
    CHECK(read(base, w.buf.size()) && decoded.s == current);
    CHECK(!read(std::string(4096, 'y'), w.buf.size()));
    for (size_t i = 0; i < w.buf.size(); ++i) CHECK(!read(base, i));
    w.buf.push_back(1);
    CHECK(!read(base, w.buf.size()));
    w.buf.pop_back();
    w.buf[8] = w.buf[9] = 255;
    CHECK(!read(base, w.buf.size()) && decoded.s == current);
    ByteWriter fallback;
    CHECK(!wire::writeFieldDelta(fallback, base, "tiny") && fallback.buf.empty());
    CHECK(!wire::writeFieldDelta(fallback, base, std::string(4097, 'z')));
}

static uint64_t projectionTraffic(bool delta) {
    Schema schema, prototype;
    auto cls = EcsEntities::define(prototype);
    auto def = prototype.cls(cls);
    CHECK(def.fields[EcsEntities::Fields].delta);
    def.fields[EcsEntities::Fields].delta = delta;
    cls = schema.add(def);
    Server server(schema);
    World world;
    EcsReplica bridge(server, world, 47);
    EcsEntities entities(world, bridge, cls);
    auto policy = EcsFields::read(Json::parse(R"({"replication":[
        {"key":"A.position","type":"vec3","read":"public","write":"server","min":-100,"max":100,"initial":[1,2,3]},
        {"key":"B.score","type":"int","read":"public","write":"server","min":0,"max":200,"initial":0},
        {"key":"C.target","type":"vec3","read":"public","write":"server","min":-100,"max":100,"initial":[40,50,60]},
        {"key":"D.secret","type":"int","read":"owner","write":"server","min":0,"max":200,"initial":92},
        {"key":"E.host","type":"int","read":"server","write":"server","min":0,"max":200,"initial":93}
    ]})"));
    auto id = entities.bind(world.create(), "probe", policy);
    CHECK(id != kNoObject);
    std::vector<std::unique_ptr<Client>> clients;
    auto join = [&]() -> Client& {
        auto [a,b] = makeLoopbackPair({});
        server.attach(std::move(a));
        clients.push_back(std::make_unique<Client>(schema, std::move(b)));
        return *clients.back();
    };
    uint64_t now = 1000;
    auto advance = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            now += 20;
            server.poll(now);
            entities.flush();
            server.tick();
            server.broadcast(now);
            for (auto& client : clients) client->poll(now);
        }
    };
    auto& owner = join();
    EcsReplicaCache cache;
    owner.onMessage = [&](uint16_t ch, const Bytes& msg) { CHECK(ch == 47 && cache.receive(msg)); };
    advance(10);
    CHECK(entities.setOwner(id, owner.slot()));
    advance(10);
    CHECK(cache.get(id) && cache.get(id)->payload.size() > 1);
    auto verify = [&](Client& client, int score) {
        const auto& data = client.latest(id,EcsEntities::Fields).s;
        CHECK(client.exists(id) && !data.empty());
        if (data.empty()) return;
        CHECK(data == client.sample(id,EcsEntities::Fields).s);
        CHECK(data == server.get(id,EcsEntities::Fields).s);
        CHECK(Json::parse(data)["B.score"].integer() == score);
        CHECK(data.find("secret") == std::string::npos && data.find("host") == std::string::npos);
    };
    verify(owner,0);
    uint64_t start = server.stats().reliableBytes;
    for (int i = 1; i <= 100; ++i) {
        CHECK(entities.set(id,"B.score",Json::number(int64_t(i))));
        advance(1);
        verify(owner,i);
    }
    auto bytes = server.stats().reliableBytes - start;
    auto& late = join();
    int privatePackets = 0;
    late.onMessage = [&](uint16_t, const Bytes&) { ++privatePackets; };
    advance(10);
    verify(late,100);
    int updates = 0;
    late.onReliableChange = [&](ObjectId o, int f) { if (o == id && f == EcsEntities::Fields) ++updates; };
    server.setVisibleTo(id,late.slot(),false);
    CHECK(entities.set(id,"B.score",Json::number(int64_t(101))));
    advance(1);
    CHECK(updates == 0);
    server.resetVisibility(id,late.slot());
    CHECK(entities.set(id,"B.score",Json::number(int64_t(102))));
    advance(12);
    verify(late,102);
    CHECK(entities.set(id,"B.score",Json::number(int64_t(103))));
    entities.flush(); // two writes before one broadcast must use the previous published baseline
    CHECK(entities.set(id,"B.score",Json::number(int64_t(104))));
    advance(3);
    verify(owner,104);
    verify(late,104);
    CHECK(privatePackets == 0 && !late.stats().dropped && !owner.stats().dropped);
    return bytes;
}

TEST(ecs_projection_delta_traffic_late_join_visibility) {
    auto full = projectionTraffic(false);
    auto delta = projectionTraffic(true);
    std::printf("    ECS fields, 100 edits: full=%llu delta=%llu reliable bytes\n",
                static_cast<unsigned long long>(full), static_cast<unsigned long long>(delta));
    CHECK(delta > 0 && delta * 2 < full);
}
} // namespace rt
