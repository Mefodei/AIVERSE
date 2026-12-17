#include "Online.h"

#include <mutex>
#include <utility>
#include <vector>

#include "engine/core/SaveFormat.h"
#include "engine/meta/Encoding.h"
#include "engine/net/Crypto.h"

namespace aiverse::online {

namespace {

uint64_t readLe(std::string_view b, size_t at, int n) {
    uint64_t v = 0;
    for (int i = 0; i < n; ++i) v |= uint64_t(uint8_t(b[at + size_t(i)])) << (8 * i);
    return v;
}

// URL path segment: slots, boards, queues and request ids are [A-Za-z0-9_.:-] on the server; anything else is
// percent-encoded so a hostile value cannot change the path.
std::string segment(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == ':') out += char(c);
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}

Reply toReply(const pack::HttpReply& r) {
    Reply out;
    out.status = r.status;
    if (r.status == 0) {
        out.code = "transport";
        out.detail = r.timeout ? "timeout" : (r.error.empty() ? "no answer from the online server" : r.error);
        return out;
    }
    try {
        if (!r.body.empty()) out.data = Json::parse(r.body);
    } catch (const std::exception&) {
        out.data = Json::object();
        if (out.ok()) { out.status = 502; out.code = "invalid"; out.detail = "the online server answered with invalid JSON"; }
    }
    if (!out.data.isObject()) out.data = Json::object();
    if (!out.ok()) {
        if (out.code.empty()) out.code = out.data.getStr("code", "http");
        if (out.detail.empty()) out.detail = out.data.getStr("detail", "HTTP " + std::to_string(r.status));
    }
    return out;
}

CloudSave saveFromJson(const Json& j) {
    CloudSave s;
    s.slot = j.getStr("slot");
    s.revision = replyInt(j, "revision");
    s.numericMode = j.getStr("numericMode") == "float" ? NumericMode::Float : NumericMode::Deterministic;
    s.format = uint32_t(replyInt(j, "format"));
    s.build = j.getStr("build");
    s.label = j.getStr("label");
    s.sha256 = j.getStr("sha256");
    s.updated = replyInt(j, "updated");
    s.size = uint64_t(replyInt(j, "size"));
    return s;
}
} // namespace

Transport platformTransport() {
    return [](const pack::HttpCall& call, std::function<void(pack::HttpReply)> done) {
        auto shared = std::make_shared<std::function<void(pack::HttpReply)>>(std::move(done));
        if (!pack::httpRequest(call, [shared](pack::HttpReply r) { (*shared)(std::move(r)); })) {
            pack::HttpReply r;
            r.error = "this build has no HTTP stack";
            (*shared)(std::move(r));
        }
    };
}

Json Session::toJson() const {
    Json j = Json::object();
    j.set("account", Json::string(account));
    j.set("name", Json::string(name));
    j.set("display", Json::string(display));
    j.set("token", Json::string(token));
    j.set("guest", Json::fromBool(guest));
    j.set("expires", Json::number(expires));
    return j;
}

Session Session::fromJson(const Json& j) {
    Session s;
    s.account = j.getStr("account");
    s.name = j["name"].str();
    s.display = j.getStr("display");
    s.token = j.getStr("token");
    s.guest = j.getBool("guest");
    s.expires = replyInt(j, "expires");
    return s;
}

bool saveReadable(NumericMode saved, NumericMode build, std::string* why) {
    if (saved == build || (build == NumericMode::Float && saved == NumericMode::Deterministic)) return true;
    if (why) *why = std::string("the save was written by a ") + numericModeName(saved) + " build; this build is " + numericModeName(build) +
                    " and cannot read it";
    return false;
}

std::optional<SaveHeader> inspectSimulationSave(std::string_view b) {
    // magic u32, version u32, seed u64, tick rate u32, then (version >= 15) the numeric mode byte.
    if (b.size() < 20 || readLe(b, 0, 4) != kSimulationSaveMagic) return std::nullopt;
    SaveHeader h;
    h.version = uint32_t(readLe(b, 4, 4));
    if (h.version >= 15) {
        if (b.size() < 21 || uint8_t(b[20]) > uint8_t(NumericMode::Float)) return std::nullopt;
        h.numericMode = NumericMode(uint8_t(b[20]));
    }
    return h;
}

std::optional<CloudSave> cloudSaveFromSimulation(std::string slot, std::string bytes, std::string build, std::string label) {
    const auto h = inspectSimulationSave(bytes);
    if (!h) return std::nullopt;
    CloudSave s;
    s.slot = std::move(slot);
    s.data = std::move(bytes);
    s.numericMode = h->numericMode;
    s.format = h->version;
    s.build = std::move(build);
    s.label = std::move(label);
    return s;
}

