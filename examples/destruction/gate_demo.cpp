// SHATTER demo: a stone gate (two pillars and a lintel) cut into irregular Voronoi pieces by the modeling library
// (fractureDocument, the same cut as MCP destruction_bake), turned into a destruction asset, and hit at the foot of
// one pillar. The blast breaks the pieces it reaches and splits them at runtime into convex shards (D5 cells, D6
// geometry with interior faces), a second blast blows the shards out, the load paths (D3) overload, bonds give way
// and the freed parts fall as debris bodies that spin and collide (deterministic integrator). Frames come from the
// CPU capture backend: every piece is drawn with its exact shape and its debris pose.
//
// usage: aiverse_shatter_gate_demo OUT_DIR [frames=150] [width=960] [height=540]
// The run doubles as a smoke test: it fails if nothing fell.
//
// GPU-TWIN: exempt — demo/tool glue; the SHATTER kernels it drives are twinned.
#include "engine/destruction/Asset.h"
#include "engine/destruction/Shards.h"
#include "engine/render/CameraPng.h"
#include "engine/render/HeadlessModelFrame.h"
#include "engine/render/Model.h"
#include "engine/sim/Simulation.h"
#include <aiverselib/modeling/Modeling.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

using namespace aiverse;
namespace ds = aiverse::destruction;
namespace md = aiverse::modeling;

