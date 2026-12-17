#include "apps/client/ClientPulse.h"
#include "engine/sim/Simulation.h"
#include "tests/AlwaysCheck.h"
#include <fstream>
#include <sstream>
#include "engine/pulse/LuaScopes.h"
extern "C" {
#include "lualib.h"
}

using namespace aiverse;
using namespace aiverse::pulse;
#define CHECK AIVERSE_TEST_CHECK

namespace {
std::string exportFrame(const Frame& frame) {
    Recorder recorder;
    CHECK(recorder.start({0, 0, 0}) && recorder.record(frame));
    recorder.stop();
    std::ostringstream stream;
    CHECK(recorder.writeJsonl(stream));
    return stream.str();
}

struct Module final {
    std::string name() const { return "source-fixture"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        sim.addSystem("economy", [](Simulation&) {});
        sim.addSystem("private.mod", [](Simulation&) {});
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
};

void systems() {
    Simulation sim({}, std::make_unique<Module>()), peer({}, std::make_unique<Module>());
    sim.setup(Json::object(), Json::object());
    peer.setup(Json::object(), Json::object());
    static int64_t counter = 0;
    CHECK(sim.beginProfileWindow([] { return ++counter; }, 2));
    Frame frame;
    CHECK(!SourceScopes::active());
    {
        SourceScopes scopes(frame, client::ClientPulse::publicSystems);
        sim.step();
        { Frame inner; SourceScopes nested(inner); CHECK(SourceScopes::active() == &nested); }
        CHECK(SourceScopes::active() == &scopes);
        sim.step();
        client::ClientPulse::measureType(&frame, ResourceKind::Prepare, 123, [] {});
        client::ClientPulse::measureType(&frame, ResourceKind::Load, 123, [] {});
    }
    CHECK(!SourceScopes::active());
    peer.step();
    peer.step();
    CHECK(sim.checksum() == peer.checksum());
    CHECK(sim.systemTime(0) == 2 && sim.systemTime(1) == 2);
    const auto text = exportFrame(frame);
    CHECK(text.find("private.mod") == std::string::npos);
    CHECK(text.find("ecs.id.c0576ab04a4abdfa") != std::string::npos);
    CHECK(text.find("ecs.economy") != std::string::npos && text.find("ecs.economy") == text.rfind("ecs.economy"));
    CHECK(text.find("resource.type.123") != std::string::npos);
    CHECK(text.find("resource.type.123") == text.rfind("resource.type.123"));
}

void bounds() {
    Frame frame;
    {
        SourceScopes scopes(frame);
        for (int i = 0; i < 2048; ++i) scopes.resource(uint16_t(i % 40), 1.0);
        CHECK(!scopes.admit());
    }
    const auto text = exportFrame(frame);
    CHECK(text.find("source_limit") != std::string::npos);
    CHECK(text.find(R"("resource.type.0":52)") != std::string::npos);
    CHECK(text.find(R"("resource.type.1":52)") != std::string::npos);
    CHECK(text.find("resource.type.2") == std::string::npos);
}

void execute(lua_State* state, const std::string& code, const char* name, int results = 0) {
    CHECK(luaL_loadbufferx(state, code.data(), code.size(), name, "t") == LUA_OK);
    CHECK(lua_pcall(state, 0, results, 0) == LUA_OK);
}

int instructions = 0;
void hook(lua_State*, lua_Debug*) { ++instructions; }

void scripts() {
    CHECK(!luaSourceName("x/../private.lua") && !luaSourceName("/private.lua"));
    CHECK(!luaSourceName("x:\\private.lua") && !luaSourceName("x//private.lua"));
    CHECK(!luaSourceName("secret\n.lua") && !luaSourceName(std::string(256, 'x') + ".lua"));
    auto* state = luaL_newstate();
    CHECK(state);
    luaL_requiref(state, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(state, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(state, LUA_COLIBNAME, luaopen_coroutine, 1);
    lua_settop(state, 0);
    execute(state, "\nreturn function(n) return n + 1 end", "@scripts/foo.lua", 1);
    const auto invoke = [&] {
        lua_pushvalue(state, -1);
        lua_pushinteger(state, 41);
        instructions = 0;
        lua_sethook(state, hook, LUA_MASKCOUNT, 1);
        CHECK(sourcePcall(state, 1, 1, SourceScopes::Kind::SimLua) == LUA_OK);
        CHECK(lua_gethook(state) == hook && lua_gethookcount(state) == 1);
        lua_sethook(state, nullptr, 0, 0);
        CHECK(lua_gettop(state) == 2 && lua_tointeger(state, -1) == 42);
        lua_pop(state, 1);
        return instructions;
    };
    const int reference = invoke();
    CHECK(reference > 0);
    Frame frame;
    {
        SourceScopes scopes(frame);
        CHECK(invoke() == reference);
        lua_pop(state, 1);
        execute(state, "return function() error(42) end", "@view/camera.lua", 1);
        CHECK(sourcePcall(state, 0, 0, SourceScopes::Kind::ViewLua) == LUA_ERRRUN);
        CHECK(lua_gettop(state) == 1);
        lua_pop(state, 1);
        for (auto chunk : {"=private", "user input", "@../private.lua"}) {
            execute(state, "return function() end", chunk, 1);
            CHECK(sourcePcall(state, 0, 0, SourceScopes::Kind::UiLua) == LUA_OK);
        }

        // Load the shipped event dispatcher without the unrelated RmlUi screens.
        std::ifstream file("engine/assets/ui/lib/meta.lua");
        CHECK(file);
        std::string meta{std::istreambuf_iterator<char>(file), {}};
        const auto end = meta.find("local function deepcopy");
        CHECK(end != std::string::npos);
        execute(state, "rmlui={contexts={}}; game={}; print=function() end", "=env");
        lua_pushcfunction(state, uiEventCall);
        lua_setglobal(state, "_aiversePulseEvent");
        execute(state, meta.substr(0, end), "@engine/ui/lib/meta.lua");
        execute(state, "game.on('update', function(dt) result=dt end)\ngame._tick(11)\nassert(result==11)", "@ui/main.lua");
        CHECK(lua_gettop(state) == 0);
    }
    lua_close(state);
    const auto text = exportFrame(frame);
    CHECK(text.find("lua.sim.08e9b1bea05be5b8.L2") != std::string::npos);
    CHECK(text.find("lua.view.01d83b0298aa1cb6.L1") != std::string::npos);
    CHECK(text.find("lua.ui.ca890b5c922e3921.L1") != std::string::npos);
    CHECK(text.find("private") == std::string::npos && text.find(".lua\"") == std::string::npos);
    CHECK(text.find("user input") == std::string::npos && text.find('/') == std::string::npos);
}
} // namespace

int main() {
    systems();
    bounds();
    scripts();
}
