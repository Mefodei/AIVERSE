#include "Native.h"
#include <cstdio>
#include "GameCore.h"
#include "Internal.h"
#include "NativeLua.h"
#include <set>
#include <stdexcept>

namespace aiverse::game {
namespace {
// Shared by registration, offer and replay. Do not construct the broad
// legacy fallback for a module that supplied a declaration.
SystemAccess tickDependencies(const NativeModule& module) {
    SystemAccess access = module.tickAccess() ? *module.tickAccess() : nativeOpsAccess(NativeOps::All);
    access.writeResource<NativeStore>().hasOrderedEffects();
    return access;
}
void hashState(Hasher& h, const NativeState& s) {
    h.u32(uint32_t(s.values.size()));
    for (const auto& [key, value] : s.values) { h.str(key); h.i64(value); }
    h.u32(uint32_t(s.arrays.size()));
    for (const auto& [key, values] : s.arrays) {
        h.str(key); h.u32(uint32_t(values.size()));
        for (auto v : values) h.i64(v);
    }
}
}
void openNativeLua(lua_State* L, const Json& rules, const std::vector<NativeDefinition>& definitions) {
    if (!rules.has("nativeModules") || !rules["nativeModules"].isArray()) return;
    for (const auto& item : rules["nativeModules"].items()) {
        if (!item.isObject()) continue;
        const std::string id = item.getStr("id");
        for (const auto& d : definitions) if (d.id == id && d.create) {
            if (auto instance = d.create()) instance->openLua(L);
            break;
        }
    }
}
void NativeModules::load(GameCore& rts, Simulation& sim, const Json& rules,
                         const std::vector<NativeDefinition>& definitions) {
    entries_.clear();
    hooks_ = 0;
    if (!rules.has("nativeModules")) return;
    const auto& list = rules["nativeModules"];
    if (!list.isArray()) throw std::runtime_error("nativeModules: expected an array");
    std::set<std::string> ids;
    std::set<uint16_t> commands;
    for (const auto& item : list.items()) {
        const std::string id = item.getStr("id");
        if (!item.isObject() || id.empty()) throw std::runtime_error("nativeModules: expected object with id");
        if (!ids.insert(id).second) throw std::runtime_error("native module '" + id + "': duplicate id");
        const NativeDefinition* def = nullptr;
        for (const auto& d : definitions) if (d.id == id) {
            if (def) throw std::runtime_error("native module '" + id + "': duplicate factory");
            def = &d;
        }
        if (!def || !def->create) {
            std::string have;
            for (const auto& d : definitions) have += (have.empty() ? "" : ", ") + d.id;
            throw std::runtime_error("native module '" + id + "': not compiled into this build (compiled: " +
                                     (have.empty() ? std::string("none") : have) +
                                     "); rebuild the engine with -DAIVERSE_CONTENT_DIR=<project folder> so it compiles <project>/native, "
                                     "then open the project in that editor (docs/native-modules.md)");
        }
        Json config = item.has("config") ? item["config"] : Json::object();
        if (!config.isObject()) throw std::runtime_error("native module '" + id + "': config must be an object");
        // One command type per module, with param/flags for module-specific actions.
        int64_t command = item.getInt("command");
        if (item.has("command") && (!item["command"].isNumber() || command < 32768 || command > 65535 ||
                                    item["command"].fx() != Real::fromInt(command)))
            throw std::runtime_error("native module '" + id + "': command must be an integer in [32768, 65535]");
        if (command == 0xF100 || command == 0xF101)   // engine/net/HeroInput.h: kCmdDirectControl / kCmdDirectControlAbility
            throw std::runtime_error("native module '" + id + "': commands 61696 and 61697 (0xF100, 0xF101) are the top-down hero commands");
        if (command && !commands.insert(uint16_t(command)).second)
            throw std::runtime_error("native module '" + id + "': duplicate command");
        auto instance = def->create();
        if (!instance) throw std::runtime_error("native module '" + id + "': factory returned null");
        if (!instance->typed() && !instance->setup)
            throw std::runtime_error("native module '" + id + "': no setup registered");
        entries_.push_back({id, config.dump(-1), def->version, uint16_t(command), std::move(instance)});
    }
    if (entries_.empty()) return;
    hooks_ = 0;
    for (auto& e : entries_) hooks_ |= e.instance->hooks();
    // Keep legacy indices stable in mixed matches. A typed-only match has no NativeStore.
    NativeStore* legacy = nullptr;
    for (const auto& e : entries_) if (!e.instance->typed()) {
        legacy = &sim.world().setResource<NativeStore>();
        legacy->modules.resize(entries_.size());
        break;
    }
    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& e = entries_[i];
        const Json config = Json::parse(e.config);
        if (const auto* system = e.instance->typed()) system->init_(sim, config);
        else e.instance->setup(rts, sim, legacy->modules[i], config);
        sim.world().flush();
    }
    // LivePatch field writers declared by the modules (built-in GameCore fields were registered first and win).
    for (size_t i = 0; i < entries_.size(); ++i) {
        std::vector<NativeModule::LiveEditDecl> fields;
        entries_[i].instance->liveEditFields(fields);
        for (auto& f : fields) {
            LiveEditField field{f.component, f.field, f.title, f.kind,
                [this, &rts, i, component = f.component, name = f.field](Simulation& s, Entity e, std::span<const int64_t> v) {
                    auto* store = s.world().resource<NativeStore>();
                    if (!store || i >= store->modules.size() || i >= entries_.size()) return false;
                    return entries_[i].instance->liveEditWrite(rts, s, store->modules[i], e, component, name, v);
                },
                [this, i, component = f.component, name = f.field](const Simulation& s, Entity e, std::vector<int64_t>& out) {
                    const auto* store = s.world().resourceConst<NativeStore>();
                    if (!store || i >= store->modules.size() || i >= entries_.size()) return false;
                    return entries_[i].instance->liveEditRead(s, store->modules[i], e, component, name, out);
                }};
            if (!sim.registerLiveEditField(std::move(field)))
                throw std::runtime_error("native module '" + entries_[i].id + "': live edit field " + f.component + "." +
                                         f.field + " is invalid or already registered");
        }
    }
    // LivePatch configuration reload (Stage 33): target native:<id> for modules that opt in with liveConfig.
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (!entries_[i].instance->liveConfigSupported()) continue;
        LiveDataOwner owner;
        owner.target = "native:" + entries_[i].id;
        owner.title = "Native module " + entries_[i].id + " configuration";
        owner.maxBytes = 64u * 1024u;
        owner.save = [this, i](const Simulation&) { return entries_[i].config; };
        // Pure: the module validates against a copy of its NativeState (liveConfig with migrate = true on the copy).
        owner.fold = [this, &rts, i](const Simulation& s, const std::string& state, std::string_view payload,
                                     std::string& next, std::string* why) {
            try {
                const Json j = Json::parse(std::string(payload));
                if (!j.isObject()) { if (why) *why = "config must be a JSON object"; return false; }
                const auto* store = s.world().resourceConst<NativeStore>();
                if (!store || i >= store->modules.size()) { if (why) *why = "module state missing"; return false; }
                NativeState probe = store->modules[i];
                if (!entries_[i].instance->liveConfig(rts, const_cast<Simulation&>(s), probe, Json::parse(state), j, true)) {
                    if (why) *why = "native module '" + entries_[i].id + "' refused the config";
                    return false;
                }
                next = j.dump(-1);
                return true;
            } catch (const std::exception& e) { if (why) *why = e.what(); return false; }
        };
        owner.install = [this, &rts, i](Simulation& s, const std::string& state, bool live) {
            auto* store = s.world().resource<NativeStore>();
            if (!store || i >= store->modules.size()) return false;
            if (!entries_[i].instance->liveConfig(rts, s, store->modules[i], Json::parse(entries_[i].config),
                                                  Json::parse(state), live))
                return false;
            entries_[i].config = state;
            return true;
        };
        if (!liveEditName(owner.target) || !sim.registerLiveData(std::move(owner)))
            throw std::runtime_error("native module '" + entries_[i].id + "': live config target is invalid");
    }
    // Stage 35: code:<id> — swap the module's code version (desktop Debug hot reload; elsewhere only "static" exists).
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].instance->typed()) continue;
        entries_[i].code["static"] = entries_[i].instance;
        LiveDataOwner owner;
        owner.target = "code:" + entries_[i].id;
        owner.title = "Native module " + entries_[i].id + " code";
        owner.maxBytes = 256;
        owner.save = [this, i](const Simulation&) { return entries_[i].codeHash; };
        owner.fold = [this, &rts, i](const Simulation& s, const std::string&, std::string_view payload,
                                     std::string& next, std::string* why) {
            auto fail = [&](const std::string& r) { if (why) *why = r; return false; };
            Json j;
            try { j = Json::parse(std::string(payload)); } catch (const std::exception& e) { return fail(e.what()); }
            if (!j.isObject() || j.size() != 1 || !j["code"].isString()) return fail("payload: {\"code\":\"<sha256>|static\"}");
            const std::string hash = j["code"].str();
            const auto it = entries_[i].code.find(hash);
            if (it == entries_[i].code.end()) return fail("code version " + hash + " is not loaded in this build");
            if (entries_[i].luaSource != "static") return fail("the Lua twin is active: send lua:" + entries_[i].id + " static first");
            if (!compatibleNativeCode(*entries_[i].code.at("static"), *it->second)) return fail("code version changes tick access, hooks, live edit fields or config reload support");
            const auto* store = s.world().resourceConst<NativeStore>();
            if (!store || i >= store->modules.size()) return fail("module state missing");
            NativeState probe = store->modules[i];
            if (!it->second->adoptState(rts, const_cast<Simulation&>(s), probe)) return fail("the new code refuses the current state");
            next = hash;
            return true;
        };
        owner.install = [this, &rts, i](Simulation& s, const std::string& state, bool live) {
            const auto it = entries_[i].code.find(state);
            auto* store = s.world().resource<NativeStore>();
            if (it == entries_[i].code.end() || !store || i >= store->modules.size()) return false;
            if (live) {
                NativeState probe = store->modules[i];
                if (!it->second->adoptState(rts, s, probe)) return false;
                store->modules[i] = std::move(probe);
            }
            entries_[i].codeHash = state;
            relink(i);
            return true;
        };
        if (!sim.registerLiveData(std::move(owner)))
            throw std::runtime_error("native module '" + entries_[i].id + "': code target is invalid");
    }
