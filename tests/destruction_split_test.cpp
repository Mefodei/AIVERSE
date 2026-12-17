// SHATTER D5: runtime Voronoi split (CPU reference of the GPU twin) and split pieces in the tick.
#include "engine/destruction/Preview.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <memory>
#include <numeric>

using namespace aiverse;
namespace ds = aiverse::destruction;
namespace fr = aiverse::fracture;

static void reference() {
    ds::SplitInput in;
    in.grid = 8;
    in.weight = {256, 64, 128};
    in.sites = ds::splitSites(42, in.grid, 5);
    AIVERSE_TEST_CHECK(ds::validSplitInput(in));
    AIVERSE_TEST_CHECK(in.sites == ds::splitSites(42, in.grid, 5) && in.sites != ds::splitSites(43, in.grid, 5));
    const auto r = ds::splitReference(in);
    AIVERSE_TEST_CHECK(r.labels.size() == 512 && r.cells.size() == 5 * ds::kSplitCellWords && r.contacts.size() == 25);
    std::uint32_t total = 0;
    for (std::uint32_t s = 0; s < 5; ++s) {
        const auto* c = &r.cells[s * ds::kSplitCellWords];
        total += c[0];
        if (c[0]) AIVERSE_TEST_CHECK(c[1] <= c[4] && c[2] <= c[5] && c[3] <= c[6] && c[4] < 8);
        else AIVERSE_TEST_CHECK(c[1] == 0xffffffffu && c[4] == 0);
    }
    AIVERSE_TEST_CHECK(total == 512);
    for (std::uint32_t k = 0; k < 8; ++k)
        for (std::uint32_t j = 0; j < 8; ++j)
            for (std::uint32_t i = 0; i < 8; ++i) AIVERSE_TEST_CHECK(r.labels[(k * 8 + j) * 8 + i] == ds::splitNearest(in, i, j, k));
    // Contacts: only a < b, and the faces between different labels add up to the count of differing neighbour pairs.
    std::uint32_t faces = 0, expected = 0;
    for (std::uint32_t a = 0; a < 5; ++a)
        for (std::uint32_t b = 0; b < 5; ++b) {
            if (b <= a) AIVERSE_TEST_CHECK(r.contacts[a * 5 + b] == 0);
            faces += r.contacts[a * 5 + b];
        }
    for (std::uint32_t k = 0; k < 8; ++k)
        for (std::uint32_t j = 0; j < 8; ++j)
            for (std::uint32_t i = 0; i < 8; ++i) {
                const auto l = r.labels[(k * 8 + j) * 8 + i];
                if (i + 1 < 8 && r.labels[(k * 8 + j) * 8 + i + 1] != l) ++expected;
                if (j + 1 < 8 && r.labels[(k * 8 + j + 1) * 8 + i] != l) ++expected;
                if (k + 1 < 8 && r.labels[((k + 1) * 8 + j) * 8 + i] != l) ++expected;
            }
    AIVERSE_TEST_CHECK(faces == expected && faces > 0);
    // Two sites on either side of the middle split a 1D-like box in half; ties go to the lower index.
    ds::SplitInput two;
    two.grid = 4;
    two.sites = {{{32, 64, 64, 0}}, {{96, 64, 64, 0}}};
    const auto h = ds::splitReference(two);
    AIVERSE_TEST_CHECK(h.cells[0] == 32 && h.cells[ds::kSplitCellWords] == 32 && h.contacts[1] == 16);
    ds::SplitInput tie = two;
    tie.sites[1] = tie.sites[0];
    AIVERSE_TEST_CHECK(ds::splitReference(tie).cells[0] == 64);
    // Focus pulls half of the sites near the hit.
    const std::array<std::int32_t, 3> focus{10, 10, 10};
    const auto focused = ds::splitSites(7, 8, 8, &focus, 4);
    for (int n = 0; n < 4; ++n)
        for (int a = 0; a < 3; ++a) AIVERSE_TEST_CHECK(focused[n][a] >= 6 && focused[n][a] <= 14);
    // Invalid inputs.
    auto bad = in;
    bad.grid = 33;
    AIVERSE_TEST_CHECK(!ds::validSplitInput(bad));
    bad = in;
    bad.sites.resize(1);
    AIVERSE_TEST_CHECK(!ds::validSplitInput(bad));
    bad = in;
    bad.sites[0][0] = 8 * 32;
    AIVERSE_TEST_CHECK(!ds::validSplitInput(bad));
    bad = in;
    bad.weight[1] = 0;
    AIVERSE_TEST_CHECK(!ds::validSplitInput(bad));
}

