// Motion Director editor operations (release 4.1.0, built only with AIVERSE_MOTION_DIRECTOR).
//
// Sequences live in <project>/motion/<name>.motion.json as a versioned authoring state
// {revision, document, undo, redo}, the same shape as models/source/*.model.json. Generated and retargeted clips are
// written into an authoring model through the existing modeling_edit transaction, so revisions, undo and Studio
// refresh work as for any other clip edit.
#include "MotionDirectorOps.h"
#include "ShellCommand.h"
#include "engine/animation/director/ClipBake.h"
#include "engine/animation/director/ExternalMotionProvider.h"
#include "engine/animation/director/NeuralLocomotionProvider.h"
#include "engine/animation/director/StubMotionProvider.h"
#include "libraries/include/aiverselib/animation/GenericRetarget.h"
#include "libraries/include/aiverselib/animation/HumanoidProfile.h"
#include "libraries/include/aiverselib/animation/HumanoidRetarget.h"
#include <aiverselib/modeling/Modeling.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <set>
#include <thread>

namespace aiverse::editor {
namespace {
namespace fs = std::filesystem;
namespace md = animation::director;
using modeling::require;

constexpr size_t kMaxSequenceBytes = 4 * 1024 * 1024;
constexpr size_t kHistory = 32;

void checkName(const std::string& name) {
    require(!name.empty() && name.size() <= 64 &&
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos,
            "name must contain 1..64 letters, digits, _ or -");
}
fs::path motionDir(const Workspace& ws) {
    require(!ws.project.dir.empty(), "open a project first");
    return fs::weakly_canonical(fs::path(ws.project.dir)) / "motion";
}
fs::path sequencePath(const Workspace& ws, const std::string& name) {
    checkName(name);
    auto root = fs::weakly_canonical(fs::path(ws.project.dir));
    auto p = fs::weakly_canonical(motionDir(ws) / (name + ".motion.json"));
    auto rel = p.lexically_relative(root);
    require(!rel.empty() && *rel.begin() != "..", "sequence path escapes project");
    return p;
}
Json readState(const fs::path& p) {
    require(fs::is_regular_file(p), "sequence not found");
    require(fs::file_size(p) <= 8 * kMaxSequenceBytes, "sequence history is too large");
    auto state = Json::parseFile(p.string());
    require(state["document"].isObject() && state["revision"].isNumber(), "invalid sequence state");
    return state;
}
void writeState(const fs::path& p, const Json& state) {
    fs::create_directories(p.parent_path());
    auto tmp = p;
    tmp += ".writing";
    {
        std::ofstream f(tmp, std::ios::binary);
        const auto bytes = state.dump(2);
        f.write(bytes.data(), std::streamsize(bytes.size()));
        require(bool(f), "failed to write sequence");
    }
    fs::rename(tmp, p);
}
void checkRevision(const Json& state, const Json& p) {
    require(p["expectedRevision"].isNumber() && p["expectedRevision"].integer(-1) == state.getInt("revision"),
            "revision conflict: get the sequence and retry with expectedRevision");
}
// Parses and validates a document; structural errors throw, value diagnostics are returned.
md::MotionSequence parseDocument(const Json& doc, Json* diagnostics) {
    require(doc.isObject(), "document must be an object");
    require(doc.dump(-1).size() <= kMaxSequenceBytes, "sequence exceeds 4 MiB");
    std::vector<md::SequenceDiagnostic> errors;
    auto seq = md::parseSequence(doc, &errors);
    require(errors.empty(), errors.empty() ? "" : errors.front().path + ": " + errors.front().message);
    if (diagnostics) {
        *diagnostics = Json::array();
        for (const auto& d : md::validate(seq)) {
            Json o = Json::object();
            o.set("path", Json::string(d.path));
            o.set("message", Json::string(d.message));
            diagnostics->push(o);
        }
    }
    return seq;
}
Json response(const Json& state) {
    Json r = Json::object(), diagnostics;
    parseDocument(state["document"], &diagnostics);
    r.set("ok", Json::fromBool(true));
    r.set("revision", state["revision"]);
    r.set("document", state["document"]);
    r.set("diagnostics", diagnostics);
    return r;
}
std::mutex& fileMutex() { static std::mutex m; return m; }

Json vec(render::float3 v) { Json a = Json::array(); a.push(Json::number(double(v.x), 6)); a.push(Json::number(double(v.y), 6)); a.push(Json::number(double(v.z), 6)); return a; }
Json quatJson(render::quat q) { Json a = Json::array(); for (float f : {q.x, q.y, q.z, q.w}) a.push(Json::number(double(f), 6)); return a; }

// Authoring model (models/source/<name>.model.json) through the existing operations.
struct LoadedModel { int64_t revision = 0; Json document; std::unique_ptr<render::Model> model; };
LoadedModel loadModel(Workspace& ws, const std::string& name) {
    Json p = Json::object();
    p.set("name", Json::string(name));
    Json r = ws.call("rig_get", p, "editor");
    require(!r.has("error"), "model '" + name + "': " + r.getStr("error"));
    LoadedModel out;
    out.revision = r.getInt("revision");
    out.document = r["document"];
    out.model = modeling::build(out.document).model;
    require(out.model && !out.model->nodes.empty(), "model '" + name + "' has no skeleton nodes");
    return out;
}
Json putClip(Workspace& ws, const std::string& model, int64_t expectedRevision, const Json& clip) {
    Json cmd = Json::object(), cmds = Json::array(), p = Json::object();
    cmd.set("op", Json::string("put"));
    cmd.set("collection", Json::string("clips"));
    cmd.set("id", clip["id"]);
    cmd.set("value", clip);
    cmds.push(cmd);
    p.set("name", Json::string(model));
    p.set("expectedRevision", Json::number(expectedRevision));
    p.set("commands", cmds);
    Json r = ws.call("modeling_edit", p, "editor");
    require(!r.has("error"), r.getStr("error"));
    return r;
}
std::map<std::string, std::string> rolesFrom(const Json& j) {
    std::map<std::string, std::string> out;
    if (j.isObject()) for (const auto& [role, bone] : j.members()) out[role] = bone.str();
    return out;
}
// External providers: manifests (*.provider.json) only from the user's provider home, never from the project, so
// opening a project cannot start a program. AIVERSE_STUDIO_SAFE_MODE=1 loads none.
fs::path providerHome() {
#ifdef _WIN32
    if (auto path = _wgetenv(L"AIVERSE_MOTION_PROVIDER_HOME")) return fs::path(path);
    if (auto path = _wgetenv(L"LOCALAPPDATA")) return fs::path(path) / "AIVERSE" / "MotionProviders";
#else
    if (auto path = std::getenv("AIVERSE_MOTION_PROVIDER_HOME")) return fs::path(path);
    if (auto path = std::getenv("HOME")) return fs::path(path) / ".aiverse" / "MotionProviders";
#endif
    return {};
}
bool safeMode() {
    const char* v = std::getenv("AIVERSE_STUDIO_SAFE_MODE");
    return v && std::string(v) == "1";
}
std::string quoteArg(const std::string& a) {
#ifdef _WIN32
    std::string out = "\"";
    for (char c : a) { if (c == '"') out += '\\'; out += c; }
    return out + "\"";
#else
    std::string out = "'";
    for (char c : a) { if (c == '\'') out += "'\\''"; else out += c; }
    return out + "'";
#endif
}
// Runs the manifest's command with the request on stdin (a temporary file) and reads its stdout. A watchdog
// stops the whole process tree on timeout or cancellation.
bool runExternalProvider(const md::ExternalProviderManifest& m, const std::string& request, std::string& reply, std::string& error,
                         md::MotionProgress* progress) {
    std::random_device rd;
    const fs::path tmp = fs::temp_directory_path() / ("aiverse-motion-" + std::to_string(rd()) + std::to_string(rd()) + ".json");
    {
        std::ofstream f(tmp, std::ios::binary);
        f.write(request.data(), std::streamsize(request.size()));
        if (!f) { error = "cannot write the request file"; return false; }
    }
    std::string command;
    for (const auto& a : m.command) command += (command.empty() ? "" : " ") + quoteArg(a);
    command += " < " + quoteArg(tmp.string());
#ifdef _WIN32
    command = "\"" + command + "\"";   // cmd.exe /c strips the outer quotes of a command that starts with one
#endif
    std::FILE* pipe = shellOpen(command);
    if (!pipe) { std::error_code ec; fs::remove(tmp, ec); error = "cannot start the provider command"; return false; }
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    std::atomic<int> stopped{0};   // 1 timeout, 2 cancelled
    std::thread watchdog([&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(int64_t(m.timeoutSeconds * 1000));
        std::unique_lock lock(mu);
        while (!done) {
            if (std::chrono::steady_clock::now() >= deadline) { stopped = 1; break; }
            if (progress && progress->cancelled()) { stopped = 2; break; }
            cv.wait_for(lock, std::chrono::milliseconds(100));
        }
        if (stopped) shellCancel(pipe, true);
    });
    constexpr size_t kMaxReply = 64u << 20;
    char buf[65536];
    size_t n;
    bool tooLarge = false;
    while ((n = std::fread(buf, 1, sizeof buf, pipe)) > 0) {
        if (reply.size() + n > kMaxReply) { tooLarge = true; shellCancel(pipe, true); }
        if (!tooLarge) reply.append(buf, n);
    }
    { std::lock_guard lock(mu); done = true; }
    cv.notify_all();
    watchdog.join();
    const int status = shellClose(pipe);
    std::error_code ec;
    fs::remove(tmp, ec);
    if (stopped == 1) { error = "timed out after " + std::to_string(int(m.timeoutSeconds)) + " s"; return false; }
    if (stopped == 2) { error = "cancelled"; return false; }
    if (tooLarge) { error = "reply is larger than 64 MB"; return false; }
    if (status != 0) { error = "command exited with status " + std::to_string(status); return false; }
    return true;
}
std::mutex externalMutex;
std::set<std::string> externalIds;
Json externalErrors = Json::array();
void loadExternalProviders() {
    std::lock_guard lock(externalMutex);
    auto& registry = md::MotionProviderRegistry::global();
    for (const auto& id : externalIds) registry.remove(id);
    externalIds.clear();
    externalErrors = Json::array();
    const fs::path home = providerHome();
    std::error_code ec;
    if (safeMode() || home.empty() || !fs::is_directory(home, ec)) return;
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(home, ec)) {
        const auto name = e.path().filename().string();
        if (e.is_regular_file(ec) && !e.is_symlink(ec) && name.size() > 14 && name.compare(name.size() - 14, 14, ".provider.json") == 0)
            files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        md::ExternalProviderManifest manifest;
        std::string error;
        try {
            if (fs::file_size(f) > 65536) throw std::runtime_error("manifest is larger than 64 KB");
            if (!md::parseExternalProviderManifest(Json::parseFile(f.string()), manifest, error)) throw std::runtime_error(error);
            if (!md::registerExternalMotionProvider(registry, manifest, runExternalProvider))
                throw std::runtime_error("provider id '" + manifest.info.id + "' is already registered");
            externalIds.insert(manifest.info.id);
        } catch (const std::exception& e) {
            Json o = Json::object();
            o.set("file", Json::string(f.filename().string()));
            o.set("error", Json::string(e.what()));
            externalErrors.push(o);
        }
    }
}
void ensureProviders() {
    static std::once_flag once;
    std::call_once(once, [] {
        md::registerBuiltinMotionProviders();
        neural::registerNeuralMotionProviders(md::MotionProviderRegistry::global());   // model paths resolved per call
        loadExternalProviders();
    });
}
// providerParams.model: a model file inside the project (relative to it); absolute or escaping paths are refused.
void resolveProviderModel(const Workspace& ws, md::MotionSequence& seq) {
    const std::string model = seq.providerParams.getStr("model");
    if (model.empty()) return;
    const auto root = fs::weakly_canonical(fs::path(ws.project.dir));
    require(!fs::path(model).is_absolute(), "providerParams.model must be relative to the project");
    const auto p = fs::weakly_canonical(root / model);
    const auto rel = p.lexically_relative(root);
    require(!rel.empty() && *rel.begin() != "..", "providerParams.model escapes the project");
    require(fs::is_regular_file(p), "providerParams.model not found: " + model);
    seq.providerParams.set("model", Json::string(p.string()));
}
std::string clipId(const std::string& wanted, const std::string& fallback) {
    std::string id = wanted.empty() ? fallback : wanted;
    if (id.empty()) id = "Motion";
    checkName(id);
    return id;
}

} // namespace