#if !defined(AIVERSE_GAME_NO_USER_SCRIPTS)
    // Stage 39: lua:<id> — run the module's Lua twin instead of its C++ hooks (Debug builds that cannot load code).
    // Payload: the whole twin source, or "static" for the C++ hooks again. The source travels in the reload command,
    // so replays and save states carry it.
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].instance->typed()) continue;
        LiveDataOwner owner;
        owner.target = "lua:" + entries_[i].id;
        owner.title = "Native module " + entries_[i].id + " Lua twin";
        owner.maxBytes = 256u * 1024u;
        owner.save = [this, i](const Simulation&) { return entries_[i].luaSource; };
        owner.fold = [this, &rts, i](const Simulation& s, const std::string&, std::string_view payload,
                                     std::string& next, std::string* why) {
            const std::string source(payload);
            if (source == "static") { next = source; return true; }
            if (entries_[i].codeHash != "static") {
                if (why) *why = "a desktop code version is active: send code:" + entries_[i].id + " static first";
                return false;
            }
            auto twin = luaTwinFor(i, source, why);
            if (!twin) return false;
            const auto* store = s.world().resourceConst<NativeStore>();
            if (!store || i >= store->modules.size()) { if (why) *why = "module state missing"; return false; }
            NativeState probe = store->modules[i];
            if (!twin->adoptState(rts, const_cast<Simulation&>(s), probe)) {
                if (why) *why = "the module refuses the current state";
                return false;
            }
            next = source;
            return true;
        };
        owner.install = [this, i](Simulation&, const std::string& state, bool) {
            if (state != "static" && !luaTwinFor(i, state, nullptr)) return false;
            entries_[i].luaSource = state;
            relink(i);
            return true;
        };
        if (!sim.registerLiveData(std::move(owner)))
            throw std::runtime_error("native module '" + entries_[i].id + "': lua target is invalid");
    }