// Completions arrive on transport threads; pump() runs them on the owner. Shared so late completions after the
// client is gone land in a queue nobody reads.
struct OnlineClient::Queue {
    std::mutex mutex;
    std::vector<std::function<void()>> ready;
    size_t inFlight = 0;
};

OnlineClient::OnlineClient(std::string baseUrl, Transport transport)
    : base_(std::move(baseUrl)), transport_(std::move(transport)), queue_(std::make_shared<Queue>()) {
    while (!base_.empty() && base_.back() == '/') base_.pop_back();
}

OnlineClient::~OnlineClient() = default;

std::string OnlineClient::newDeviceSecret() {
    uint8_t bytes[32];
    net::secureRandom(bytes, sizeof(bytes));
    std::string s = meta::enc::base64(bytes, sizeof(bytes), true, false);
    net::wipe(bytes, sizeof(bytes));
    return s;
}

void OnlineClient::call(const std::string& method, const std::string& path, const Json* body, std::function<void(Reply)> done) {
    pack::HttpCall c;
    c.method = method;
    c.url = base_ + path;
    c.timeoutMs = 20000;
    c.forbidRedirects = true;            // a redirect must not carry the bearer token elsewhere
    c.maxReplyBytes = 8u << 20;
    c.headers.push_back({"Accept", "application/json"});
    if (session_.valid()) c.headers.push_back({"Authorization", "Bearer " + session_.token});
    if (body) {
        c.headers.push_back({"Content-Type", "application/json"});
        c.body = body->dump(-1);
    }
    std::weak_ptr<Queue> weak = queue_;
    {
        std::lock_guard lock(queue_->mutex);
        ++queue_->inFlight;
    }
    transport_(c, [weak, done = std::move(done)](pack::HttpReply r) mutable {
        auto q = weak.lock();
        if (!q) return;
        Reply reply = toReply(r);
        std::lock_guard lock(q->mutex);
        q->ready.push_back([done = std::move(done), reply = std::move(reply)]() mutable { done(std::move(reply)); });
    });
}

void OnlineClient::pump() {
    std::vector<std::function<void()>> ready;
    {
        std::lock_guard lock(queue_->mutex);
        ready.swap(queue_->ready);
        queue_->inFlight -= std::min(queue_->inFlight, ready.size());
    }
    for (auto& f : ready) f();
}

size_t OnlineClient::pending() const {
    std::lock_guard lock(queue_->mutex);
    return queue_->inFlight;
}

void OnlineClient::authCall(const std::string& path, Json body, Done done) {
    call("POST", path, &body, [this, done = std::move(done)](Reply r) {
        if (r.ok() && !r.data.getStr("token").empty()) {
            session_ = Session::fromJson(r.data);
            r.data.erase("token");       // the token stays in session(); callers persist it through onSession
            if (onSession) onSession(session_);
        }
        if (done) done(r);
    });
}

void OnlineClient::signInGuest(const std::string& deviceSecret, Done done) {
    Json b = Json::object();
    b.set("device", Json::string(deviceSecret));
    authCall("/v1/auth/guest", std::move(b), std::move(done));
}

void OnlineClient::registerAccount(const std::string& name, const std::string& password, Done done) {
    Json b = Json::object();
    b.set("name", Json::string(name));
    b.set("password", Json::string(password));
    authCall("/v1/auth/register", std::move(b), std::move(done));
}

void OnlineClient::login(const std::string& name, const std::string& password, Done done) {
    Json b = Json::object();
    b.set("name", Json::string(name));
    b.set("password", Json::string(password));
    const Session keep = session_;
    session_ = {};                       // a login never sends another account's token
    call("POST", "/v1/auth/login", &b, [this, keep, done = std::move(done)](Reply r) {
        if (r.ok() && !r.data.getStr("token").empty()) {
            session_ = Session::fromJson(r.data);
            r.data.erase("token");
            if (onSession) onSession(session_);
        } else if (!session_.valid()) session_ = keep;
        if (done) done(r);
    });
}

void OnlineClient::logout(Done done) {
    Json b = Json::object();
    call("POST", "/v1/auth/logout", &b, [this, done = std::move(done)](Reply r) {
        session_ = {};
        match_ = {};
        party_ = {};
        if (onSession) onSession(session_);
        if (done) done(r);
    });
}

void OnlineClient::me(Done done) {
    call("GET", "/v1/me", nullptr, [this, done = std::move(done)](Reply r) {
        if (r.status == 401) { session_ = {}; if (onSession) onSession(session_); }
        if (done) done(r);
    });
}

void OnlineClient::listSaves(Done done) { call("GET", "/v1/saves", nullptr, [done = std::move(done)](Reply r) { if (done) done(r); }); }

