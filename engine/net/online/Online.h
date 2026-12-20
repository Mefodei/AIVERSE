// Client of the online backend (docs/online-backend.md): accounts, cloud saves, leaderboards and matchmaking over
// HTTPS/JSON against tools/online/server.py or any server that speaks the same protocol.
//
//   online::OnlineClient online("https://play.example.com");          // platform HTTP stack (pack::httpRequest)
//   online.onSession = [&](const online::Session& s) { secureStore(s.toJson()); };   // the token is a secret
//   online.signInGuest(deviceSecret, [](const online::Reply& r) { ... });
//   online.storeSave(save, done);  online.loadSave("slot1", loaded);  online.joinQueue("duel", compatKey, done);
//   every frame: online.pump();    // completions run here, on the owning (UI / host) thread
//
// What it composes: matchmaking hands out the sealed match tickets of engine/net/MatchTicket.h, which the game passes
// to net::joinBattle() (engine/net/BattleJoin.h); leaderboards and the rest of the meta game are the meta service
// (engine/meta), reachable through metaTransport() with the same session. Cloud saves carry the numeric-mode mark of the
// build that wrote them (engine/core/NumericMode.h); loadSave() refuses a save this build cannot read.
//
// Host code only: never call from simulation ticks; nothing here touches ECS state. No threads of its own.
// Network I/O and control code: no bulk computation, so no GPU twin (docs/online-backend.md).
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/core/NumericMode.h"
#include "engine/data/Json.h"
#include "engine/meta/Protocol.h"
#include "engine/net/MatchTicket.h"
#include "engine/pack/http/HttpRequest.h"

namespace aiverse::online {

// One finished request. status 0: no HTTP answer (code "transport"); otherwise the server's status and, for errors,
// its machine-readable code ("session", "conflict", "numeric_mode", "name_taken", "throttled", ...).
struct Reply {
    int status = 0;
    std::string code, detail;
    Json data = Json::object();
    bool ok() const { return status >= 200 && status < 300; }
};
using Done = std::function<void(const Reply&)>;

// An integer field of a server reply. Replies are untrusted: a number Json::integer() refuses (an exponent such as
// 1e2, or a literal outside int64) reads as `def` instead of throwing out of the pump() that runs the completions.
inline int64_t replyInt(const Json& j, const char* key, int64_t def = 0) {
    try { return j.getInt(key, def); } catch (const JsonError&) { return def; }
}

// How requests leave the process. The default is the platform HTTP stack; tests and hosts with their own networking
// pass another (completion may be called from any thread: OnlineClient queues it for pump()).
using Transport = std::function<void(const pack::HttpCall&, std::function<void(pack::HttpReply)>)>;
Transport platformTransport();

struct Session {
    std::string account, name, display, token;
    bool guest = false;
    int64_t expires = 0;                         // unix seconds
    bool valid() const { return !token.empty(); }
    Json toJson() const;                         // to persist in the host's secure storage
    static Session fromJson(const Json& j);
};

struct CloudSave {
    std::string slot;
    int64_t revision = 0;                        // storeSave: the revision this save replaces (0 = new slot)
    std::string data;                            // the game's save bytes
    NumericMode numericMode = kNumericMode;      // of the build that wrote `data`
    uint32_t format = 0;                         // the game's save format version
    std::string build, label, sha256;
    int64_t updated = 0;
    uint64_t size = 0;
};

// The save-mode rule of engine/core/Archive.h: a build reads saves of its own mode, and a float build also reads
// deterministic saves (Q47.16 converts exactly); a deterministic build refuses float saves.
bool saveReadable(NumericMode saved, NumericMode build = kNumericMode, std::string* why = nullptr);

// Header of a Simulation::serialize() save: format version and numeric mode (versions before 15 are deterministic).
struct SaveHeader {
    uint32_t version = 0;
    NumericMode numericMode = NumericMode::Deterministic;
};
std::optional<SaveHeader> inspectSimulationSave(std::string_view bytes);
// A CloudSave for a Simulation save: format and numeric mode from its header, build from the caller.
std::optional<CloudSave> cloudSaveFromSimulation(std::string slot, std::string bytes, std::string build = {}, std::string label = {});

struct MatchStatus {
    std::string request, queue, state;           // state: "" | waiting | matched | cancelled | expired
    std::string match, server, ticket;           // when matched (ticket: ClientTicket::encode(), a secret)
    int slot = 0, team = 0, waitedSec = 0, inQueue = 0;
    Json players = Json::array();                // [{slot, team, display}]
};

// A party: players who queue together (the leader queues, all are seated on one team) and share a voice room.
struct PartyMember {
    std::string account, display;
    bool leader = false, ready = false;          // ready: the member's build sent its compatibility key
};
struct PartyStatus {
    std::string party, leader, code;             // code: what the leader shares so friends can join
    std::string listingRoom, listingQueue;       // both empty for an unlisted party
    int maxSize = 0;
    bool voice = false;                          // the server issues party voice tickets
    std::vector<PartyMember> members;
    std::string request, requestQueue, requestState;   // the party's matchmaking request for this member
    bool inParty() const { return !party.empty(); }
};
// Voice ticket for the party's room on the standalone voice relay (engine/voice/VoiceRelayServer.h): pass decode() to
// voice::VoiceRelayClient(net::connectSecure(ticket)). The ticket is a secret of this account.
struct VoiceTicket {
    std::string party, room, relay, ticket;
    int expiresInSec = 0;
    std::optional<net::ClientTicket> decode() const { return net::ClientTicket::decode(ticket); }
};

class OnlineClient {
public:
    explicit OnlineClient(std::string baseUrl, Transport transport = platformTransport());
    ~OnlineClient();
    OnlineClient(const OnlineClient&) = delete;
    OnlineClient& operator=(const OnlineClient&) = delete;