#endif
    // Player mods (docs/mods.md): the mod loader writes "modTwin" (a mod's Lua twin of this module) into the composed
    // rules, so the twin is part of the game data that replays, saves and peers compare. A twin that does not compile
    // or refuses the module's state is skipped and the C++ hooks run; the reason goes to the log.
    for (const auto& item : rules["nativeModules"].items()) {
        const std::string source = item["modTwin"].str();
        if (source.empty()) continue;
        const std::string id = item.getStr("id");
        for (size_t i = 0; i < entries_.size(); ++i) {
            if (entries_[i].id != id) continue;
#if defined(AIVERSE_GAME_NO_USER_SCRIPTS)
            std::fprintf(stderr, "[mods] native module '%s': this build has no simulation Lua, the mod's logic is ignored\n", id.c_str());
#else
            std::string why;
            if (entries_[i].instance->typed()) {
                std::fprintf(stderr, "[mods] native system '%s' uses typed ECS state, legacy twin skipped\n", id.c_str());
                break;
            }
            auto twin = luaTwinFor(i, source, &why);
            NativeState probe = sim.world().resourceConst<NativeStore>()->modules[i];
            if (twin && !twin->adoptState(rts, sim, probe)) { twin = nullptr; why = "the twin refuses the module's state"; }
            if (!twin) { std::fprintf(stderr, "[mods] native module '%s': mod logic skipped: %s\n", id.c_str(), why.c_str()); break; }
            entries_[i].luaSource = source;
            relink(i);
            std::fprintf(stderr, "[mods] native module '%s' runs the logic of a mod\n", id.c_str());
#endif
            break;
        }
    }
    // One system per module, in rules.json order (the same order tick() used): declared when the module declares
    // tickAccess(). The instance is looked up at run time, so a code or Lua twin swap (relink) needs no new system.
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (const auto* system = entries_[i].instance->typed()) {
            if (!system->step_) continue;
            auto access = *entries_[i].instance->tickAccess();
            access.name = "native." + entries_[i].id;
            sim.addSystem(std::move(access), system->step_);
            continue;
        }
        const auto run = [this, &rts, i](Simulation& s) {
            entries_[i].instance->tick(rts, s, s.world().resource<NativeStore>()->modules[i]);
        };
        // Declared at load: a code version or Lua twin swapped in later keeps this declaration (twins copy it).
        auto access = tickDependencies(*entries_[i].instance);
        access.name = "native." + entries_[i].id;
        sim.addSystem(std::move(access), run);
    }
}

