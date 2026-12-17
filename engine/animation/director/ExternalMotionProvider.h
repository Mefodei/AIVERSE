#pragma once
// Motion Director: adapter for motion providers that run outside the engine (a local model server, a Python script,
// a cloud service behind a small client). The engine never starts processes itself: the host gives the adapter a
// runner (editor: a command line from a provider manifest, started without a console window; tests: a function).
//
// Protocol "aiverse.motion/1" (one request, one reply, UTF-8 JSON):
//   request  {"protocol", "provider", "sequence": <*.motion.json document>, "skeleton": {"nodes": [{"name",
//             "parent", "t", "r", "s"}], "clips": [names]}, "roles": {role: bone}, "params": <sequence providerParams>}
//   reply    {"ok": true, "clip": <authoring clip: {"id", "channels": [{"node", "path", "interpolation", "times",
//             "values"}]}>, "notifies": [{"t", "name"}]}   or   {"ok": false, "error": "..."}
// Constraints are not taken from the reply: the host audits the clip (StubMotionProvider::audit), so a provider
// cannot report a target as met when it is not.
//
// Manifest (the host decides where manifests may come from; the editor reads only the user's provider home, never
// the project): {"id", "name", "version", "command": [argv...], "capabilities": {...}, "timeoutSeconds"}.
#include "ClipBake.h"
#include "MotionProvider.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::animation::director {

inline constexpr const char* kExternalMotionProtocol = "aiverse.motion/1";

struct ExternalProviderManifest {
    ProviderInfo info;
    std::vector<std::string> command;   // argv; the host quotes it for its platform
    float timeoutSeconds = 120;
};

inline bool parseExternalProviderManifest(const Json& j, ExternalProviderManifest& out, std::string& error) {
    out = {};
    out.info.id = j.getStr("id");
    out.info.name = j.getStr("name", out.info.id);
    out.info.version = j.getStr("version", "1");
    if (out.info.id.empty() || out.info.id.size() > 64 ||
        out.info.id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789._-") != std::string::npos) {
        error = "provider id must be 1..64 lowercase letters, digits, '.', '_' or '-'"; return false;
    }
    if (out.info.id.rfind("director.", 0) == 0 || out.info.id.rfind("neural.", 0) == 0) {
        error = "provider id prefixes 'director.' and 'neural.' are reserved for built-in providers"; return false;
    }
    if (!j["command"].isArray() || j["command"].size() == 0) { error = "manifest needs a non-empty command array"; return false; }
    for (const auto& a : j["command"].items()) {
        if (!a.isString() || a.str().empty()) { error = "command entries must be non-empty strings"; return false; }
        out.command.push_back(a.str());
    }
    const Json& c = j["capabilities"];
    out.info.capabilities.prompts = c.getBool("prompts");
    out.info.capabilities.rootPath = c.getBool("rootPath");
    out.info.capabilities.keyPoses = c.getBool("keyPoses");
    out.info.capabilities.effectors = c.getBool("effectors");
    out.info.capabilities.referenceClips = c.getBool("referenceClips");
    out.info.capabilities.deterministic = c.getBool("deterministic");
    out.info.capabilities.remote = true;
    const double timeout = j["timeoutSeconds"].toDouble(120);
    out.timeoutSeconds = float(std::clamp(timeout, 1.0, 3600.0));
    return true;
}

inline Json externalMotionRequest(const MotionRequest& request, const std::string& providerId) {
    Json j = Json::object(), skeleton = Json::object(), nodes = Json::array(), clips = Json::array(), roles = Json::object();
    j.set("protocol", Json::string(kExternalMotionProtocol));
    j.set("provider", Json::string(providerId));
    j.set("sequence", toJson(*request.sequence));
    const render::Model& m = *request.skeleton;
    for (const auto& n : m.nodes) {
        Json o = Json::object();
        o.set("name", Json::string(n.name));
        o.set("parent", Json::number(int64_t(n.parent)));
        o.set("t", detail::arr(n.t));
        o.set("r", detail::arr(n.r));
        o.set("s", detail::arr(n.s));
        nodes.push(o);
    }
    for (const auto& c : m.clips) clips.push(Json::string(c.name));
    skeleton.set("nodes", nodes);
    skeleton.set("clips", clips);
    j.set("skeleton", skeleton);
    auto roleMap = request.roles;
    if (roleMap.empty() && request.suggestRoles) roleMap = request.suggestRoles(m);
    for (const auto& [role, bone] : roleMap) roles.set(role, Json::string(bone));
    j.set("roles", roles);
    j.set("params", request.sequence->providerParams);
    return j;
}

namespace external_motion {
    // Sends the request text, fills the reply text (the process's stdout). False with error set when the process
    // could not start, timed out, was cancelled or exited with an error.
    using Runner = std::function<bool(const ExternalProviderManifest&, const std::string& request, std::string& reply,
                                      std::string& error, MotionProgress* progress)>;

    inline MotionResult generate(const ExternalProviderManifest& manifest, const Runner& run,
                                 const MotionRequest& request, MotionProgress* progress) {
        MotionResult r;
        if (!request.sequence || !request.skeleton) { r.error = "request needs a sequence and a skeleton"; return r; }
        if (!run) { r.error = "no process runner for provider '" + manifest.info.id + "'"; return r; }
        std::string reply, error;
        if (!run(manifest, externalMotionRequest(request, manifest.info.id).dump(-1), reply, error, progress)) {
            r.cancelled = progress && progress->cancelled();
            r.error = "provider '" + manifest.info.id + "': " + (error.empty() ? "failed" : error);
            return r;
        }
        Json j;
        try { j = Json::parse(reply); } catch (const std::exception& e) {
            r.error = "provider '" + manifest.info.id + "' replied with invalid JSON: " + e.what(); return r;
        }
        if (!j.getBool("ok")) { r.error = "provider '" + manifest.info.id + "': " + j.getStr("error", "reported failure"); return r; }
        if (!clipFromAuthoringJson(j["clip"], *request.skeleton, request.sequence->duration, r.clip, error)) {
            r.error = "provider '" + manifest.info.id + "': " + error; return r;
        }
        r.clip.name = request.sequence->name.empty() ? "motion" : request.sequence->name;
        r.clip.sourceFps = request.sequence->fps;
        for (const auto& n : j["notifies"].items()) r.notifies.push_back({float(n["t"].toDouble(0)), n.getStr("name")});
        if (r.notifies.empty()) r.notifies = request.sequence->notifies;
        if (progress) progress->set(1);
        r.ok = true;
        return r;
    }

} // namespace external_motion

inline bool registerExternalMotionProvider(MotionProviderRegistry& registry, ExternalProviderManifest manifest,
                                           external_motion::Runner run) {
    auto info = manifest.info;
    return registry.add(std::move(info), [manifest = std::move(manifest), run = std::move(run)](
            const MotionRequest& request, MotionProgress* progress) {
        return external_motion::generate(manifest, run, request, progress);
    });
}

} // namespace aiverse::animation::director