void OnlineClient::loadSave(const std::string& slot, std::function<void(const Reply&, const CloudSave&)> done) {
    call("GET", "/v1/saves/" + segment(slot), nullptr, [done = std::move(done)](Reply r) {
        CloudSave s;
        if (r.ok()) {
            s = saveFromJson(r.data);
            auto bytes = meta::enc::unbase64(r.data.getStr("data"));
            if (!bytes) { r.status = 502; r.code = "invalid"; r.detail = "save data is not base64"; }
            else s.data.assign(bytes->begin(), bytes->end());
            r.data.erase("data");
            std::string why;
            if (r.ok() && !saveReadable(s.numericMode, kNumericMode, &why)) { r.code = "numeric_mode"; r.detail = why; s.data.clear(); }
        }
        if (done) done(r, s);
    });
}

void OnlineClient::storeSave(const CloudSave& save, Done done) {
    Json b = Json::object();
    b.set("data", Json::string(meta::enc::base64(save.data)));
    b.set("revision", Json::number(save.revision));
    b.set("numericMode", Json::string(numericModeName(save.numericMode)));
    b.set("format", Json::number(int64_t(save.format)));
    b.set("build", Json::string(save.build));
    b.set("label", Json::string(save.label));
    call("PUT", "/v1/saves/" + segment(save.slot), &b, [done = std::move(done)](Reply r) { if (done) done(r); });
}

void OnlineClient::deleteSave(const std::string& slot, int64_t revision, Done done) {
    call("DELETE", "/v1/saves/" + segment(slot) + "?revision=" + std::to_string(revision), nullptr,
         [done = std::move(done)](Reply r) { if (done) done(r); });
}

void OnlineClient::leaderboard(const std::string& board, int limit, Done done) {
    call("GET", "/v1/leaderboards/" + segment(board) + "?limit=" + std::to_string(limit < 1 ? 1 : limit > 100 ? 100 : limit), nullptr,
         [done = std::move(done)](Reply r) { if (done) done(r); });
}

void OnlineClient::submitScore(const std::string& board, int64_t score, const std::string& operation, Done done) {
    Json b = Json::object();
    b.set("score", Json::number(score));
    b.set("operation", Json::string(operation));
    call("POST", "/v1/leaderboards/" + segment(board) + "/scores", &b, [done = std::move(done)](Reply r) { if (done) done(r); });
}

void OnlineClient::applyMatch(const Json& d) {
    if (d.getStr("request").empty()) return;
    MatchStatus m;
    m.request = d.getStr("request");
    m.queue = d.getStr("queue");
    m.state = d.getStr("state");
    m.match = d.getStr("match");
    m.server = d.getStr("server");
    m.ticket = d.getStr("ticket");
    m.slot = int(replyInt(d, "slot"));
    m.team = int(replyInt(d, "team"));
    m.waitedSec = int(replyInt(d, "waitedSec"));
    m.inQueue = int(replyInt(d, "inQueue"));
    m.players = d["players"].isArray() ? d["players"] : Json::array();
    match_ = std::move(m);
}

void OnlineClient::joinQueue(const std::string& queue, const std::string& compatibilityKey, Done done) {
    Json b = Json::object();
    b.set("queue", Json::string(queue));
    b.set("compatibilityKey", Json::string(compatibilityKey));
    call("POST", "/v1/match/queue", &b, [this, done = std::move(done)](Reply r) {
        if (r.ok()) applyMatch(r.data);
        if (done) done(r);
    });
}

void OnlineClient::pollMatch(Done done) {
    if (match_.request.empty()) {
        Reply r; r.status = 400; r.code = "invalid"; r.detail = "not in a queue";
        if (done) done(r);
        return;
    }
    call("GET", "/v1/match/requests/" + segment(match_.request), nullptr, [this, done = std::move(done)](Reply r) {
        if (r.ok()) applyMatch(r.data);
        if (done) done(r);
    });
}

void OnlineClient::cancelMatch(Done done) {
    if (match_.request.empty()) { if (done) done(Reply{200, {}, {}, Json::object()}); return; }
    call("DELETE", "/v1/match/requests/" + segment(match_.request), nullptr, [this, done = std::move(done)](Reply r) {
        if (r.ok()) { if (r.data.getStr("state") == "cancelled") match_.state = "cancelled"; else applyMatch(r.data); }
        if (done) done(r);
    });
}

void OnlineClient::rating(const std::string& queue, Done done) {
    call("GET", "/v1/ratings/" + segment(queue), nullptr, [done = std::move(done)](Reply r) { if (done) done(r); });
}