SystemAccess nativeOpsAccess(NativeOps ops) {
    SystemAccess a;
    if (has(ops, NativeOps::Match)) a.write<PlayerInfo>().readResource<PlayerRoster>().writeResource<GameState, SettlerRoads, LaneNetwork, DungeonRooms, ResurfaceQueue, TriggerState>();
    if (has(ops, NativeOps::Economy)) a.write<PlayerEconomy>().readResource<SideRoster>();
    if (has(ops, NativeOps::Units)) a.read<Unit, Owner, Transform>();
    if (has(ops, NativeOps::World))
        for (const char* system : {"orders", "scripts", "triggers", "weapons", "projectiles", "death"})
            a.include(coreSystemAccess(system));
    a.writeResource<NativeStore>().hasOrderedEffects();
    return a;
}
std::shared_ptr<NativeModule> NativeModules::luaTwinFor(size_t i, const std::string& source, std::string* why) {
    auto& e = entries_[i];
    const auto base = e.code.at(e.codeHash);
    if (const auto it = e.luaCache.find(source); it != e.luaCache.end() && &luaTwinBase(*it->second) == base.get())
        return it->second;
    auto twin = makeLuaTwin(base, e.id, source, why);
    if (!twin) return nullptr;
    if (e.luaCache.size() >= 16) {   // keep the active twin, drop the rest
        std::shared_ptr<NativeModule> active;
        if (const auto it = e.luaCache.find(e.luaSource); it != e.luaCache.end()) active = it->second;
        e.luaCache.clear();
        if (active) e.luaCache.emplace(e.luaSource, std::move(active));
    }
    e.luaCache[source] = twin;
    return twin;
}
void NativeModules::relink(size_t i) {
    auto& e = entries_[i];
    std::shared_ptr<NativeModule> twin;
    if (e.luaSource != "static") twin = luaTwinFor(i, e.luaSource, nullptr);
    e.instance = twin ? twin : e.code.at(e.codeHash);
}
uint64_t NativeModules::luaTwinErrors(const std::string& id, std::string* last) const {
    for (const auto& e : entries_)
        if (e.id == id) {
            const auto status = luaTwinStatus(*e.instance);
            if (last) *last = status.lastError;
            return status.errors;
        }
    return 0;
}
bool compatibleNativeCode(const NativeModule& a, const NativeModule& b) {
    std::vector<NativeModule::LiveEditDecl> fa, fb;
    a.liveEditFields(fa);
    b.liveEditFields(fb);
    return a.hooks() == b.hooks() && a.liveConfigSupported() == b.liveConfigSupported() && fa == fb &&
           tickDependencies(a).sameDependencies(tickDependencies(b));
}
bool NativeModules::offerCode(const std::string& id, const std::string& hash, std::shared_ptr<NativeModule> instance,
                              std::string* why) {
    auto fail = [&](const std::string& r) { if (why) *why = r; return false; };
    bool hex = hash.size() == 64;
    for (char c : hash) hex = hex && ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    if (!hex || !instance) return fail("code hash must be 64 lowercase hex digits");
    for (auto& e : entries_) {
        if (e.id != id) continue;
        if (e.instance->typed() || instance->typed())
            return fail("typed ECS systems require a rebuild, legacy code swaps use NativeState");
        if (!compatibleNativeCode(*e.code.at("static"), *instance)) return fail("code version changes tick access, hooks, live edit fields or config reload support");
        const auto [it, added] = e.code.emplace(hash, std::move(instance));
        (void)it;
        return added || fail("code version already offered");
    }
    return fail("module '" + id + "' is not loaded");
}
void NativeModules::command(GameCore& rts, Simulation& sim, const Command& cmd) const {
    for (size_t i = 0; i < entries_.size(); ++i) if (entries_[i].command && entries_[i].command == cmd.type) {
        if (const auto* system = entries_[i].instance->typed()) {
            if (system->command_) system->command_(sim, cmd);
        } else entries_[i].instance->command(rts, sim, sim.world().resource<NativeStore>()->modules[i], cmd);
        return;
    }
}
bool NativeModules::scriptCommand(GameCore& rts, Simulation& sim, const std::string& module, const ScriptCommandDef& def,
                                  const Command& cmd) const {
    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& e = entries_[i];
        if (e.id != module) continue;
        if (const auto* system = e.instance->typed())
            return system->scriptCommand_ && system->scriptCommand_(sim, def, cmd);
        auto* store = sim.world().resource<NativeStore>();
        return store && i < store->modules.size() && e.instance->scriptCommand(rts, sim, store->modules[i], def, cmd);
    }
    return false;
}
bool NativeModules::filterCommand(GameCore& rts, Simulation& sim, Command& cmd) const {
    for (size_t i = 0; i < entries_.size(); ++i)
        if ((entries_[i].instance->hooks() & kNativeHookCommand) &&
            !entries_[i].instance->filterCommand(rts, sim, sim.world().resource<NativeStore>()->modules[i], cmd)) return false;
    return true;
}
void NativeModules::sceneBodies(GameCore& game, Simulation& sim, std::vector<NativeModule::Body>& out) const {
    sceneBodies(game, sim, 0, out);
}

