// The online backend for a game's UI Lua (docs/online-backend.md#lua): an OnlineHost owns the OnlineClient of a game
// client, keeps the session and the device secret in the player's data folder, polls matchmaking and hands a found
// match's ticket to the game (net::joinBattle). openOnlineLua() adds the `online` table:
//
//   online.available()                         true when game.json has online.url
//   online.account()                           {account, name, display, guest} or nil
//   online.signIn([fn])                        guest account bound to this device (created on first use)
//   online.register(name, password [, fn])     name + password; links the signed-in guest (same account)
//   online.login(name, password [, fn])  online.logout([fn])
//   online.saves(fn)                           {saves = {{slot, revision, size, numericMode, label, updated}, ...}}
//   online.save(slot, data [, {label=, revision=}] [, fn])   revision defaults to the last one this client saw
//   online.load(slot, fn)                      fn{ok, data, revision, numericMode, ...}; code "numeric_mode" when
//                                              this build cannot read the save
//   online.uploadMatch(slot [, fn])  online.downloadMatch(slot [, fn])   match_files saves <-> cloud slot "match-<slot>"
//   online.leaderboard(board [, limit], fn)    {entries = {{rank, display, score}, ...}, me = ...}
//   online.submitScore(board, score [, fn])    only boards with clientScores; game servers report results instead
//   online.queue(queue [, {map=, autoJoin=}] [, fn])   matchmaking; "matched" event, then game.joinBattle(ticket)
//   online.match()  online.cancel([fn])  online.rating(queue, fn)  online.compatKey([map])
//   online.party()                             {party, leader, code, maxSize, voice, members = {{account, display,
//                                              leader, ready}, ...}, request = {request, queue, state}} or nil
//   online.setPartyListing(queue [, fn])  -- leader, "" to unlist
//   online.browseRooms(queue [, {map=}] [, fn])  online.enterRoom(room [, {map=}] [, fn])
//   online.createParty([{map=}] [, fn])  online.joinParty(code [, {map=}] [, fn])  online.leaveParty([fn])
//   online.kick(account [, fn])  online.promote(account [, fn])  online.newPartyCode([fn])   (leader only)
//   online.partyVoice(fn)                      {relay, room, expiresInSec}: the party's voice room (the client joins
//                                              it by itself when game.json voice is on; this is for custom UI)
//   The leader's online.queue() queues the whole party; members get the same "queue" / "matched" events.
//
// Every callback gets one table: ok, status, code, detail and the reply fields. The host also emits game.on("online",
// fn) events: {event = "session" | "queue" | "matched" | "joinFailed" | "party", ...}. Host / UI thread only, never
// the sim.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "Online.h"

typedef struct lua_State lua_State;

namespace aiverse::online {

struct OnlineHostConfig {
    std::string url;                 // game.json online.url
    std::string gameId, appVersion;  // game.json id / version
    uint32_t protocol = 1;           // game.json online.protocol: the game's own network protocol number
    std::string map;                 // game.json online.map: default map id of the compatibility key
    bool autoJoin = true;            // join the battle as soon as a match is found
    bool partyVoice = true;          // game.json online.partyVoice: join the party's voice room (needs game.json voice)
    std::string storageDir;          // player data folder for the session and device secret
};
// The "online" block of game.json; nullopt without online.url. Throws std::runtime_error with a readable message
// for an invalid block (http:// outside localhost, wrong types).
std::optional<OnlineHostConfig> onlineConfigFromManifest(const Json& game, const std::string& storageDir);

class OnlineHost {
public:
    explicit OnlineHost(OnlineHostConfig cfg, Transport transport = platformTransport());
    OnlineClient& client() { return client_; }
    const OnlineHostConfig& config() const { return cfg_; }
    std::string compatKey(const std::string& map = {}) const;
    std::string deviceSecret();                  // read or create <storageDir>/online-device.txt

    // Game hooks (set by the game client).
    std::function<void(const char* name, const Json& event)> emit;                     // game.on(name, fn)
    std::function<bool(const std::string& ticket, const std::string& compatKey, std::string* why)> joinBattle;
    std::function<std::string(const std::string& slot)> matchSavePath;                 // match_files save path
    // Party voice: called with the party's voice ticket when the player is in a party on a server with voice (again
    // before it expires), and with nullptr when the party is gone. The game client connects its voice relay client.
    std::function<void(const VoiceTicket* ticket)> partyVoice;

    // Returns the current hosted match ID while reconnecting or probing a quiet managed relay.
    std::function<uint64_t()> lostBattle;
    uint32_t recoveryTick = 0;
    uint64_t recoveryHash = 0;
    bool managedLockstep = false;
    void update(double dt);                      // pump + matchmaking poll; call every frame on the UI thread
    // Last revision this client saw per slot (online.save without an explicit revision).
    int64_t knownRevision(const std::string& slot) const;
    void noteRevision(const std::string& slot, int64_t revision);

private:
    void saveSession(const Session& s);
    void updateParty(double dt);
    void partyChanged();
    OnlineHostConfig cfg_;
    OnlineClient client_;
    std::map<std::string, int64_t> revisions_;
    double pollIn_ = 0;
    bool polling_ = false, immediatePoll_ = false;
    bool joinOnMatch_ = true;
    std::string queueCompat_;
    // pollMatch updates MatchStatus before the callback. Compare with the
    // ticket actually used, including across waiting and late HTTP replies.
    std::string joinedRequest_, joinedTicket_;
    std::string partyCompat_;            // compatibility key this member sent with createParty / joinParty
    double partyIn_ = 0, voiceRenewIn_ = 0;
    bool partyPolling_ = false, voiceFetching_ = false, partyChecked_ = false;
    std::string partySeen_;              // last emitted party state (change detection)
    std::string voiceParty_;             // party whose voice ticket the game holds
    friend struct OnlineLuaApi;
};

// Adds the `online` global; `alive` turning false (Lua state closed) drops pending callbacks.
void openOnlineLua(lua_State* L, OnlineHost& host, std::shared_ptr<bool> alive);

} // namespace aiverse::online
