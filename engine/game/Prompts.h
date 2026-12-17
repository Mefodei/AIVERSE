// Prompts (agent-gta2): choice menus that simulation scripts show to a player: a talk with a passer-by, an offer,
// a question. rules "prompts": true (docs/prompts.md).
//
// A script opens a prompt for a player (prompt.show: an id, a title, lines of text, options). The client shows it
// and sends kCmdPrompt with the option picked; the prompt closes and the game's global on_prompt(player,
// "<id>:<option>") runs. kCmdPrompt with -1 is the "interact" key with no prompt open: on_interact(player, "").
// Each seat has a SidePrompt. PromptStore holds the ordered pick log. Both are hashed and saved.
#pragma once
#include <cstdint>
#include <optional>
#include "../sim/SystemAccess.h"
#include <string>
#include <vector>
#include "../core/ECS.h"
#include "../data/Json.h"

namespace aiverse { class Simulation; class Hasher; class Archive; struct Command; }

namespace aiverse::game {

class GameCore;

struct Prompt {
    std::string id, title;
    std::vector<std::string> lines, options;
    bool open() const { return !id.empty(); }
};

// What a player answered this tick (option from 1), or that he pressed the interact key with nothing open
// (option 0, empty id). Native modules read these in their tick; the list is replaced every tick that has answers.
struct PromptPick {
    uint32_t tick = 0;
    uint8_t player = 0;
    std::string id;
    int32_t option = 0;
};

// Per-side open prompt: a component on the seat entities (ECS-only E1.4), see sideOf<SidePrompt>().
struct SidePrompt {
    Prompt prompt;
};
struct PromptStore {
    std::vector<PromptPick> picks; // of the tick they carry
};

constexpr int64_t kPromptInteract = -1;

// Prompts as data and systems (ECS-only E3.1; formerly the Prompts host object): the PromptStore resource exists
// only in games with rules "prompts", the open prompts are SidePrompt components on the seats.
void setupPrompts(Simulation& sim, const Json& rulesJson);
PromptStore* promptStore(Simulation& sim);                 // null: the game has no prompts
// The command phase consumes the selection before invoking Lua. A value
// owns its text so opening a new prompt cannot invalidate it.
SystemAccess promptCommandAccess();
struct PromptInvocation {
    const char* function;
    std::string argument;
};
std::optional<PromptInvocation> consumePrompt(Simulation& sim, const Command& cmd);
// ABI v2 compatibility for native clients calling the original entry point.
bool promptCommand(Simulation& sim, GameCore& m, const Command& cmd);   // true: kCmdPrompt handled
void hashPrompts(Simulation& sim, Hasher& h);
void ioPrompts(Simulation& sim, Archive& a);
const Prompt* promptOf(Simulation& sim, uint8_t player);   // the open prompt, or null
std::vector<PromptPick> promptPicks(Simulation& sim);       // this tick's answers and interact presses (for native modules)
// simulation code only
bool showPrompt(Simulation& sim, uint8_t player, Prompt p); // false: bad player, empty id, no options, too long
void closePrompt(Simulation& sim, uint8_t player);

} // namespace aiverse::game