void NativeModules::sceneBodies(GameCore& game, Simulation& sim, uint8_t viewer,
                                 std::vector<NativeModule::Body>& out) const {
    const auto& world = sim.world();
    const auto* store = world.resourceConst<NativeStore>();
    const auto* seat = viewer ? world.tryGetConst<PlayerInfo>(sim.playerEntity(viewer)) : nullptr;
    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& module = *entries_[i].instance;
        if (!(module.hooks() & kHookScene)) continue;
        if (module.typed()) {
            if (seat && seat->slot == viewer)
                module.viewerBodies(game, world, viewer, out);
        } else if (store && i < store->modules.size()) {
            module.sceneBodies(game, sim, store->modules[i], out);
        }
    }
}

namespace {
bool boundedNativeView(const Json& value,std::size_t depth,std::size_t& nodes){
    if(depth>8||++nodes>1024)return false;
    if(value.isString())return value.str().size()<=512;
    if(value.isArray())for(const auto& item:value.items())
        if(!boundedNativeView(item,depth+1,nodes))return false;
    if(value.isObject())for(const auto& [key,item]:value.members())
        if(key.size()>128||!boundedNativeView(item,depth+1,nodes))return false;
    return true;
}
}
Json NativeModules::viewSnapshot(GameCore& game, Simulation& sim, uint8_t viewer,
                                 const std::string& moduleId) const {
    if(moduleId.empty()||moduleId.size()>128||!viewer||!sim.player(viewer))return Json();
    for(const auto& e:entries_)if(e.id==moduleId){
        auto value=e.instance->viewSnapshot(game,sim,viewer);
        // Trusted native producers must also bound their own traversal. The
        // detached payload has an independent limit before entering Lua.
        std::size_t nodes=0;
        if(!value.isObject()||!boundedNativeView(value,0,nodes)||value.dump(-1).size()>16384)return Json();
        return value;
    }
    return Json();
}