namespace {
struct Host final {
    std::string name() const { return "shatter-gate-demo"; }
    void setup(Simulation& sim, const Json&, const Json&) { ds::install(sim); }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};

struct Part {
    const char* id;
    ds::ShardVec lo, hi;
    int pieces;
    std::uint64_t seed;
};
// Metres. Pillars 1.4 x 3 x 1, lintel 7 x 1 x 1 on top.
const Part kParts[] = {
    {"pillar_l", {0, 0, -0.5}, {1.4, 3, 0.5}, 12, 11},
    {"pillar_r", {5.6, 0, -0.5}, {7, 3, 0.5}, 12, 12},
    {"lintel", {0, 3, -0.5}, {7, 4, 0.5}, 14, 13},
};

Real metres(double v) { return Real::fromRatio(static_cast<std::int64_t>(std::llround(v * 256)), 256); }

struct Scene {
    ds::Asset asset;
    std::vector<ds::ConvexShape> shapes;  // per asset chunk, authored frame, cut faces marked interior
};

Scene buildScene() {
    // 1. Modeling document: three boxes, each fractured into Voronoi pieces.
    auto doc = md::emptyDocument();
    auto mats = Json::array();
    auto stone = Json::object();
    stone.set("id", Json::string("stone"));
    auto col = Json::array();
    for (double c : {0.62, 0.6, 0.56, 1.0}) col.push(Json::number(c, 3));
    stone.set("color", col);
    mats.push(stone);
    doc.set("materials", mats);
    auto& nodes = doc.member("nodes");
    for (const auto& p : kParts) {
        auto n = Json::object();
        n.set("id", Json::string(p.id));
        n.set("material", Json::string("stone"));
        auto t = Json::array(), size = Json::array();
        for (int a = 0; a < 3; ++a) {
            t.push(Json::number((p.lo[std::size_t(a)] + p.hi[std::size_t(a)]) / 2, 5));
            size.push(Json::number(p.hi[std::size_t(a)] - p.lo[std::size_t(a)], 5));
        }
        n.set("translation", t);
        auto g = Json::object();
        g.set("kind", Json::string("box"));
        g.set("size", size);
        n.set("geometry", g);
        nodes.push(n);
    }
    struct Piece {
        std::string id;
        int part;
    };
    std::vector<Piece> pieces;
    std::vector<std::tuple<std::string, std::string, double>> bonds;
    for (int k = 0; k < 3; ++k) {
        const auto f = md::fractureDocument(doc, kParts[k].id, kParts[k].pieces, kParts[k].seed);
        doc = f["document"];
        for (const auto& p : f["pieces"].items()) pieces.push_back({p.getStr("id"), k});
        for (const auto& b : f["bonds"].items()) bonds.emplace_back(b.getStr("a"), b.getStr("b"), b["area"].toDouble());
    }
    const auto built = md::build(doc);
    const auto& model = *built.model;

    // 2. Exact convex shape of every piece from its world-space mesh, cut faces marked against its part's box.
    Scene scene;
    std::map<std::string, int> index;
    for (const auto& piece : pieces) {
        const int n = model.findNode(piece.id);
        if (n < 0 || model.nodes[std::size_t(n)].mesh < 0) continue;
        std::vector<float> pos;
        std::vector<std::uint32_t> idx;
        const auto& w = model.bindWorld[std::size_t(n)];
        for (const auto& prim : model.meshes[std::size_t(model.nodes[std::size_t(n)].mesh)].primitives)
            for (std::uint32_t j = 0; j < prim.indexCount; ++j) {
                const auto v = w.transformPoint(model.vertices[model.indices[prim.firstIndex + j]].pos);
                idx.push_back(std::uint32_t(pos.size() / 3));
                pos.insert(pos.end(), {v.x, v.y, v.z});
            }
        auto shape = ds::shapeFromMesh(pos, idx);
        if (!shape.valid()) continue;
        ds::markCutFaces(shape, ds::boxShape(kParts[piece.part].lo, kParts[piece.part].hi));
        ds::ShardVec lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
        for (const auto& f : shape.faces)
            for (const auto& p : f.loop)
                for (int a = 0; a < 3; ++a) {
                    lo[std::size_t(a)] = std::min(lo[std::size_t(a)], p[std::size_t(a)]);
                    hi[std::size_t(a)] = std::max(hi[std::size_t(a)], p[std::size_t(a)]);
                }
        ds::AssetChunk c;
        c.id = piece.id;
        c.node = piece.id;
        c.anchored = lo[1] < 1e-3;
        c.health = 200;
        c.mass = std::uint32_t(std::max(1.0, ds::shapeVolume(shape) * 40));
        c.box = {{metres(lo[0]), metres(lo[1]), metres(lo[2])}, {metres(hi[0]), metres(hi[1]), metres(hi[2])}};
        index[piece.id] = int(scene.asset.chunks.size());
        scene.asset.chunks.push_back(c);
        scene.shapes.push_back(std::move(shape));
    }
    // 3. Bonds: modeling's shared cell faces inside a part, plus pillar tops to the lintel bottom by overlap area.
    const double lintelPerM2 = 60;  // mortar joints of the lintel: the span snaps once a pillar goes
    const double pillarPerM2 = 250;
    for (const auto& [a, b, area] : bonds)
        if (index.count(a) && index.count(b))
            scene.asset.bonds.push_back({index[a], index[b], std::max<std::int64_t>(1, std::llround(area * (a.rfind("lintel", 0) == 0 ? lintelPerM2 : pillarPerM2)))});
    const Real top = metres(3);
    for (int i = 0; i < int(scene.asset.chunks.size()); ++i)
        for (int j = 0; j < int(scene.asset.chunks.size()); ++j) {
            const auto &A = scene.asset.chunks[std::size_t(i)].box, &B = scene.asset.chunks[std::size_t(j)].box;
            if (!(A.max.y == top && B.min.y == top && A.min.y < top && B.max.y > top)) continue;
            const double ox = std::min(A.max.x, B.max.x).toDouble() - std::max(A.min.x, B.min.x).toDouble();
            const double oz = std::min(A.max.z, B.max.z).toDouble() - std::max(A.min.z, B.min.z).toDouble();
            if (ox > 0.05 && oz > 0.05) scene.asset.bonds.push_back({i, j, std::max<std::int64_t>(1, std::llround(ox * oz * 30))});
        }
    scene.asset.id = "demo.stone_gate";
    ds::RuntimeFracture rf;
    rf.pieces = 7;
    rf.grid = 12;
    rf.maxLevel = 1;
    rf.minSize = Real::fromRatio(1, 4);
    scene.asset.runtime = rf;
    return scene;
}

std::uint32_t rgb(double r, double g, double b) {
    auto c = [](double v) { return std::uint32_t(std::clamp(v, 0.0, 1.0) * 255 + .5); };
    return c(r) | c(g) << 8 | c(b) << 16 | 0xff000000u;
}

void addTriangles(render::Model& m, const std::vector<render::float3>& p, const std::vector<render::float3>& n,
                  std::uint32_t color) {
    for (std::size_t i = 0; i < p.size(); ++i) {
        render::ModelVertex v;
        v.pos = p[i];
        v.nrm = n[i];
        v.color = color;
        m.indices.push_back(std::uint32_t(m.vertices.size()));
        m.vertices.push_back(v);
    }
}
void addBox(render::Model& m, render::float3 lo, render::float3 hi, std::uint32_t color) {
    const auto shape = ds::boxShape(ds::ShardVec{lo.x, lo.y, lo.z}, ds::ShardVec{hi.x, hi.y, hi.z});
    const auto mesh = ds::shardMesh(shape);
    std::vector<render::float3> p, n;
    for (auto k : mesh.exterior) {
        p.push_back({mesh.positions[k * 3], mesh.positions[k * 3 + 1], mesh.positions[k * 3 + 2]});
        n.push_back({mesh.normals[k * 3], mesh.normals[k * 3 + 1], mesh.normals[k * 3 + 2]});
    }
    addTriangles(m, p, n, color);
}

std::unique_ptr<render::Model> frameModel(const World& w, ds::ShardShapes& shapes) {
    auto m = std::make_unique<render::Model>();
    addBox(*m, {-8, -.3f, -6}, {15, 0, 6}, rgb(.36, .40, .34));  // ground
    w.eachExistingConst<ds::Chunk>([&](Entity e, const ds::Chunk& c) {
        if (!w.alive(e) || c.dormant) return;
        const auto* member = w.tryGetConst<fracture::Member>(e);
        const auto* piece = w.tryGetConst<ds::DebrisPiece>(e);
        if (member && member->broken && !piece) return;  // replaced by its shards, or pulverized
        if (piece && piece->gone) return;
        const auto& shape = shapes.shape(w, e);
        if (!shape.valid()) return;
        const auto pose = ds::chunkPose(w, e);
        auto mesh = ds::shardMesh(shape);
        // Pull every vertex 1.5 cm towards the centre so the cracks between pieces read in the frame.
        double cx = 0, cy = 0, cz = 0;
        const std::size_t nv = mesh.positions.size() / 3;
        for (std::size_t k = 0; k < nv; ++k) {
            cx += mesh.positions[k * 3];
            cy += mesh.positions[k * 3 + 1];
            cz += mesh.positions[k * 3 + 2];
        }
        cx /= double(nv);
        cy /= double(nv);
        cz /= double(nv);
        for (std::size_t k = 0; k < nv; ++k) {
            const double dx = mesh.positions[k * 3] - cx, dy = mesh.positions[k * 3 + 1] - cy, dz = mesh.positions[k * 3 + 2] - cz;
            const double len = std::sqrt(dx * dx + dy * dy + dz * dz), f = len > 0.03 ? (len - 0.015) / len : 0.5;
            mesh.positions[k * 3] = float(cx + dx * f);
            mesh.positions[k * 3 + 1] = float(cy + dy * f);
            mesh.positions[k * 3 + 2] = float(cz + dz * f);
        }
        const double tint = double(e.index * 2654435761u % 97) / 97 * .08;
        const std::uint32_t outside = rgb(.58 + tint, .56 + tint, .52 + tint), inside = rgb(.80, .74, .62);
        for (int pass = 0; pass < 2; ++pass) {
            const auto& tri = pass ? mesh.interior : mesh.exterior;
            std::vector<render::float3> p, n;
            for (auto k : tri) {
                const auto q = pose.apply({mesh.positions[k * 3], mesh.positions[k * 3 + 1], mesh.positions[k * 3 + 2]});
                const auto r = pose.rotate({mesh.normals[k * 3], mesh.normals[k * 3 + 1], mesh.normals[k * 3 + 2]});
                p.push_back({float(q[0]), float(q[1]), float(q[2])});
                n.push_back({float(r[0]), float(r[1]), float(r[2])});
            }
            addTriangles(*m, p, n, pass ? inside : outside);
        }
    });
    render::MeshDef mesh;
    render::Primitive prim;
    prim.indexCount = std::uint32_t(m->indices.size());
    prim.vertexCount = std::uint32_t(m->vertices.size());
    mesh.primitives.push_back(prim);
    m->meshes.push_back(mesh);
    render::Node node;
    node.mesh = 0;
    m->nodes.push_back(node);
    m->finalize();
    m->boundsMin = {-.3f, -.3f, -1.4f};  // fixed framing for every frame
    m->boundsMax = {7.3f, 4.1f, 1.4f};
    return m;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: aiverse_shatter_gate_demo OUT_DIR [frames] [width] [height]\n");
        return 2;
    }
    const std::filesystem::path out = argv[1];
    const int frames = argc > 2 ? std::atoi(argv[2]) : 150, width = argc > 3 ? std::atoi(argv[3]) : 960,
              height = argc > 4 ? std::atoi(argv[4]) : 540;
    const bool draw = width > 0 && height > 0;
    if (draw) std::filesystem::create_directories(out);
    const auto scene = buildScene();
    auto sim = std::make_unique<Simulation>(SimConfig{1, 30, 0, false}, std::make_unique<Host>());
    sim->setup(Json::object(), Json::object());
    auto& w = sim->world();
    w.get<ds::DebrisSettings>(ds::root(w)).tickRate = 30;
    std::vector<Entity> chunks;
    if (!ds::instantiate(w, scene.asset, {}, ds::DebrisMode::Gameplay, &chunks).valid()) {
        std::fprintf(stderr, "gate does not fit the budgets\n");
        return 1;
    }
    ds::ShardShapes shapes;
    std::map<std::uint64_t, std::size_t> authored;
    for (std::size_t i = 0; i < chunks.size(); ++i) authored[chunks[i].packed()] = i;
    shapes.authored = [&](const World&, Entity e) -> std::optional<ds::ConvexShape> {
        const auto it = authored.find(e.packed());
        if (it == authored.end()) return std::nullopt;
        return scene.shapes[it->second];
    };
    constexpr int kHitTick = 10;
    const Vec3 kBlast{metres(6.3), metres(0.6), metres(-0.9)};  // in front of the right pillar's foot
    for (int f = 0; f < frames; ++f) {
        if (f == kHitTick && !ds::applyAreaDamage(w, {1, kBlast, metres(1.3), 600})) {
            std::fprintf(stderr, "blast rejected\n");
            return 1;
        }
        // A second blast a few ticks later finds the shards of the first one and blows them out.
        if (f == kHitTick + 4 && !ds::applyAreaDamage(w, {2, kBlast, metres(1.0), 400})) return 1;
        sim->step();
        if (!draw) continue;
        const auto model = frameModel(w, shapes);
        const auto pixels = render::renderHeadlessModelFrame(*model, "cpu", width, height, .5f, .2f);
        char name[32];
        std::snprintf(name, sizeof name, "frame_%03d.png", f);
        if (!render::cameraWritePngRgba8((out / name).string(), width, height, pixels)) return 1;
    }
    const auto st = ds::stats(w);
    std::size_t split = 0, standing = 0;
    w.eachExistingConst<ds::SplitPiece>([&](Entity e, const ds::SplitPiece&) { split += w.alive(e); });
    w.eachExistingConst<ds::Chunk>([&](Entity e, const ds::Chunk& c) {
        const auto* m = w.tryGetConst<fracture::Member>(e);
        standing += w.alive(e) && !c.dormant && m && !m->broken && !m->detached;
    });
    std::printf("chunks %zu standing %zu ticks %u split %zu debris %u resting %u active %u checksum %llu\n", chunks.size(),
                standing, unsigned(sim->tick()), split, unsigned(st.debrisBodies), unsigned(st.restingBodies), unsigned(st.active),
                static_cast<unsigned long long>(sim->checksum()));
    if (frames > kHitTick + 30 && (st.debrisBodies < 1 || !split)) {
        std::fprintf(stderr, "expected runtime shards and falling debris\n");
        return 1;
    }
    return 0;
}