void OnlineClient::applyParty(const Json& d) {
    PartyStatus p;
    p.party = d["party"].str();
    if (!p.party.empty()) {
        p.leader = d.getStr("leader");
        p.code = d.getStr("code");
        p.maxSize = int(replyInt(d, "maxSize"));
        p.voice = d.getBool("voice");
        const Json& ms = d["members"];
        for (size_t i = 0; i < ms.size(); ++i)
            p.members.push_back({ms[i].getStr("account"), ms[i].getStr("display"), ms[i].getBool("leader"), ms[i].getBool("ready")});
        const Json& rq = d["request"];
        if (rq.isObject()) {
            p.request = rq.getStr("request");
            p.requestQueue = rq.getStr("queue");
            p.requestState = rq.getStr("state");
            // The leader queued the party: adopt the request so pollMatch() follows it on this member too.
            if (!p.request.empty() && p.request != match_.request) {
                MatchStatus m;
                m.request = p.request;
                m.queue = p.requestQueue;
                m.state = p.requestState;
                match_ = std::move(m);
            }
        }
    }
    party_ = std::move(p);
}

void OnlineClient::partyCall(const std::string& path, Json body, Done done) {
    call("POST", path, &body, [this, done = std::move(done)](Reply r) {
        if (r.ok()) applyParty(r.data);
        if (done) done(r);
    });
}

namespace {
Json compatBody(const std::string& compatibilityKey) {
    Json b = Json::object();
    if (!compatibilityKey.empty()) b.set("compatibilityKey", Json::string(compatibilityKey));
    return b;
}
Json accountBody(const std::string& account) {
    Json b = Json::object();
    b.set("account", Json::string(account));
    return b;
}
} // namespace

void OnlineClient::createParty(const std::string& compatibilityKey, Done done) { partyCall("/v1/party", compatBody(compatibilityKey), std::move(done)); }
void OnlineClient::joinParty(const std::string& code, const std::string& compatibilityKey, Done done) {
    Json b = compatBody(compatibilityKey);
    b.set("code", Json::string(code));
    partyCall("/v1/party/join", std::move(b), std::move(done));
}
void OnlineClient::setPartyReady(const std::string& compatibilityKey, Done done) { partyCall("/v1/party/ready", compatBody(compatibilityKey), std::move(done)); }
void OnlineClient::leaveParty(Done done) { partyCall("/v1/party/leave", Json::object(), std::move(done)); }
void OnlineClient::kickFromParty(const std::string& account, Done done) { partyCall("/v1/party/kick", accountBody(account), std::move(done)); }
void OnlineClient::promoteInParty(const std::string& account, Done done) { partyCall("/v1/party/promote", accountBody(account), std::move(done)); }
void OnlineClient::newPartyCode(Done done) { partyCall("/v1/party/code", Json::object(), std::move(done)); }
void OnlineClient::refreshParty(Done done) {
    call("GET", "/v1/party", nullptr, [this, done = std::move(done)](Reply r) {
        if (r.ok()) applyParty(r.data);
        if (done) done(r);
    });
}

void OnlineClient::partyVoiceTicket(std::function<void(const Reply&, const VoiceTicket&)> done) {
    Json b = Json::object();
    call("POST", "/v1/party/voice", &b, [done = std::move(done)](Reply r) {
        VoiceTicket t;
        if (r.ok()) {
            t.party = r.data.getStr("party");
            t.room = r.data.getStr("room");
            t.relay = r.data.getStr("relay");
            t.ticket = r.data.getStr("ticket");
            t.expiresInSec = int(replyInt(r.data, "expiresInSec"));
            if (!t.decode()) { r.status = 502; r.code = "invalid"; r.detail = "the online server sent an unreadable voice ticket"; }
        }
        if (done) done(r, t);
    });
}

std::optional<net::ClientTicket> OnlineClient::matchTicket() const {
    if (match_.state != "matched" || match_.ticket.empty()) return std::nullopt;
    return net::ClientTicket::decode(match_.ticket);
}

meta::RemoteBackend::Transport OnlineClient::metaTransport() {
    return [this](const meta::ServiceRequest& req, meta::Backend::Callback cb) {
        Json b = Json::object();
        b.set("service", Json::string(req.service));
        b.set("action", Json::string(req.action));
        b.set("operation", Json::string(req.operation));
        b.set("arguments", req.arguments);
        // Runs in this client's pump(); RemoteBackend queues it again for its own pump on the same thread.
        call("POST", "/rpc", &b, [cb = std::move(cb)](Reply r) {
            if (r.status == 0 || r.status >= 500) { cb(meta::transportFailure(r.detail)); return; }
            meta::ServiceReply out;
            if (!r.ok()) { out.result = {meta::Code::Denied, r.detail}; cb(out); return; }
            out.result = {meta::Code(replyInt(r.data, "code", int64_t(meta::Code::Invalid))), r.data.getStr("detail")};
            out.data = r.data["data"].isObject() ? r.data["data"] : Json::object();
            cb(out);
        });
    };
}

} // namespace aiverse::online