void NativeModules::inspectComponents(Simulation& sim, Entity entity,
                                     Json& components, Json& schemas) const {
    World& world = sim.world();
    if (!world.alive(entity) || !components.isObject() || !schemas.isObject())
        return;
    for (const auto& entry : entries_) {
        Json reported = Json::object();
        Json declared = Json::object();
        entry.instance->inspectComponents(world, entity, reported, declared);
        if (!reported.isObject()) continue;
        for (const auto& [id, fields] : reported.members()) {
            // Keep builtin ECS descriptors authoritative. A module cannot
            // fabricate duplicate builtin components or overwrite another
            // module's already reported component.
            if (id.empty() || !fields.isObject() || components.has(id)) continue;
            components.set(id, fields);
            if (declared.isObject() && declared[id].isObject())
                schemas.set(id, declared[id]);
        }
    }
}

bool NativeModules::inspectWriteback(const std::string& componentId,
                                     const std::string& fieldId,
                                     const Json& value, const Json& currentExtra,
                                     Json& updatedExtra) const {
    if (componentId.empty() || fieldId.empty() || !currentExtra.isObject())
        return false;
    for (const auto& entry : entries_) {
        Json candidate = currentExtra;
        if (!entry.instance->inspectWriteback(componentId, fieldId, value,
                                               currentExtra, candidate))
            continue;
        if (!candidate.isObject()) return false;
        updatedExtra = std::move(candidate);
        return true;
    }
    return false;
}

void NativeModules::hash(Simulation& sim, Hasher& h) const {
    if (entries_.empty()) return; // preserve existing games' checksums
    h.str("nativeModules"); h.u32(uint32_t(entries_.size()));
    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& e = entries_[i];
        h.str(e.id); h.u32(e.version); h.str(e.config); h.u32(e.command);
        if (const auto* system = e.instance->typed()) {
            if (system->hash_) system->hash_(sim.world(), h);
            else if (system->project_) hashState(h, system->project_(sim.world()));
        } else hashState(h, sim.world().resourceConst<NativeStore>()->modules[i]);
    }
}
bool NativeModules::serialize(Simulation& sim, Archive& a) const {
    if (entries_.empty()) return a.ok(); // preserve old save format without extensions
    uint32_t count = uint32_t(entries_.size());
    a(count);
    if (count != entries_.size()) { a.fail(); return false; }
    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& e = entries_[i];
        std::string id = e.id, config = e.config;
        uint32_t version = e.version;
        uint16_t command = e.command;
        a(id, version, config, command);
        // A save made after a live config reload (LivePatch Stage 33, native:<id>) holds the reloaded config. The
        // load accepts it for a module that supports reloads: Simulation::deserialize then refolds the reloads
        // recorded in the command log and the state checksum (which includes the config) proves they match.
        const bool reloadedConfig = !a.writing() && config != e.config && e.instance->liveConfigSupported();
        if (id != e.id || version != e.version || (config != e.config && !reloadedConfig) || command != e.command) {
            a.fail(); return false;
        }
        if (const auto* system = e.instance->typed()) {
            if (!system->project_) continue; // persistent ECS owns the payload
            if (a.writing()) {
                auto projected = system->project_(sim.world());
                a(projected.values, projected.arrays);
            } else {
                NativeState saved;
                a(saved.values, saved.arrays);
                if (!a.ok()) return false;
                if (system->restore_) {
                    if (!system->restore_(sim.world(), saved)) { a.fail(); return false; }
                    continue;
                }
                const auto settings = system->project_(sim.world());
                if (saved.values != settings.values || saved.arrays != settings.arrays) {
                    a.fail();
                    return false;
                }
            }
            continue;
        }
        auto& s = sim.world().resource<NativeStore>()->modules[i];
        a(s.values, s.arrays);
    }
    return a.ok();
}
} // namespace aiverse::game