static world::Bounds box(int x0, int y0, int x1, int y1) {
    return {{Real::fromInt(x0), Real::fromInt(y0), Real{}}, {Real::fromInt(x1), Real::fromInt(y1), Real::fromRatio(1, 2)}};
}
// A wall on an anchored footing. The wall splits at runtime when it breaks; its pieces keep standing through the bonds
// they inherit from the wall (bottom pieces to the footing) and the bonds between them.
struct SplitHost final {
    Entity footing = kNullEntity, wall = kNullEntity, pebble = kNullEntity;
    std::uint16_t maxLevel = 2;
    std::string name() const { return "destruction-split-host"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        ds::install(sim);
        auto& w = sim.world();
        const Entity t = ds::createDestructible(w);
        ds::RuntimeFracture f;
        f.pieces = 6;
        f.grid = 12;
        f.maxLevel = maxLevel;
        f.bondPerFace = 50;
        w.add<ds::RuntimeFracture>(t, f);
        footing = ds::addChunk(w, t, {kNullEntity, 1000, 0, true, box(0, 0, 4, 1), 10});
        wall = ds::addChunk(w, t, {kNullEntity, 100, 0, false, box(0, 1, 4, 3), 60});
        ds::addBond(w, footing, wall, 1000);
        // Too small to split (largest extent below minSize 0.25 m).
        pebble = ds::addChunk(w, t, {kNullEntity, 10, 0, true, {{Real::fromInt(10), Real{}, Real{}}, {Real::fromInt(10) + Real::fromRatio(1, 8), Real::fromRatio(1, 8), Real::fromRatio(1, 8)}}, 1});
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};
static std::unique_ptr<Simulation> make(std::uint16_t maxLevel = 2) {
    auto host = std::make_unique<SplitHost>();
    host->maxLevel = maxLevel;
    auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, true}, std::move(host));
    sim->setup(Json::object(), Json::object());
    return sim;
}
static std::vector<Entity> piecesOf(const World& w, Entity parent) {
    std::vector<Entity> out;
    w.eachExistingConst<ds::SplitPiece>([&](Entity e, const ds::SplitPiece& p) {
        if (w.alive(e) && p.parent == parent) out.push_back(e);
    });
    std::sort(out.begin(), out.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
    return out;
}

static void ticks() {
    auto sim = make();
    auto& h = sim->module().as<SplitHost>();
    auto& w = sim->world();
    AIVERSE_TEST_CHECK(ds::applyDamage(w, {1, h.wall, 500}));
    AIVERSE_TEST_CHECK(ds::applyDamage(w, {2, h.pebble, 500}));
    sim->step();
    AIVERSE_TEST_CHECK(w.tryGetConst<fr::Member>(h.wall)->broken && w.has<ds::SplitRecord>(h.wall));
    const auto pieces = piecesOf(w, h.wall);
    AIVERSE_TEST_CHECK(pieces.size() >= 2 && pieces.size() <= 6);
    std::uint64_t mass = 0;
    bool touchesFooting = false;
    for (const Entity p : pieces) {
        const auto* c = w.tryGetConst<ds::Chunk>(p);
        const auto* m = w.tryGetConst<fr::Member>(p);
        AIVERSE_TEST_CHECK(c && m && c->parent == h.wall && c->level == 1 && !c->dormant && !m->detached && c->health > 0);
        AIVERSE_TEST_CHECK(c->box.min.x >= Real{} && c->box.max.x <= Real::fromInt(4) && c->box.min.y >= Real::fromInt(1) &&
                           c->box.max.y <= Real::fromInt(3));
        mass += c->mass;
        touchesFooting = touchesFooting || c->box.min.y == Real::fromInt(1);
    }
    AIVERSE_TEST_CHECK(touchesFooting && mass >= 54 && mass <= 60);  // floor of the volume shares
    // The pebble had no room to split: it broke and fell away as a whole.
    AIVERSE_TEST_CHECK(piecesOf(w, h.pebble).empty() && !w.has<ds::SplitRecord>(h.pebble));
    // The footing is untouched; the dirty region covers the wall.
    AIVERSE_TEST_CHECK(!w.tryGetConst<fr::Member>(h.footing)->detached && ds::dirtyRegion(w).has_value());

    // Same inputs, same pieces; a save after the split restores them and continues bit for bit.
    auto twin = make();
    AIVERSE_TEST_CHECK(ds::applyDamage(twin->world(), {1, twin->module().as<SplitHost>().wall, 500}));
    AIVERSE_TEST_CHECK(ds::applyDamage(twin->world(), {2, twin->module().as<SplitHost>().pebble, 500}));
    twin->step();
    AIVERSE_TEST_CHECK(sim->checksum() == twin->checksum());
    const std::string saved = sim->serialize();
    auto copy = make();
    std::string why;
    AIVERSE_TEST_CHECK(copy->deserialize(saved, &why));
    // Break a piece: level 1 < maxLevel 2, so it splits again into level 2 pieces.
    for (auto* x : {sim.get(), copy.get()}) AIVERSE_TEST_CHECK(ds::applyDamage(x->world(), {3, pieces.back(), 500}));
    sim->step();
    copy->step();
    AIVERSE_TEST_CHECK(sim->checksum() == copy->checksum());
    const auto second = piecesOf(w, pieces.back());
    AIVERSE_TEST_CHECK(second.size() >= 2);
    for (const Entity p : second) AIVERSE_TEST_CHECK(w.tryGetConst<ds::Chunk>(p)->level == 2);
    for (int t = 0; t < 20; ++t) {
        sim->step();
        copy->step();
    }
    AIVERSE_TEST_CHECK(sim->checksum() == copy->checksum());

    // maxLevel 1: the wall still splits (level 0), its pieces do not.
    auto shallow = make(1);
    auto& sw = shallow->world();
    const Entity wall = shallow->module().as<SplitHost>().wall;
    AIVERSE_TEST_CHECK(ds::applyDamage(sw, {1, wall, 500}));
    shallow->step();
    const auto first = piecesOf(sw, wall);
    AIVERSE_TEST_CHECK(first.size() >= 2);
    AIVERSE_TEST_CHECK(ds::applyDamage(sw, {2, first.front(), 500}));
    shallow->step();
    AIVERSE_TEST_CHECK(piecesOf(sw, first.front()).empty() && sw.tryGetConst<fr::Member>(first.front())->broken);

    // Without RuntimeFracture nothing splits (the D1 behaviour).
    auto plain = make();
    auto& pw = plain->world();
    const Entity pwall = plain->module().as<SplitHost>().wall;
    pw.remove<ds::RuntimeFracture>(pw.tryGetConst<ds::Chunk>(pwall)->owner);
    AIVERSE_TEST_CHECK(ds::applyDamage(pw, {1, pwall, 500}));
    plain->step();
    AIVERSE_TEST_CHECK(piecesOf(pw, pwall).empty());
}

// Runtime fracture at the hit point: a blast that breaks the wall gives the split its focus (saved in SplitRecord), so
// the pieces near the impact come out smaller than the far ones; a direct hit splits uniformly.
static void focused() {
    auto sim = make();
    auto& w = sim->world();
    const Entity wall = sim->module().as<SplitHost>().wall;
    const Vec3 at{Real::fromRatio(3, 10), Real::fromRatio(13, 10), Real::fromRatio(1, 4)};
    AIVERSE_TEST_CHECK(ds::applyAreaDamage(w, {1, at, Real::fromRatio(6, 10), 500}));
    sim->step();
    const auto* r = w.tryGetConst<ds::SplitRecord>(wall);
    AIVERSE_TEST_CHECK(r && r->focusRadius > 0 && r->focus[0] < std::int32_t(r->grid) * 32 / 4);  // site units: grid * 32 per box
    double nearVol = 0, farVol = 0;
    int nearCount = 0, farCount = 0;
    for (const Entity p : piecesOf(w, wall)) {
        const auto& b = w.tryGetConst<ds::Chunk>(p)->box;
        const double cx = (b.min.x + b.max.x).toDouble() / 2, cy = (b.min.y + b.max.y).toDouble() / 2;
        const double v = (b.max.x - b.min.x).toDouble() * (b.max.y - b.min.y).toDouble();
        if ((cx - 0.3) * (cx - 0.3) + (cy - 1.3) * (cy - 1.3) < 1.0) nearVol += v, ++nearCount;
        else farVol += v, ++farCount;
    }
    AIVERSE_TEST_CHECK(nearCount >= 2 && farCount >= 1 && nearVol / nearCount < farVol / farCount);
    // The focus is simulation state: a save restores it and the twin run matches.
    auto copy = make();
    std::string why;
    AIVERSE_TEST_CHECK(copy->deserialize(sim->serialize(), &why));
    const auto* rc = copy->world().tryGetConst<ds::SplitRecord>(wall);
    AIVERSE_TEST_CHECK(rc && rc->focus == r->focus && rc->focusRadius == r->focusRadius);
    // A direct hit has no point: uniform sites.
    auto plain = make();
    const Entity pw = plain->module().as<SplitHost>().wall;
    AIVERSE_TEST_CHECK(ds::applyDamage(plain->world(), {1, pw, 500}));
    plain->step();
    AIVERSE_TEST_CHECK(plain->world().tryGetConst<ds::SplitRecord>(pw)->focusRadius == 0);
}

// D8: runtimeFracture in the asset format, instantiate and the headless preview.
static void assetAndPreview() {
    const char* text = R"({"format":"aiverse.destruction","version":1,"id":"wall",
        "chunks":[{"id":"base","anchored":true,"health":1000,"box":[0,0,0,4,1,0.5]},
                  {"id":"wall","health":100,"mass":60,"box":[0,1,0,4,3,0.5]}],
        "bonds":[{"a":0,"b":1,"strength":1000}],
        "runtimeFracture":{"pieces":6,"grid":12,"maxLevel":2,"minSize":0.25,"bondPerFace":50}})";
    ds::Asset a;
    std::string why;
    AIVERSE_TEST_CHECK(ds::parseAsset(Json::parse(text), a, &why) && a.runtime && a.runtime->pieces == 6);
    ds::Asset back;
    AIVERSE_TEST_CHECK(ds::parseAsset(ds::assetJson(a), back) && back.runtime && back.runtime->grid == 12 &&
                       back.runtime->minSize == a.runtime->minSize && back.runtime->bondPerFace == 50);
    auto bad = Json::parse(text);
    auto rf = bad["runtimeFracture"];
    rf.set("pieces", Json::number(std::int64_t{40}));
    bad.set("runtimeFracture", rf);
    AIVERSE_TEST_CHECK(!ds::parseAsset(bad, back, &why) && why.find("pieces") != std::string::npos);
    const auto info = ds::inspectAsset(a);
    AIVERSE_TEST_CHECK(info.getInt("chunks") == 2 && info.getInt("anchoredChunks") == 1 && info.getBool("runtimeFracture"));
    ds::PreviewShot shot;
    shot.chunk = "wall";
    shot.amount = 500;
    const auto r1 = ds::previewAsset(a, {shot}, 30), r2 = ds::previewAsset(a, {shot}, 30);
    AIVERSE_TEST_CHECK(r1.getStr("checksum") == r2.getStr("checksum") && r1.getInt("splitPieces") >= 2);
    AIVERSE_TEST_CHECK(r1["chunks"][1].getStr("state") == "broken" && r1["chunks"][0].getStr("state") == "standing");
    bool threw = false;
    try {
        ds::previewAsset(a, {}, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    AIVERSE_TEST_CHECK(threw);
    // World settings through JSON (MCP destruction_preview "settings"): applied, range-checked, unknown keys refused.
    const Json settings = Json::parse(R"({"sharedLoad": true, "bendingLoad": true, "debris": {"brittle": true, "splitOnImpact": 3, "scatter": 0.5,
                                          "tumble": 128, "topple": 1024, "maxBodies": 900}})");
    const auto r3 = ds::previewAsset(a, {shot}, 30, ds::DebrisMode::Gameplay, settings);
    AIVERSE_TEST_CHECK(r3.getStr("checksum") != r1.getStr("checksum"));
    {
        auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, false}, std::make_unique<ds::preview_detail::Host>());
        sim->setup(Json::object(), Json::object());
        auto& w = sim->world();
        AIVERSE_TEST_CHECK(ds::applySettingsJson(w, settings, &why));
        const auto& d = *w.tryGetConst<ds::DebrisSettings>(ds::root(w));
        AIVERSE_TEST_CHECK(w.tryGetConst<ds::Settings>(ds::root(w))->sharedLoad && w.tryGetConst<ds::Settings>(ds::root(w))->bendingLoad && d.brittle && d.maxBodies == 900 &&
                           d.splitOnImpact == Real::fromInt(3) && d.scatter == Real::fromRatio(1, 2) && d.topple == 1024);
        AIVERSE_TEST_CHECK(!ds::applySettingsJson(w, Json::parse(R"({"debris": {"tumble": 9999}})"), &why) &&
                           why.find("tumble") != std::string::npos);
        AIVERSE_TEST_CHECK(!ds::applySettingsJson(w, Json::parse(R"({"gravity": 1})"), &why) && why.find("gravity") != std::string::npos);
        AIVERSE_TEST_CHECK(w.tryGetConst<ds::DebrisSettings>(ds::root(w))->tumble != 9999);  // refused: nothing changed
    }
    threw = false;
    try {
        ds::previewAsset(a, {shot}, 30, ds::DebrisMode::Gameplay, Json::parse(R"({"debris": {"splitOnImpact": -1}})"));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    AIVERSE_TEST_CHECK(threw);
}

int main() {
    reference();
    ticks();
    focused();
    assetAndPreview();
    std::cout << "PASS SHATTER D5: Voronoi split reference, seeded sites, split pieces in the tick, focus at the hit point, inherited bonds, levels, save; D8 asset field + preview\n";
    return 0;
}
