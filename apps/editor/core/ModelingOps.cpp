#include "ModelingOps.h"
#include "ModelingPackOps.h"
#include "BrandingOps.h"
#include "PrismaOps.h"
#include "StudioPlugin.h"
#include "engine/fx/SpectraParticleVolumeTexture.h"
#include "engine/render/BspVisibility.h"
#include <aiverselib/modeling/Modeling.h>
#include <aiverselib/modeling/SculptDocument.h>
#include <aiverselib/modeling/Inspector.h>
#include <aiverselib/modeling/Joints.h>
#include <aiverselib/modeling/Outline.h>
#include "engine/destruction/Preview.h"
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <set>
#include <chrono>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX // windows.h must not define min/max macros (std::min below)
#endif
#include <windows.h>
#endif
namespace aiverse::editor {
namespace {
namespace fs = std::filesystem;
using modeling::require;
struct Job {
    std::string id;
    int64_t revision = 0;
    std::shared_ptr<std::atomic<bool>> cancel;
    std::future<Json> result;
    Json finished;
};
struct Service {
    modeling::GeometryCache cache;
    std::mutex mutex;
    std::vector<Job> jobs;
    uint64_t serial = 0;
    ~Service() {
        for (auto &j : jobs)
            j.cancel->store(true);
    }
};
fs::path path(const Workspace &ws, const std::string &name) {
    require(!ws.project.dir.empty(), "open a project first");
    require(!name.empty() && name.size() <= 64 &&
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") ==
                    std::string::npos,
            "name must contain 1..64 letters, digits, _ or -");
    auto root = fs::weakly_canonical(ws.project.dir);
    modeling::setModelingProjectRoot(root.string());   // project fonts / SVG files of text and logo geometry
    auto p = fs::weakly_canonical(root / "models" / "source" / (name + ".model.json"));
    auto rel = p.lexically_relative(root);
    require(!rel.empty() && *rel.begin() != "..", "model path escapes project");
    return p;
}
Json read(const fs::path &p) {
    require(fs::is_regular_file(p), "model document not found");
    require(fs::file_size(p) <= 40 * 1024 * 1024, "model history exceeds 40 MiB");
    auto state = Json::parseFile(p.string());
    require(state["document"].isObject() && state["revision"].isNumber(), "invalid authoring state");
    return state;
}
void atomicWrite(const fs::path &p, const std::string &bytes) {
    fs::create_directories(p.parent_path());
    auto tmp = p;
    tmp += ".writing";
    require(!fs::exists(tmp) && !fs::is_symlink(tmp), "temporary output exists; resolve interrupted write first");
    try {
        std::ofstream f(tmp, std::ios::binary);
        f.write(bytes.data(), std::streamsize(bytes.size()));
        f.close();
        require(bool(f), "failed to write asset");
#if defined(_WIN32)
        require(MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0,
                "failed to replace asset");
#else
        fs::rename(tmp, p);
#endif
    } catch (...) {
        std::error_code ec;
        fs::remove(tmp, ec);
        throw;
    }
}
struct Lock {
    fs::path p;
    explicit Lock(const fs::path &target) : p(target.string() + ".lock") {
        fs::create_directories(target.parent_path());
        require(fs::create_directory(p), "asset is busy; retry after the current operation");
    }
    ~Lock() {
        std::error_code ec;
        fs::remove(p, ec);
    }
};
void revision(const Json &state, const Json &p) {
    require(p["expectedRevision"].isNumber() && p["expectedRevision"].integer(-1) == state.getInt("revision"),
            "revision conflict: get the asset and retry with expectedRevision");
}
Json response(const Json &state) {
    auto r = Json::object();
    r.set("revision", state["revision"]);
    r.set("document", state["document"]);
    r.set("ok", Json::fromBool(true));
    return r;
}
Json commit(const fs::path &p, Json state, const Json &doc) {
    modeling::build(doc);
    state.member("undo").push(state["document"]);
    while (state["undo"].size() > 32)
        state.member("undo").eraseAt(0);
    state.set("redo", Json::array());
    state.set("document", doc);
    state.set("revision", Json::number(state.getInt("revision") + 1));
    while (state.dump(-1).size() > 32 * 1024 * 1024 && state["undo"].size())
        state.member("undo").eraseAt(0);
    atomicWrite(p, state.dump(2));
    return response(state);
}
std::string output(const Workspace &ws, const std::string &name) {
    auto source = path(ws, name);
    auto root = fs::weakly_canonical(ws.project.dir);
    auto dest = fs::weakly_canonical(source.parent_path().parent_path() / (name + ".glb"));
    auto rel = dest.lexically_relative(root);
    require(!rel.empty() && *rel.begin() != "..", "export path escapes project");
    return dest.string();
}
} // namespace
void registerModelingOps(Workspace &ws) {
    registerPhotoFoliageOps(ws);
    registerStudioPlugins(ws);
    registerModelingGeneratorOps(ws);
    registerModelingPackOps(ws);   // asset packs for the package catalog
    auto service = std::make_shared<Service>();
    auto schema = Json::parse(
        R"({"type":"object","properties":{"name":{"type":"string"},"expectedRevision":{"type":"integer"},"document":{"type":"object"},"commands":{"type":"array"},"preset":{"type":"string","enum":["empty","robot"]},"clip":{"type":"string"},"time":{"type":"number"},"fps":{"type":"integer"},"duration":{"type":"number"},"graph":{"type":"object"},"parameters":{"type":"object"},"type":{"type":"string"},"async":{"type":"boolean"},"jobId":{"type":"string"},"yaw":{"type":"number"},"pitch":{"type":"number"},"wireframe":{"type":"boolean"},"skeleton":{"type":"boolean"},"node":{"type":"string"},"skin":{"type":"string"},"prefix":{"type":"string"},"translation":{"type":"array"},"tracks":{"type":"array"},"target":{"type":"string"},"cell":{"type":"number"},"replaceView":{"type":"boolean"},"tab":{"type":"string","enum":["clips","graph"]},"useGraph":{"type":"boolean"},"graphAsset":{"type":"string"},"expectedGraph":{"type":"object"},"source":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"},"dx":{"type":"number"},"dy":{"type":"number"},"mode":{"type":"string"},"motion":{"type":"string","enum":["static","dynamic","kinematic"]},"pieces":{"type":"integer"},"seed":{"type":"integer"},"origin":{"type":"array"},"values":{"type":"object"},"joint":{"type":["object","null"]},"keys":{"type":"object"},"interpolation":{"type":"string","enum":["linear","step"]},"save":{"type":"boolean"},"clamp":{"type":"boolean"},"root":{"type":"string","enum":["static","dynamic","kinematic"]},"samples":{"type":"integer"},"from":{"type":"number"},"to":{"type":"number"},"tolerance":{"type":"number"},"spacing":{"type":"number"},"against":{"type":"array"},"density":{"type":"number"}}})");
    auto add = [&](const char *name, const char *description, Workspace::OpFn fn) {
        ws.registerOp({name, description, schema, std::move(fn)});
    };
    add("modeling_inspector_preview",
        "Inspect document or saved name at clip/time. Returns dimensions, anchored marks, shell styles, "
        "posed triangles and cut contours/caps. Save document.inspector with modeling_edit.",
        [&ws,service](const Json& p) {
            auto doc=p["document"];
            if (doc.isNull()) doc=read(path(ws,p.getStr("name")))["document"];
            auto settings=doc["inspector"];
            doc.erase("inspector");
            auto built=modeling::build(doc,nullptr,&service->cache);
            return modeling::inspectModel(*built.model,settings,p);
        });
    add("model_info",
        "Inspect a type model without requiring a visible Models window; lists nodes, clips, materials and loader "
        "warnings.",
        [&ws](const Json &p) {
            auto type = p.getStr("type");
            auto model = ws.project.rulesJson["types"][type]["view"].getStr("model");
            require(!model.empty(), "type has no model file");
            auto root = fs::weakly_canonical(ws.project.dir);
            std::vector<std::string> warnings;
            auto m = render::loadModel(
                model,
                [&](const std::string &relative, std::string &bytes) {
                    auto file = fs::weakly_canonical(root / relative);
                    auto rel = file.lexically_relative(root);
                    if (rel.empty() || *rel.begin() == ".." || !fs::is_regular_file(file) ||
                        fs::file_size(file) > 128 * 1024 * 1024)
                        return false;
                    std::ifstream f(file, std::ios::binary);
                    bytes.assign(std::istreambuf_iterator<char>(f), {});
                    return bool(f) || f.eof();
                },
                &warnings);
            auto r = Json::object(), nodes = Json::array(), clips = Json::array(), materials = Json::array(),
                 notes = Json::array();
            for (auto &n : m->nodes)
                nodes.push(Json::string(n.name));
            for (auto &c : m->clips) {
                auto j = Json::object();
                j.set("name", Json::string(c.name));
                j.set("duration", Json::number(double(c.duration), 6));
                clips.push(j);
            }
            for (auto &mt : m->materials)
                materials.push(Json::string(mt.name));
            for (auto &w : warnings)
                notes.push(Json::string(w));
            r.set("nodes", nodes);
            r.set("clips", clips);
            r.set("materials", materials);
            r.set("warnings", notes);
            if (const auto& bsp=m->bspVisibility) {
                std::set<int> pages;
                size_t illuminated=0;
                for (int page:bsp->lightmapImages)if(page>=0){pages.insert(page);++illuminated;}
                auto info=Json::object();
                info.set("surfaces",Json::number(int64_t(bsp->lightmapImages.size())));
                info.set("lightmappedSurfaces",Json::number(int64_t(illuminated)));
                info.set("lightmapPages",Json::number(int64_t(pages.size())));
                info.set("visibilityClusters",Json::number(int64_t(bsp->rowBytes?bsp->rows.size()/bsp->rowBytes:0)));
                r.set("bsp",std::move(info));
            }
            r.set("path", Json::string(model));
            return r;
        });
    add("modeling_volume_texture_import",
        "Read a project SPVT density texture frame as a portable volumeCsg densityTexture node.",
        [&ws](const Json& p) {
            const fs::path requested(p.getStr("path"));
            require(!ws.project.dir.empty() && !requested.empty() && requested.is_relative() &&
                requested.extension()==".spvt","expected a project-relative .spvt file");
            const auto root=fs::canonical(ws.project.dir);
            const auto file=fs::canonical(root/requested);
            const auto relative=file.lexically_relative(root);
            require(!relative.empty() && *relative.begin()!=".." && fs::is_regular_file(file),
                    "density texture outside project");
            const auto size=fs::file_size(file);
            require(size<=spectra::kParticleVolumeTextureMaxBytes,"SPVT size exceeds limit");
            std::string bytes(size, char{});
            std::ifstream stream(file,std::ios::binary);
            require(bool(stream.read(bytes.data(),std::streamsize(size))),"could not read density texture");
            spectra::ParticleVolumeTexture texture;
            std::string error;
            const bool decoded=spectra::decodeParticleVolumeTexture(bytes,texture,error);
            require(decoded,error);
            const double requestedFrame=p.has("frame")?p["frame"].toDouble(-1):0;
            require(std::isfinite(requestedFrame) && requestedFrame==std::floor(requestedFrame) &&
                    requestedFrame>=0 && requestedFrame<texture.frames,"invalid SPVT frame");
            const size_t n=texture.dimension, count=n*n*n, start=size_t(requestedFrame)*count;
            Json texels=Json::array();
            texels.itemsMut().reserve(count);
            for(size_t i=0;i<count;++i) texels.push(Json::number(int64_t(texture.density[start+i])));
            auto field=Json::object();
            field.set("op",Json::string("densityTexture"));
            field.set("dimension",Json::number(int64_t(n)));
            field.set("texels",std::move(texels));
            return field;
        });
    add("modeling_catalog", "Authoring operation catalog, format limits and exact algorithm coverage.",
        [](const Json &) { return modeling::catalog(); });
    add("modeling_list", "List project model source assets.", [&ws](const Json &) {
        auto dir = path(ws, "placeholder").parent_path();
        auto a = Json::array();
        std::vector<std::string> names;
        if (fs::exists(dir))
            for (auto &e : fs::directory_iterator(dir)) {
                auto n = e.path().filename().string();
                if (n.ends_with(".model.json"))
                    names.push_back(n.substr(0, n.size() - 11));
            }
        std::sort(names.begin(), names.end());
        for (auto &n : names)
            a.push(Json::string(n));
        auto r = Json::object();
        r.set("models", a);
        return r;
    });
    add("modeling_create",
        "Create a versioned model source; preset empty or robot, or explicit document. Refuses overwrite.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            require(!fs::exists(file), "model already exists");
            require(p.getStr("preset", "empty") == "empty" || p.getStr("preset") == "robot", "unknown preset");
            auto doc = p.has("document")               ? p["document"]
                       : p.getStr("preset") == "robot" ? modeling::robotDocument()
                                                       : modeling::emptyDocument();
            modeling::build(doc);
            auto state = Json::object();
            state.set("revision", Json::number(int64_t(1)));
            state.set("document", doc);
            state.set("undo", Json::array());
            state.set("redo", Json::array());
            atomicWrite(file, state.dump(2));
            return response(state);
        });
    add("modeling_get", "Read model source and current revision.",
        [&ws](const Json &p) { return response(read(path(ws, p.getStr("name")))); });
    auto edit = [&ws](const Json &p) {
        auto file = path(ws, p.getStr("name"));
        Lock lock(file);
        auto state = read(file);
        revision(state, p);
        auto doc = modeling::edit(state["document"], p["commands"]);
        return commit(file, state, doc);
    };
    add("modeling_edit",
        "Atomically apply commands; requires expectedRevision. put/remove nodes/materials/clips/skins, parameters, "
        "graph or replace.",
        edit);
    add("rig_edit",
        "Edit skeleton nodes, skins, vertex influences and graph rig units through the shared authoring transaction.",
        edit);
    add("animation_edit", "Edit clip channels and keys through the shared authoring transaction.", edit);
    for (auto name : {"rig_get", "animation_get", "modeling_graph_get"})
        add(name, "Read the shared authoring document with rig, clips, graph and revision.",
            [&ws](const Json &p) { return response(read(path(ws, p.getStr("name")))); });
    for (auto name : {"modeling_undo", "modeling_redo"})
        add(name, "Undo/redo an asset edit. Requires expectedRevision; revisions always increase.",
            [&ws, redo = std::string(name) == "modeling_redo"](const Json &p) {
                auto file = path(ws, p.getStr("name"));
                Lock lock(file);
                auto state = read(file);
                revision(state, p);
                auto from = redo ? "redo" : "undo", to = redo ? "undo" : "redo";
                require(state[from].size() > 0, "history is empty");
                auto doc = state[from][state[from].size() - 1];
                modeling::build(doc);
                state.member(to).push(state["document"]);
                state.member(from).eraseAt(state[from].size() - 1);
                state.set("document", doc);
                state.set("revision", Json::number(state.getInt("revision") + 1));
                atomicWrite(file, state.dump(2));
                return response(state);
            });
    auto validate = [&ws, service](const Json &p) {
        Json doc = p["document"];
        Json state;
        if (doc.isNull()) {
            state = read(path(ws, p.getStr("name")));
            doc = state["document"];
        }
        if (p.has("graph"))
            doc.set("graph", p["graph"]);
        auto r = modeling::build(doc, nullptr, &service->cache).report;
        if (!state.isNull())
            r.set("revision", state["revision"]);
        return r;
    };
    for (auto name : {"modeling_validate", "rig_validate", "modeling_graph_validate"})
        add(name, "Validate geometry, hierarchy, skin weights, clips and compile graph with actual model. No writes.",
            validate);
    add("modeling_graph_set", "Validate and save graph in model source. Requires expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            auto doc = state["document"];
            doc.set("graph", p["graph"]);
            return commit(file, state, doc);
        });
    add("animation_sample",
        "Sample clip or graph at time; returns local transforms and world joint positions. No writes.",
        [&ws](const Json &p) {
            auto state = read(path(ws, p.getStr("name")));
            auto built = modeling::build(state["document"]);
            auto r = modeling::sample(*built.model, p);
            r.set("revision", state["revision"]);
            return r;
        });
    add("animation_bake",
        "Bake graph to editable clip keys. Requires expectedRevision, duration, fps; optional graph and parameters.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            auto clip = modeling::bake(state["document"], p);
            auto commands = Json::array(), c = Json::object();
            c.set("op", Json::string("put"));
            c.set("collection", Json::string("clips"));
            c.set("id", clip["id"]);
            c.set("value", clip);
            commands.push(c);
            return commit(file, state, modeling::edit(state["document"], commands));
        });
    add("modeling_build",
        "Build and report a document. async=true starts a bounded background job; poll modeling_job_status.",
        [&ws, service](const Json &p) {
            auto state = read(path(ws, p.getStr("name")));
            if (!p.getBool("async")) {
                auto r = modeling::build(state["document"], nullptr, &service->cache).report;
                r.set("revision", state["revision"]);
                return r;
            }
            std::lock_guard guard(service->mutex);
            require(service->jobs.size() < 8, "job queue full; collect finished jobs");
            Job j;
            j.id = std::to_string(++service->serial);
            j.revision = state.getInt("revision");
            j.cancel = std::make_shared<std::atomic<bool>>(false);
            j.result =
                std::async(std::launch::async, [doc = state["document"], cancel = j.cancel, cache = &service->cache] {
                    try {
                        return modeling::build(doc, cancel.get(), cache).report;
                    } catch (const std::exception &e) {
                        auto r = Json::object();
                        r.set("error", Json::string(e.what()));
                        return r;
                    }
                });
            auto r = Json::object();
            r.set("jobId", Json::string(j.id));
            r.set("revision", state["revision"]);
            service->jobs.push_back(std::move(j));
            return r;
        });
    for (auto name : {"modeling_job_status", "modeling_job_cancel"})
        add(name, "Poll/collect or cancel a background build. Completed result is consumed once.",
            [service, cancel = std::string(name) == "modeling_job_cancel"](const Json &p) {
                std::lock_guard guard(service->mutex);
                auto it = std::find_if(service->jobs.begin(), service->jobs.end(),
                                       [&](auto &j) { return j.id == p.getStr("jobId"); });
                require(it != service->jobs.end(), "unknown job");
                if (cancel)
                    it->cancel->store(true);
                auto r = Json::object();
                bool ready = it->result.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
                r.set("running", Json::fromBool(!ready));
                r.set("revision", Json::number(it->revision));
                if (ready) {
                    r.set("result", it->result.get());
                    service->jobs.erase(it);
                }
                return r;
            });
    add("rig_auto_weights",
        "Generate editable nearest-bone segment weights (up to four influences). Requires node, skin, "
        "expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            return commit(file, state, modeling::autoWeights(state["document"], p));
        });
    add("modeling_duplicate",
        "Duplicate a rigid node subtree with stable prefixed IDs. Requires node, prefix, expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            return commit(file, state, modeling::duplicateParts(state["document"], p));
        });
    add("animation_generate",
        "Generate editable motion keys. tracks: "
        "node/path/axis/wave(sine,spin,fold,recoil)/amplitude/frequency/phase/offset. Requires expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            auto clip = modeling::generateClip(state["document"], p);
            auto a = Json::array(), c = Json::object();
            c.set("op", Json::string("put"));
            c.set("collection", Json::string("clips"));
            c.set("id", clip["id"]);
            c.set("value", clip);
            a.push(c);
            return commit(file, state, modeling::edit(state["document"], a));
        });
    add("modeling_lod",
        "Create and export a separate simplified source asset. Requires expectedRevision, target, cell; preserves "
        "node/clip names. Explicit skin weights must be regenerated.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            auto target = p.getStr("target");
            require(target != p.getStr("name"), "LOD target must differ from source");
            auto dest = path(ws, target);
            Lock targetLock(dest);
            require(!fs::exists(dest), "LOD target already exists");
            auto doc = state["document"];
            for (auto &n : doc.member("nodes").itemsMut())
                if (n.has("geometry") && !n.getBool("construction")) {
                    require(!n.has("weights"), "regenerate explicit weights after simplifying geometry");
                    auto mod = Json::object();
                    mod.set("kind", Json::string("simplify"));
                    mod.set("cell", p["cell"]);
                    auto &g = n.member("geometry");
                    if (!g.has("modifiers"))
                        g.set("modifiers", Json::array());
                    g.member("modifiers").push(mod);
                }
            auto result = modeling::build(doc);
            auto fresh = Json::object();
            fresh.set("revision", Json::number(int64_t(1)));
            fresh.set("document", doc);
            fresh.set("undo", Json::array());
            fresh.set("redo", Json::array());
            auto glb = output(ws, target);
            atomicWrite(glb, modeling::exportGlb(*result.model));
            atomicWrite(dest, fresh.dump(2));
            auto r = response(fresh);
            r.set("path", Json::string(ws.relative(glb)));
            r.set("report", result.report);
            return r;
        });
    auto exportAsset = [&ws](const Json &p) {
        auto file = path(ws, p.getStr("name"));
        Lock lock(file);
        auto state = read(file);
        revision(state, p);
        auto built = modeling::build(state["document"]);
        require(!built.model->meshes.empty(), "cannot export empty model");
        auto dest = output(ws, p.getStr("name"));
        auto bytes = modeling::exportGlb(*built.model);
        atomicWrite(dest, bytes);
        auto r = built.report;
        r.set("path", Json::string(ws.relative(dest)));
        r.set("revision", state["revision"]);
        return r;
    };
    // Stage M5: Lua model scripts. Without name the document is returned; with name it is saved as the next
    // revision (expectedRevision required when the model exists) or created.
    add("modeling_script",
        "Run a sandboxed Lua model script (node/material/part/instance/parameter/set/print, loops and math) and "
        "return the document; with name save it as a new revision (expectedRevision if it exists).",
        [&ws](const Json &p) {
            Json log;
            auto doc = modeling::runModelingScript(p.getStr("source"), p["parameters"], &log);
            Json r;
            if (p.getStr("name").empty()) {
                modeling::build(doc);
                r = Json::object();
                r.set("document", doc);
                r.set("ok", Json::fromBool(true));
            } else {
                auto file = path(ws, p.getStr("name"));
                Lock lock(file);
                if (fs::exists(file)) {
                    auto state = read(file);
                    revision(state, p);
                    r = commit(file, state, doc);
                } else {
                    modeling::build(doc);
                    auto state = Json::object();
                    state.set("revision", Json::number(int64_t(1)));
                    state.set("document", doc);
                    state.set("undo", Json::array());
                    state.set("redo", Json::array());
                    atomicWrite(file, state.dump(2));
                    r = response(state);
                }
            }
            r.set("log", log);
            return r;
        });
    // Stage M5: live model on a paused game. Builds the saved model (or a given document; parameters override the
    // document's), exports GLB and frames it as a LivePatch model packet for livepatch_propose.
    add("modeling_live_packet",
        "Build a model (name or document, optional parameters) as a LivePatch Model packet for target "
        "model:TYPE[:INDEX]; pass kind/target/payload_base64 to livepatch_propose.",
        [&ws, service](const Json &p) {
            const auto target = p.getStr("target");
            require(modeling::liveModelTarget(target), "target must be model:TYPE[:INDEX]");
            Json doc;
            Json revisionValue;
            if (p["document"].isObject()) {
                doc = p["document"];
            } else {
                auto state = read(path(ws, p.getStr("name")));
                doc = state["document"];
                revisionValue = state["revision"];
            }
            if (p["parameters"].isObject())
                for (auto &[k, v] : p["parameters"].members())
                    doc.member("parameters").set(k, v);
            auto built = modeling::build(doc, nullptr, &service->cache);
            require(!built.model->meshes.empty(), "cannot send an empty model");
            const auto packet = modeling::livePatchModelPacket(modeling::exportGlb(*built.model));
            auto r = Json::object();
            r.set("kind", Json::string("Model"));
            r.set("target", Json::string(target));
            r.set("payload_base64", Json::string(base64Encode(packet)));
            r.set("bytes", Json::number(int64_t(packet.size())));
            if (!revisionValue.isNull())
                r.set("revision", revisionValue);
            r.set("report", built.report);
            return r;
        });
    // Stage M6: authoring viewport. Both use the preview framing of modeling_preview (yaw/pitch, bind pose, clip "").
    add("modeling_pick",
        "Ray-pick the model preview at x,y (0..1, y down; same yaw/pitch as modeling_preview, bind pose): node, "
        "triangle, point, normal and a ready extrude selection.",
        [&ws, service](const Json &p) {
            Json doc = p["document"];
            Json revisionValue;
            if (!doc.isObject()) {
                auto state = read(path(ws, p.getStr("name")));
                doc = state["document"];
                revisionValue = state["revision"];
            }
            auto built = modeling::build(doc, nullptr, &service->cache);
            const auto camera = modeling::previewCamera(*built.model, modeling::number(p["yaw"], .65f, "yaw"),
                                                        modeling::number(p["pitch"], .4f, "pitch"));
            auto r = modeling::pickJson(*built.model, modeling::pickModel(*built.model, camera,
                                                                            modeling::number(p["x"], .5f, "x"),
                                                                            modeling::number(p["y"], .5f, "y")));
            if (!revisionValue.isNull())
                r.set("revision", revisionValue);
            return r;
        });
    // Stage M10: snapping, placement on a surface and mirrored node copies.
    add("modeling_snap",
        "Snap a world point to the built model (name or document): targets [vertex, edge, face, grid] in priority "
        "order, radius, grid step, node (only this node), exclude; returns kind, position, normal, node, distance.",
        [&ws, service](const Json &p) {
            Json doc = p["document"];
            Json revisionValue;
            if (!doc.isObject()) {
                auto state = read(path(ws, p.getStr("name")));
                doc = state["document"];
                revisionValue = state["revision"];
            }
            auto built = modeling::build(doc, nullptr, &service->cache);
            auto r = modeling::snapPoint(*built.model, modeling::vector3(p["point"], {}, "point"), p);
            if (!revisionValue.isNull())
                r.set("revision", revisionValue);
            return r;
        });
    add("modeling_place",
        "Place a node on another node's surface (onto): ray from origin along direction, or the nearest surface point "
        "to origin; offset along the normal, align (+Y to the normal, default true), forward, spin degrees. Saves the "
        "next revision; requires expectedRevision.",
        [&ws, service](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            auto doc = modeling::placeOnSurface(state["document"], p.getStr("node"), p.getStr("onto"), p, &service->cache);
            return commit(file, state, doc);
        });
    add("modeling_mirror",
        "Add a mirrored copy of a top-level node (newId) across its parent's plane axis (x, y or z through the parent "
        "origin); requires expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            auto doc = modeling::mirrorNode(state["document"], p.getStr("node"), p.getStr("newId"), p.getStr("axis", "x"));
            return commit(file, state, doc);
        });
    // 4.1.0 moving parts and joints (Joints.h, docs/modeling.md "Moving parts and joints").
    auto source = [&ws](const Json &p, Json &revisionValue) {
        Json doc = p["document"];
        if (!doc.isObject()) {
            auto state = read(path(ws, p.getStr("name")));
            doc = state["document"];
            revisionValue = state["revision"];
        }
        return doc;
    };
    add("modeling_joints",
        "List the joints of a model (name or document): node, parent, type (hinge|slider|ball|fixed), axis and pivot in "
        "parent and world space, limits, value (hinge degrees, slider metres), bound parameter, moving nodes, physics.",
        [source](const Json &p) {
            Json revisionValue;
            auto r = modeling::jointList(source(p, revisionValue));
            r.set("catalog", modeling::jointCatalog());
            if (!revisionValue.isNull()) r.set("revision", revisionValue);
            return r;
        });
    add("modeling_joint_set",
        "Add, replace or (joint null) remove the joint of a node: {type: hinge|slider|ball|fixed, axis, pivot (parent "
        "space) or axisWorld / pivotWorld (model space, e.g. a picked point), limits [min,max] (hinge degrees, slider "
        "metres), cone (ball degrees), value, physics {motor, spring, collide, density}}. Saves the next revision; "
        "requires expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            return commit(file, state, modeling::setJoint(state["document"], p.getStr("node"), p["joint"]));
        });
    add("modeling_joint_pose",
        "Set joint values {node: value} (hinge degrees, slider metres, ball [x,y,z] degrees), clamped to the limits "
        "unless clamp:false; a value bound to a parameter sets the parameter. save:true with name and expectedRevision "
        "stores the next revision, otherwise returns the posed document.",
        [&ws, source](const Json &p) {
            if (p.getBool("save", false)) {
                auto file = path(ws, p.getStr("name"));
                Lock lock(file);
                auto state = read(file);
                revision(state, p);
                return commit(file, state, modeling::setJointValues(state["document"], p["values"], p.getBool("clamp", true)));
            }
            Json revisionValue;
            auto doc = modeling::setJointValues(source(p, revisionValue), p["values"], p.getBool("clamp", true));
            auto r = Json::object();
            r.set("posed", doc);
            r.set("joints", modeling::jointList(doc)["joints"]);
            if (!revisionValue.isNull()) r.set("revision", revisionValue);
            return r;
        });
    add("modeling_joint_clip",
        "Write a clip that animates joints: clip id, keys {node: [[time, value], ...]}, interpolation linear|step. Build "
        "turns the keys into rotation/translation channels (hinge keys every 5 degrees, the pivot stays put). Saves "
        "the next revision; requires expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            return commit(file, state, modeling::jointClip(state["document"], p));
        });
    add("modeling_joint_physics",
        "Physics scene for engine/physics World from a model's joints (name or document): one box body per rigid group, "
        "hinge/slider/ball/fixed joints with world pivot and axis, value, limits (radians/metres), motor, spring. "
        "root static|dynamic|kinematic (default static), motion of the moving parts, prefix, origin, density.",
        [source, service](const Json &p) {
            Json revisionValue;
            auto doc = source(p, revisionValue);
            auto built = modeling::build(doc, nullptr, &service->cache);
            auto options = Json::object();
            for (const char *k : {"root", "motion", "prefix", "origin", "density"})
                if (p.has(k)) options.set(k, p[k]);
            if (!p.has("prefix")) options.set("prefix", Json::string(p.getStr("name", "model")));
            auto r = modeling::jointPhysics(*built.model, doc, options);
            if (!revisionValue.isNull()) r.set("revision", revisionValue);
            return r;
        });
    add("modeling_joint_sweep",
        "Swing one hinge or slider (node) through its range and report where its moving parts hit the rest of the model "
        "(name or document): samples 2..256, from, to (default the limits), tolerance (penetration depth, m), spacing "
        "(surface test grid, m), against [node ids]. Returns per-sample clearance / penetration, freeRange around the "
        "current value, hitBelow / hitAbove and blocked.",
        [source, service](const Json &p) {
            Json revisionValue;
            auto r = modeling::jointSweep(source(p, revisionValue), p.getStr("node"), p, &service->cache);
            if (!revisionValue.isNull()) r.set("revision", revisionValue);
            return r;
        });
    // Stage M9: sample a curve description (what sweep / loft / lathe will use), for previews and checks.
    add("modeling_curve",
        "Sample a curve (point list or {type: polyline|catmullRom|bezier|circle|rect, points, closed, samples, round, "
        "radius, size, angle, center, resample, offset}) in 2 or 3 dimensions; returns points, closed, length and count.",
        [](const Json &p) {
            const auto dims = p.getInt("dimensions", 3);
            if (dims != 2 && dims != 3)
                throw std::invalid_argument("dimensions must be 2 or 3");
            return modeling::curveJson(modeling::sampleCurve(p["curve"], int(dims), p.getBool("closed", false)));
        });
    // Stage M7: numbers an agent checks against its plan after generating a model from a description.
    add("modeling_describe",
        "Describe a built model (name or document): overall size, per-node world bounds, materials, triangles, and "
        "warnings for floating parts, tiny parts and a bottom off y=0.",
        [&ws, service](const Json &p) {
            Json doc = p["document"];
            Json revisionValue;
            if (!doc.isObject()) {
                auto state = read(path(ws, p.getStr("name")));
                doc = state["document"];
                revisionValue = state["revision"];
            }
            if (p["parameters"].isObject())
                for (auto &[k, v] : p["parameters"].members())
                    doc.member("parameters").set(k, v);
            auto built = modeling::build(doc, nullptr, &service->cache);
            auto r = modeling::describeModel(*built.model);
            r.set("triangles", built.report["triangles"]);
            if (!revisionValue.isNull())
                r.set("revision", revisionValue);
            return r;
        });
    // Stage M8: physics colliders and pre-fractured pieces.
    add("modeling_collision",
        "Fit Box3D collision shapes to a model (name or document): per-part and whole box/sphere/capsule, mode "
        "\"mesh\" adds a welded static mesh; returns ready physics scene bodies for motion static|dynamic|kinematic.",
        [&ws, service](const Json &p) {
            Json doc = p["document"];
            Json revisionValue;
            if (!doc.isObject()) {
                auto state = read(path(ws, p.getStr("name")));
                doc = state["document"];
                revisionValue = state["revision"];
            }
            auto built = modeling::build(doc, nullptr, &service->cache);
            auto options = Json::object();
            options.set("mode", Json::string(p.getStr("mode", "primitives")));
            auto r = modeling::collisionShapes(*built.model, options);
            render::float3 origin{};
            if (p["origin"].isArray() && p["origin"].size() == 3)
                origin = {modeling::number(p["origin"][0], 0, "origin"), modeling::number(p["origin"][1], 0, "origin"),
                          modeling::number(p["origin"][2], 0, "origin")};
            r.set("bodies", modeling::physicsBodies(r, p.getStr("prefix", p.getStr("name", "model")),
                                                    p.getStr("motion", "static"), origin));
            if (!revisionValue.isNull())
                r.set("revision", revisionValue);
            return r;
        });
    add("modeling_fracture",
        "Split a node into 2..32 editable Voronoi pieces (seeded) and save the next revision; returns pieces and "
        "bonds (shared face area) for FRACTURE members/bonds. Requires expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            auto result = modeling::fractureDocument(state["document"], p.getStr("node"), int(p.getInt("pieces", 8)),
                                                     uint64_t(p.getInt("seed", 1)));
            auto r = commit(file, state, result["document"]);
            r.set("pieces", result["pieces"]);
            r.set("bonds", result["bonds"]);
            return r;
        });
    // 4.1.0 texture baking: normal / occlusion / curvature / wear maps from a detailed source node (docs/modeling.md).
    add("modeling_texture_bake",
        "Bake textures of a model (name or document): every node with a \"bake\" key, or set one with node + bake "
        "{source,resolution,maps,distance,aoSamples,aoDistance,padding,lods,wear}. Returns per-node reports and PNG "
        "thumbnails (thumbnail 0..512 px, default 128). save:true with name and expectedRevision stores the bake key.",
        [&ws, service](const Json &p) {
            Json doc = p["document"];
            Json state;
            fs::path file;
            std::unique_ptr<Lock> lock;
            if (!doc.isObject()) {
                file = path(ws, p.getStr("name"));
                if (p.getBool("save")) lock = std::make_unique<Lock>(file);
                state = read(file);
                doc = state["document"];
            }
            require(!p.getBool("save") || !file.empty(), "save requires a named model");
            if (p.has("node")) {
                require(p["bake"].isObject() || p["bake"].isNull(), "bake must be an object (or null to remove it)");
                bool found = false;
                Json nodes = Json::array();
                for (auto node : doc["nodes"].items()) {
                    if (node.getStr("id") == p.getStr("node")) {
                        found = true;
                        if (p["bake"].isNull()) {
                            auto copy = Json::object();
                            for (auto &[k, v] : node.members())
                                if (k != "bake") copy.set(k, v);
                            node = copy;
                        } else
                            node.set("bake", p["bake"]);
                    }
                    nodes.push(node);
                }
                require(found, "unknown node '" + p.getStr("node") + "'");
                doc.set("nodes", nodes);
            }
            auto built = modeling::build(doc, nullptr, &service->cache);
            Json bakes = built.report.has("textureBakes") ? built.report["textureBakes"] : Json::array();
            const int thumb = int(p.getInt("thumbnail", 128));
            require(thumb >= 0 && thumb <= 512, "thumbnail must be 0..512");
            if (thumb > 0) {
                Json out = Json::array();
                for (auto bake : bakes.items()) {
                    Json targets = Json::array();
                    for (auto target : bake["targets"].items()) {
                        Json images = Json::array();
                        for (auto image : target["images"].items()) {
                            const auto &im = built.model->images.at(size_t(image.getInt("image")));
                            const int w = (std::min)(thumb, im.width), h = (std::min)(thumb, im.height);
                            std::vector<uint8_t> rgba(size_t(w) * size_t(h) * 4);
                            for (int y = 0; y < h; ++y)
                                for (int x = 0; x < w; ++x) {
                                    const size_t sx = size_t(x) * size_t(im.width) / size_t(w), sy = size_t(y) * size_t(im.height) / size_t(h);
                                    for (int c = 0; c < 4; ++c)
                                        rgba[(size_t(y) * size_t(w) + size_t(x)) * 4 + size_t(c)] =
                                            c == 3 ? 255 : im.rgba[(sy * size_t(im.width) + sx) * 4 + size_t(c)];
                                }
                            image.set("thumbnail", Json::string("data:image/png;base64," + base64Encode(encodePngRgba(w, h, rgba))));
                            images.push(image);
                        }
                        target.set("images", images);
                        targets.push(target);
                    }
                    bake.set("targets", targets);
                    out.push(bake);
                }
                bakes = out;
            }
            Json r = Json::object();
            if (p.getBool("save")) {
                revision(state, p);
                r = commit(file, state, doc);
            } else if (state.isObject())
                r.set("revision", state["revision"]);
            r.set("textureBakes", bakes);
            return r;
        });
    // SHATTER D2: fracture a node and write a destruction asset next to the model's GLB.
    add("destruction_bake",
        "Fracture a model node into 2..32 Voronoi pieces (seeded), save the next revision and write "
        "models/<name>.destruction.json (format aiverse.destruction v1: intact root chunk, pieces, bonds, health, "
        "anchors). Options: intact, healthPerCubicMeter, strengthPerSquareMeter, massPerCubicMeter, anchorBelow, material, "
        "interiorMaterial. Requires expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            const auto node = p.getStr("node");
            auto fractured = modeling::fractureDocument(state["document"], node, int(p.getInt("pieces", 8)),
                                                        uint64_t(p.getInt("seed", 1)));
            auto options = p["options"].isObject() ? p["options"] : Json::object();
            if (!options.has("id")) options.set("id", Json::string(p.getStr("name")));
            if (!options.has("model")) options.set("model", Json::string("models/" + p.getStr("name") + ".glb"));
            auto asset = modeling::destructionAsset(fractured, node, options);
            auto root = fs::weakly_canonical(ws.project.dir);
            auto dest = fs::weakly_canonical(file.parent_path().parent_path() / (p.getStr("name") + ".destruction.json"));
            auto rel = dest.lexically_relative(root);
            require(!rel.empty() && *rel.begin() != "..", "asset path escapes project");
            auto r = commit(file, state, fractured["document"]);
            atomicWrite(dest, asset.dump(2));
            r.set("path", Json::string(ws.relative(dest.string())));
            r.set("chunks", Json::number(int64_t(asset["chunks"].size())));
            r.set("bonds", Json::number(int64_t(asset["bonds"].size())));
            return r;
        });
    // SHATTER D8: read a destruction asset (models/<name>.destruction.json) and preview it headless.
    auto loadDestruction = [&ws](const Json &p) {
        const auto name = p.getStr("name");
        auto model = path(ws, name);  // validates the name and the project
        auto file = fs::weakly_canonical(model.parent_path().parent_path() / (name + ".destruction.json"));
        auto root = fs::weakly_canonical(ws.project.dir);
        auto rel = file.lexically_relative(root);
        require(!rel.empty() && *rel.begin() != "..", "asset path escapes project");
        require(fs::is_regular_file(file) && fs::file_size(file) <= 16 * 1024 * 1024,
                "destruction asset not found (run destruction_bake first)");
        destruction::Asset asset;
        std::string why;
        require(destruction::parseAsset(Json::parseFile(file.string()), asset, &why), "invalid destruction asset: " + why);
        return asset;
    };
    add("destruction_inspect",
        "Summarise models/<name>.destruction.json: chunk/bond counts, levels, anchors, top-level mass, runtimeFracture "
        "and warnings (no anchor, loose chunks).",
        [loadDestruction](const Json &p) { return destruction::inspectAsset(loadDestruction(p)); });
    add("destruction_preview",
        "Simulate models/<name>.destruction.json headless with the game's SHATTER tick: shots [{chunk, amount} or "
        "{at:[x,y,z], radius, amount}] one per tick, then ticks (1..2000, default 60). Returns every chunk's state "
        "(standing/broken/fallen/dormant) and box, runtime split pieces, debris bodies and a state checksum. "
        "Optional runtimeFracture {pieces, grid, maxLevel, minSize, bondPerFace} overrides the asset's. Optional settings "
        "{loadPaths, sharedLoad (weight shared over all supports, supports only from below), bendingLoad (off-centre loads "
        "bend the support joints: a slab left on one edge tears), debris {brittle, scatter m/s, "
        "tumble Q8, topple Q14, splitOnDetach, splitOnImpact m/s (falls whole, breaks into Voronoi pieces on landing), "
        "maxBodies, lifetime}}.",
        [loadDestruction](const Json &p) {
            auto asset = loadDestruction(p);
            if (p["runtimeFracture"].isObject()) {
                auto j = destruction::assetJson(asset);
                j.set("runtimeFracture", p["runtimeFracture"]);
                std::string why;
                require(destruction::parseAsset(j, asset, &why), why);
            }
            std::vector<destruction::PreviewShot> shots;
            const Json &list = p["shots"];
            require(list.isNull() || list.isArray(), "shots must be an array");
            for (std::size_t i = 0; i < list.size(); ++i) {
                const Json &s = list[i];
                destruction::PreviewShot shot;
                shot.chunk = s.getStr("chunk");
                shot.amount = s.getInt("amount", 100);
                if (shot.chunk.empty()) {
                    const Json &at = s["at"];
                    require(at.isArray() && at.size() == 3, "shot needs chunk or at:[x,y,z]");
                    shot.at = {destruction::jsonReal(at[0]), destruction::jsonReal(at[1]), destruction::jsonReal(at[2])};
                    if (s.has("radius")) shot.radius = destruction::jsonReal(s["radius"]);
                }
                shots.push_back(shot);
            }
            const auto debris = p.getStr("debris", "gameplay");
            require(debris == "gameplay" || debris == "cosmetic", "debris: gameplay or cosmetic");
            try {
                return destruction::previewAsset(asset, shots, static_cast<std::uint32_t>(p.getInt("ticks", 60)),
                                                 debris == "cosmetic" ? destruction::DebrisMode::Cosmetic
                                                                      : destruction::DebrisMode::Gameplay,
                                                 p["settings"]);
            } catch (const std::invalid_argument &e) {
                require(false, e.what());
            }
            return Json::object();
        });
    add("modeling_gizmo",
        "Move, rotate or scale one document node by a drag dx,dy (fractions of the preview view, yaw/pitch as in "
        "modeling_preview) and save the next revision; optional snap {move metres, angle degrees, scale step}; "
        "requires expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            auto doc = modeling::gizmoEdit(state["document"], p.getStr("node"), p.getStr("mode", "translate"),
                                           modeling::number(p["dx"], 0, "dx"), modeling::number(p["dy"], 0, "dy"),
                                           modeling::number(p["yaw"], .65f, "yaw"),
                                           modeling::number(p["pitch"], .4f, "pitch"), p["snap"]);
            return commit(file, state, doc);
        });
    // Sculpting (docs/modeling.md, "Sculpting"): one stroke per call = one revision, so modeling_undo removes it.
    add("modeling_sculpt",
        "Sculpt one brush stroke (push|pull|smooth|flatten|mask|unmask|maskInvert|maskClear) into a node and save the "
        "next revision. Either points drawn on the preview ([x,y,pressure?] in 0..1, y down, yaw/pitch as "
        "modeling_preview; node from the first hit or `node`; radiusView or radius) or `stroke` with node-local points "
        "[x,y,z,nx,ny,nz,pressure] and `node`. strength 0..1, spacing, symmetry \"x\"|\"xz\".... Requires expectedRevision.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            std::string node = p.getStr("node");
            Json stroke = p["stroke"];
            Json info = Json::object();
            if (!stroke.isObject()) {
                info = modeling::sculptScreenStroke(state["document"], p);
                require(info.getInt("used") > 0, "the stroke missed the model");
                node = info.getStr("node");
                stroke = info["stroke"];
            } else
                require(!node.empty(), "a node-local stroke needs `node`");
            auto r = commit(file, state, modeling::sculptDocument(state["document"], node, stroke));
            r.set("node", Json::string(node));
            if (info.has("used")) {
                r.set("used", info["used"]);
                r.set("dropped", info["dropped"]);
            }
            return r;
        });
    add("modeling_export",
        "Export current model to models/<name>.glb with nodes, PBR, skins and clips; requires expectedRevision.",
        exportAsset);
    add("modeling_graph_publish",
        "Export model and publish a graph snapshot to animations/. Requires expectedRevision; existing graph needs "
        "expectedGraph.",
        [&ws, exportAsset](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            auto state = read(file);
            revision(state, p);
            auto q = Json::object();
            q.set("name", Json::string(p.getStr("graphAsset", p.getStr("name"))));
            auto existing = ws.call("animation_graph_get", q);
            require(existing.has("error") || p.has("expectedGraph"),
                    "graph asset already exists; open it or supply expectedGraph before replacing");
            auto exported = exportAsset(p);
            auto graph = modeling::evaluateDocument(state["document"])["graph"];
            if (!graph.isObject())
                graph = Json::parse(R"({"nodes":[{"id":"bind","kind":"bind"}],"output":"bind"})");
            size_t index = 0;
            for (auto &node : graph.member("nodes").itemsMut()) {
                if (!node.has("position")) {
                    auto position = Json::array();
                    position.push(Json::number(double(20 + (index % 2) * 200)));
                    position.push(Json::number(double(20 + (index / 2) * 150)));
                    node.set("position", position);
                }
                ++index;
            }
            graph.set("model", exported["path"]);
            q.set("graph", graph);
            if (p.has("expectedGraph"))
                q.set("expected", p["expectedGraph"]);
            return ws.call("animation_graph_set", q);
        });
    add("modeling_graph_import",
        "Import a saved animations/ graph snapshot into model source. Requires expectedRevision and optional "
        "graphAsset.",
        [&ws](const Json &p) {
            auto file = path(ws, p.getStr("name"));
            Lock lock(file);
            auto state = read(file);
            revision(state, p);
            auto q = Json::object();
            q.set("name", Json::string(p.getStr("graphAsset", p.getStr("name"))));
            auto r = ws.call("animation_graph_get", q);
            if (r.has("error"))
                return r;
            auto doc = state["document"];
            doc.set("graph", r["graph"]);
            return commit(file, state, doc);
        });
    add("modeling_apply",
        "Export and assign model and graph to an existing type. Requires expectedRevision; replaceView:true replaces "
        "incompatible prior view bindings.",
        [&ws, exportAsset](const Json &p) {
            auto type = p.getStr("type");
            require(ws.project.rulesJson["types"].has(type), "unknown type");
            auto state = read(path(ws, p.getStr("name")));
            revision(state, p);
            auto view = ws.project.rulesJson["types"][type]["view"];
            if (p.getBool("replaceView"))
                view = Json::object();
            else
                for (auto key : {"animations", "animationGraph", "additive", "procedural", "attach", "footIK", "lod",
                                 "stages", "muzzle"})
                    require(!view.has(key), std::string("existing view contains model-dependent '") + key +
                                                "'; review it or pass replaceView:true");
            auto r = exportAsset(p);
            if (!view.isObject())
                view = Json::object();
            view.set("model", r["path"]);
            if (state["document"]["graph"].isObject())
                view.set("animationGraph", modeling::evaluateDocument(state["document"])["graph"]);
            auto q = Json::object();
            q.set("path", Json::string("types." + type + ".view"));
            q.set("value", view);
            auto applied = ws.call("rules_set", q);
            if (applied.has("error"))
                return applied;
            return r;
        });
    ws.registerOp({"animation_editor", "Open an authoring asset in the animation editor; tab=clips|graph.", schema,
                   [](const Json &) {
                       auto r = Json::object();
                       r.set("error", Json::string("animation editor requires a linked Studio session"));
                       return r;
                   },
                   true});
    for (auto name : {"modeling_preview", "animation_preview"})
        ws.registerOp({name,
                       "Show authoring model in editor; time/clip, yaw/pitch, wireframe/skeleton. Returns screenshot "
                       "of this asset revision.",
                       schema,
                       [](const Json &) {
                           auto r = Json::object();
                           r.set("error", Json::string("preview requires a linked HTML5 Studio"));
                           return r;
                       },
                       true});
}
} // namespace aiverse::editor