    const std::string& baseUrl() const { return base_; }
    // Called after every sign-in / register / logout / rejected session, on the owning thread: persist or wipe it.
    std::function<void(const Session&)> onSession;

    // --- accounts
    void setSession(Session s) { session_ = std::move(s); }
    const Session& session() const { return session_; }
    bool signedIn() const { return session_.valid(); }
    static std::string newDeviceSecret();        // 43 random base64url characters; keep it on the device
    void signInGuest(const std::string& deviceSecret, Done done = {});
    // Creates a name + password account, or links the signed-in guest to it (same account id, saves and ratings).
    void registerAccount(const std::string& name, const std::string& password, Done done = {});
    void login(const std::string& name, const std::string& password, Done done = {});
    void logout(Done done = {});
    void me(Done done);

    // --- cloud saves
    void listSaves(Done done);
    // Reply.code "numeric_mode" (status 200 kept) when this build cannot read the stored save; the CloudSave still
    // carries its metadata so the game can explain it.
    void loadSave(const std::string& slot, std::function<void(const Reply&, const CloudSave&)> done);
    // save.revision is the revision being replaced (0 for a new slot). A conflict answers 409 with data.current.
    void storeSave(const CloudSave& save, Done done = {});
    void deleteSave(const std::string& slot, int64_t revision, Done done = {});

    // --- leaderboards (the meta service's boards)
    void leaderboard(const std::string& board, int limit, Done done);
    // Only for boards whose server config allows client scores; game servers submit with an authority credential.
    void submitScore(const std::string& board, int64_t score, const std::string& operation, Done done = {});

    // --- matchmaking
    // compatibilityKey: net::compatibilityKey(appVersion, protocol, mapId) of this build ("|numeric:float" in a float
    // build, which lockstep queues refuse with code "numeric_mode").
    // Trusted Online service only. Probe before ready/join. Queueing remains possible on failure.
    void probeRegions(const std::string& queue, Done done = {});
    void joinQueue(const std::string& queue, const std::string& compatibilityKey, Done done = {});
    void pollMatch(Done done = {});              // call every 1-3 s while match().state == "waiting"
    void cancelMatch(Done done = {});
    void rating(const std::string& queue, Done done);
    const MatchStatus& match() const { return match_; }
    std::optional<net::ClientTicket> matchTicket() const;

    // --- parties (online.json "parties"). compatibilityKey as for joinQueue: the leader can queue the party only
    // when every member's build has the leader's key (code "party_not_ready" lists the others).
    void createParty(const std::string& compatibilityKey, Done done = {});
    void joinParty(const std::string& code, const std::string& compatibilityKey, Done done = {});
    // Public discovery is opt-in. The leader lists for a queue or passes "" to unlist.
    // Browse does not change membership. Reply.data["rooms"] contains public summaries only.
    void setPartyListing(const std::string& queue, Done done = {});
    void browseRooms(const std::string& queue, const std::string& compatibilityKey, Done done);
    void enterRoom(const std::string& room, const std::string& compatibilityKey, Done done = {});
    void setPartyReady(const std::string& compatibilityKey, Done done = {});
    void leaveParty(Done done = {});
    void kickFromParty(const std::string& account, Done done = {});      // leader only
    void promoteInParty(const std::string& account, Done done = {});     // leader only: hand the lead over
    void newPartyCode(Done done = {});                                   // leader only: the old code stops working
    // Re-reads the party (members, leader). When the leader has queued the party it also adopts this member's
    // request, so pollMatch() / match() / matchTicket() work for every member. Call every 2-5 s while in a party.
    void refreshParty(Done done = {});
    const PartyStatus& party() const { return party_; }
    // A ticket for the party's voice room (code "disabled" when the server has no voice relays).
    void partyVoiceTicket(std::function<void(const Reply&, const VoiceTicket&)> done);

    // The meta service's /rpc with this session, for meta::RemoteBackend / meta::Client (profiles, economy, chat ...).
    meta::RemoteBackend::Transport metaTransport();

    void pump();                                 // runs finished requests' callbacks on this thread
    size_t pending() const;

private:
    struct Queue;
    void call(const std::string& method, const std::string& path, const Json* body, std::function<void(Reply)> done);
    void authCall(const std::string& path, Json body, Done done);
    void applyMatch(const Json& data);
    void applyParty(const Json& data);
    void partyCall(const std::string& path, Json body, Done done);
    std::string base_;
    Transport transport_;
    Session session_;
    MatchStatus match_;
    PartyStatus party_;
    std::shared_ptr<Queue> queue_;
};

} // namespace aiverse::online