void registerMotionDirectorOps(Workspace& ws) {
    auto schema = [](const char* text) { return Json::parse(text); };

    ws.registerOp({"motion_list", "List Motion Director sequences (motion/*.motion.json) in the open project.",
        schema(R"({"type":"object","properties":{}})"),
        [&ws](const Json&) {
            Json names = Json::array();
            std::error_code ec;
            const auto dir = motionDir(ws);
            std::vector<std::string> found;
            for (auto& e : fs::directory_iterator(dir, ec)) {
                const auto file = e.path().filename().string();
                const std::string suffix = ".motion.json";
                if (e.is_regular_file() && file.size() > suffix.size() && file.ends_with(suffix)) found.push_back(file.substr(0, file.size() - suffix.size()));
            }
            std::sort(found.begin(), found.end());
            for (auto& n : found) names.push(Json::string(n));
            Json r = Json::object();
            r.set("sequences", names);
            return r;
        }});

    ws.registerOp({"motion_create", "Create a guided-animation sequence. Optional document, or skeleton/duration/fps for an empty one. Refuses overwrite.",
        schema(R"({"type":"object","properties":{"name":{"type":"string"},"document":{"type":"object"},"skeleton":{"type":"string"},"duration":{"type":"number"},"fps":{"type":"number"}},"required":["name"]})"),
        [&ws](const Json& p) {
            std::lock_guard lock(fileMutex());
            const auto file = sequencePath(ws, p.getStr("name"));
            require(!fs::exists(file), "sequence already exists");
            Json doc = p["document"];
            if (!doc.isObject()) {
                md::MotionSequence s;
                s.name = p.getStr("name");
                s.skeleton = p.getStr("skeleton");
                if (p["duration"].isNumber()) s.duration = float(p["duration"].toDouble());
                if (p["fps"].isNumber()) s.fps = float(p["fps"].toDouble());
                doc = md::toJson(s);
            }
            parseDocument(doc, nullptr);
            Json state = Json::object();
            state.set("revision", Json::number(int64_t(1)));
            state.set("document", doc);
            state.set("undo", Json::array());
            state.set("redo", Json::array());
            writeState(file, state);
            return response(state);
        }});

    ws.registerOp({"motion_get", "Read a sequence with its revision and validation diagnostics.",
        schema(R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"]})"),
        [&ws](const Json& p) { return response(readState(sequencePath(ws, p.getStr("name")))); }});

    ws.registerOp({"motion_set", "Replace a sequence document. Requires expectedRevision; structural errors are refused, value problems come back as diagnostics.",
        schema(R"({"type":"object","properties":{"name":{"type":"string"},"expectedRevision":{"type":"integer"},"document":{"type":"object"}},"required":["name","expectedRevision","document"]})"),
        [&ws](const Json& p) {
            std::lock_guard lock(fileMutex());
            const auto file = sequencePath(ws, p.getStr("name"));
            auto state = readState(file);
            checkRevision(state, p);
            parseDocument(p["document"], nullptr);
            state.member("undo").push(state["document"]);
            while (state["undo"].size() > kHistory) state.member("undo").eraseAt(0);
            state.set("redo", Json::array());
            state.set("document", p["document"]);
            state.set("revision", Json::number(state.getInt("revision") + 1));
            writeState(file, state);
            return response(state);
        }});

    auto history = [&ws](bool redo) {
        return [&ws, redo](const Json& p) {
            std::lock_guard lock(fileMutex());
            const auto file = sequencePath(ws, p.getStr("name"));
            auto state = readState(file);
            checkRevision(state, p);
            const char* from = redo ? "redo" : "undo";
            const char* to = redo ? "undo" : "redo";
            require(state[from].size() > 0, "history is empty");
            Json doc = state[from][state[from].size() - 1];
            state.member(to).push(state["document"]);
            state.member(from).eraseAt(state[from].size() - 1);
            state.set("document", doc);
            state.set("revision", Json::number(state.getInt("revision") + 1));
            writeState(file, state);
            return response(state);
        };
    };
    const char* historySchema = R"({"type":"object","properties":{"name":{"type":"string"},"expectedRevision":{"type":"integer"}},"required":["name","expectedRevision"]})";
    ws.registerOp({"motion_undo", "Undo a sequence edit. Requires expectedRevision; revisions always increase.", schema(historySchema), history(false)});
    ws.registerOp({"motion_redo", "Redo a sequence edit. Requires expectedRevision.", schema(historySchema), history(true)});

    ws.registerOp({"motion_validate", "Validate a sequence document without saving it.",
        schema(R"({"type":"object","properties":{"document":{"type":"object"}},"required":["document"]})"),
        [](const Json& p) {
            Json diagnostics;
            parseDocument(p["document"], &diagnostics);
            Json r = Json::object();
            r.set("ok", Json::fromBool(diagnostics.size() == 0));
            r.set("diagnostics", diagnostics);
            return r;
        }});

    ws.registerOp({"motion_providers", "List registered motion providers and their capabilities.",
        schema(R"({"type":"object","properties":{"reload":{"type":"boolean"}}})"),
        [](const Json& p) {
            ensureProviders();
            if (p.getBool("reload")) loadExternalProviders();
            Json list = Json::array();
            for (const auto& info : md::MotionProviderRegistry::global().list()) {
                Json o = Json::object(), caps = Json::object();
                o.set("id", Json::string(info.id));
                o.set("name", Json::string(info.name));
                o.set("version", Json::string(info.version));
                caps.set("prompts", Json::fromBool(info.capabilities.prompts));
                caps.set("rootPath", Json::fromBool(info.capabilities.rootPath));
                caps.set("keyPoses", Json::fromBool(info.capabilities.keyPoses));
                caps.set("effectors", Json::fromBool(info.capabilities.effectors));
                caps.set("referenceClips", Json::fromBool(info.capabilities.referenceClips));
                caps.set("deterministic", Json::fromBool(info.capabilities.deterministic));
                caps.set("remote", Json::fromBool(info.capabilities.remote));
                o.set("capabilities", caps);
                {
                    std::lock_guard lock(externalMutex);
                    o.set("external", Json::fromBool(externalIds.count(info.id) > 0));
                }
                list.push(o);
            }
            Json r = Json::object();
            r.set("providers", list);
            {
                std::lock_guard lock(externalMutex);
                r.set("externalErrors", externalErrors);
            }
            r.set("externalHome", Json::string(safeMode() ? "safe mode: external providers off" : "user provider home (AIVERSE_MOTION_PROVIDER_HOME)"));
            return r;
        }});

    ws.registerOp({"motion_sample", "Evaluate a sequence's tracks at a time (root, effector targets, key-pose blend, prompts) for overlays. No writes.",
        schema(R"({"type":"object","properties":{"name":{"type":"string"},"document":{"type":"object"},"time":{"type":"number"}},"required":["time"]})"),
        [&ws](const Json& p) {
            const Json doc = p["document"].isObject() ? p["document"] : readState(sequencePath(ws, p.getStr("name")))["document"];
            const auto s = parseDocument(doc, nullptr);
            const float t = float(p["time"].toDouble());
            Json r = Json::object();
            r.set("time", Json::number(double(t), 6));
            if (s.root.enabled) {
                const auto root = md::sampleRoot(s, t);
                Json o = Json::object();
                o.set("position", vec(root.position));
                o.set("yaw", Json::number(double(root.yaw), 6));
                o.set("distance", Json::number(double(root.distance), 6));
                o.set("length", Json::number(double(s.root.path.length()), 6));
                r.set("root", o);
            }
            Json effectors = Json::array();
            for (const auto& e : s.effectors) {
                const auto es = md::sampleEffector(e, t);
                Json o = Json::object();
                o.set("id", Json::string(e.id));
                o.set("active", Json::fromBool(es.active));
                o.set("position", vec(es.position));
                if (es.rotation) o.set("rotation", quatJson(*es.rotation));
                o.set("weight", Json::number(double(es.weight), 6));
                o.set("contact", Json::fromBool(es.contact));
                effectors.push(o);
            }
            r.set("effectors", effectors);
            const auto kb = md::keyPoseBlendAt(s, t);
            if (kb.a) {
                Json o = Json::object();
                o.set("from", Json::string(kb.a->id));
                o.set("to", Json::string(kb.b->id));
                o.set("alpha", Json::number(double(kb.alpha), 6));
                r.set("keyPose", o);
            }
            Json prompts = Json::array();
            for (const auto* pr : md::promptsAt(s, t)) prompts.push(Json::string(pr->text));
            r.set("prompts", prompts);
            return r;
        }});

    ws.registerOp({"motion_generate", "Run the sequence's motion provider on an authoring model's skeleton and write the clip into that model "
        "(modeling_edit transaction). Requires expectedModelRevision unless dryRun. Returns per-constraint errors.",
        schema(R"({"type":"object","properties":{"name":{"type":"string"},"model":{"type":"string"},"expectedModelRevision":{"type":"integer"},"clip":{"type":"string"},"dryRun":{"type":"boolean"},"roles":{"type":"object"}},"required":["name"]})"),
        [&ws](const Json& p) {
            ensureProviders();
            const auto state = readState(sequencePath(ws, p.getStr("name")));
            auto seq = parseDocument(state["document"], nullptr);
            resolveProviderModel(ws, seq);
            const std::string modelName = p.getStr("model", seq.skeleton);
            require(!modelName.empty(), "name the target model (model or the sequence's skeleton)");
            auto model = loadModel(ws, modelName);
            const bool dryRun = p.getBool("dryRun");
            if (!dryRun)
                require(p["expectedModelRevision"].isNumber() && p["expectedModelRevision"].integer(-1) == model.revision,
                        "model revision conflict: get the model and retry with expectedModelRevision");
            md::MotionRequest req;
            req.sequence = &seq;
            req.skeleton = model.model.get();
            req.roles = rolesFrom(p.has("roles") ? p["roles"] : seq.providerParams["roles"]);
            req.suggestRoles = [](const render::Model& m) {
                std::map<std::string, std::string> out;
                for (const auto& [role, path] : aiverse::lib::animation::suggestHumanoidRoles(m)) out[aiverse::lib::animation::roleName(role)] = path;
                return out;
            };
            auto result = md::generateMotion(req);
            // Providers other than the stub are audited by the host: their own constraint reports are not trusted.
            bool audited = false;
            if (result.ok && seq.provider != "director.stub") audited = md::StubMotionProvider{}.audit(req, result);
            Json r = Json::object(), constraints = Json::array();
            for (const auto& c : result.constraints) {
                Json o = Json::object();
                o.set("kind", Json::string(c.kind));
                o.set("id", Json::string(c.id));
                o.set("time", Json::number(double(c.time), 6));
                o.set("error", Json::number(double(c.error), 6));
                o.set("met", Json::fromBool(c.met));
                constraints.push(o);
            }
            if (!result.ok) {
                std::string why = result.error;
                for (const auto& d : result.diagnostics) if (why.find(d.path) == std::string::npos) why += "; " + d.path + ": " + d.message;
                require(false, why);
            }
            const std::string id = clipId(p.getStr("clip"), seq.name);
            const Json clip = md::clipToAuthoringJson(result.clip, *model.model, id);
            r.set("ok", Json::fromBool(true));
            r.set("provider", Json::string(seq.provider));
            r.set("audited", Json::fromBool(audited));
            r.set("clip", Json::string(id));
            r.set("keys", Json::number(int64_t(md::clipKeyCount(result.clip))));
            r.set("constraints", constraints);
            r.set("maxEffectorError", Json::number(double(result.maxEffectorError), 6));
            r.set("maxKeyPoseError", Json::number(double(result.maxKeyPoseError), 6));
            r.set("maxRootError", Json::number(double(result.maxRootError), 6));
            Json notifies = Json::array();
            for (const auto& n : result.notifies) { Json o = Json::object(); o.set("t", Json::number(double(n.time), 6)); o.set("name", Json::string(n.name)); notifies.push(o); }
            r.set("notifies", notifies);
            if (dryRun) { r.set("dryRun", Json::fromBool(true)); r.set("value", clip); return r; }
            const Json edited = putClip(ws, modelName, model.revision, clip);
            r.set("modelRevision", edited["revision"]);
            r.set("summary", Json::string("Motion Director: clip '" + id + "' written to model '" + modelName + "'"));
            return r;
        }});

    ws.registerOp({"motion_retarget", "Retarget a clip from one authoring model's skeleton to another and write it into the target model. "
        "mode: auto (humanoid when both rigs have humanoid roles, else generic by bone path), humanoid or generic. Requires expectedRevision of the target.",
        schema(R"({"type":"object","properties":{"source":{"type":"string"},"clip":{"type":"string"},"target":{"type":"string"},"expectedRevision":{"type":"integer"},"out":{"type":"string"},"mode":{"type":"string","enum":["auto","humanoid","generic"]},"fps":{"type":"number"},"sourceRoles":{"type":"object"},"targetRoles":{"type":"object"},"aliases":{"type":"object"}},"required":["source","clip","target","expectedRevision"]})"),
        [&ws](const Json& p) {
            auto src = loadModel(ws, p.getStr("source"));
            auto dst = loadModel(ws, p.getStr("target"));
            require(p["expectedRevision"].isNumber() && p["expectedRevision"].integer(-1) == dst.revision,
                    "target revision conflict: get the target model and retry with expectedRevision");
            const render::AnimClip* clip = nullptr;
            for (const auto& c : src.model->clips) if (c.name == p.getStr("clip")) clip = &c;
            require(clip, "clip '" + p.getStr("clip") + "' not found in the source model");
            const float fps = p["fps"].isNumber() ? float(p["fps"].toDouble()) : (clip->sourceFps > 0 ? clip->sourceFps : 30.f);
            require(fps > 0 && fps <= 240, "fps must be in (0, 240]");
            const float duration = std::max(clip->duration, 1.f / fps);
            const size_t frames = size_t(std::lround(double(duration) * fps)) + 1;

            namespace la = lib::animation;
            auto roleMap = [](const render::Model& m, const Json& given) {
                std::map<la::HumanoidBone, std::string> out;
                if (given.isObject()) { for (const auto& [role, path] : given.members()) out[la::parseRole(role)] = path.str(); return out; }
                return la::suggestHumanoidRoles(m);
            };
            std::string mode = p.getStr("mode", "auto");
            std::map<la::HumanoidBone, std::string> srcRoles, dstRoles;
            if (mode != "generic") {
                srcRoles = roleMap(*src.model, p["sourceRoles"]);
                dstRoles = roleMap(*dst.model, p["targetRoles"]);
                const bool humanoid = srcRoles.count(la::HumanoidBone::Hips) && dstRoles.count(la::HumanoidBone::Hips) &&
                                      srcRoles.size() >= 10 && dstRoles.size() >= 10;
                if (mode == "auto") mode = humanoid ? "humanoid" : "generic";
                else require(humanoid, "humanoid retarget needs Hips and at least 10 humanoid roles on both rigs");
            }
            render::Pose srcPose, dstBind, dstPose;
            render::bindPose(*dst.model, dstBind);
            std::vector<render::Pose> out(frames);
            if (mode == "humanoid") {
                auto retargeter = la::HumanoidRetargeter::compile(la::HumanoidAvatar::compile(*src.model, srcRoles),
                                                                  la::HumanoidAvatar::compile(*dst.model, dstRoles));
                for (size_t f = 0; f < frames; ++f) {
                    render::bindPose(*src.model, srcPose);
                    render::sampleClip(*clip, md::bakeFrameTime(f, duration, fps), srcPose, 1.f);
                    retargeter.evaluate(srcPose, out[f]);
                }
            } else {
                std::map<std::string, std::string> aliases;
                if (p["aliases"].isObject()) for (const auto& [a, b] : p["aliases"].members()) aliases[a] = b.str();
                auto map = la::GenericRetargetMap::compile(*src.model, *dst.model, aliases);
                require(!map.pairs().empty(), "no bones match by path; pass aliases or use humanoid mode");
                for (size_t f = 0; f < frames; ++f) {
                    render::bindPose(*src.model, srcPose);
                    render::sampleClip(*clip, md::bakeFrameTime(f, duration, fps), srcPose, 1.f);
                    map.apply(*src.model, *dst.model, srcPose, out[f]);
                }
            }
            const std::string id = clipId(p.getStr("out"), clip->name);
            const auto baked = md::posesToClip(id, duration, fps, *dst.model, dstBind, out);
            const Json edited = putClip(ws, p.getStr("target"), dst.revision, md::clipToAuthoringJson(baked, *dst.model, id));
            Json r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("mode", Json::string(mode));
            r.set("clip", Json::string(id));
            r.set("keys", Json::number(int64_t(md::clipKeyCount(baked))));
            r.set("modelRevision", edited["revision"]);
            r.set("summary", Json::string("Motion Director: retargeted '" + clip->name + "' to '" + p.getStr("target") + "' as '" + id + "' (" + mode + ")"));
            return r;
        }});
}

} // namespace aiverse::editor
