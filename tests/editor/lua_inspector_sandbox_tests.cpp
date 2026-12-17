// Exercise the real Studio project loader and protected callbacks without an editor window.
#include "apps/studio-native/StudioLuaInspector.h"
#include <chrono>
#include <iostream>

using namespace aiverse;
using Inspector = studio::StudioLuaInspector;
using Call = Inspector::Call;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Inspector check at line " + std::to_string(__LINE__) + ": " #x); } while (false)

template<class F> void rejects(F run, const std::string& reason) {
    try { run(); }
    catch (const std::runtime_error& e) {
        if (std::string(e.what()).find(reason) != std::string::npos) return;
        throw;
    }
    throw std::runtime_error("Expected failure: " + reason);
}

int main() {
    namespace fs = std::filesystem;
    const auto start = std::chrono::steady_clock::now();
    const auto dir = fs::current_path() / ("studio-inspector-" + std::to_string(start.time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    const auto scripts = dir / "editor" / "inspectors";
    fs::create_directories(scripts);
    Inspector ins;
    editor::DocEntity ent;
    ent.type = "unit";
    auto load = [&](const std::string& source) {
        { std::ofstream out(scripts / "unit.lua", std::ios::binary); CHECK(out << source); }
        CHECK(ins.load(dir, ent.type));
    };
    CHECK(!ins.load(dir, ent.type));
    rejects([&] { load("while true do end"); }, "budget");
    rejects([&] { load("error(42)"); }, "Lua error");
    load("function inspector(ctx) return {setmetatable({}, {__index=function() while true do end end})} end");
    auto widgets = ins.call(Call::Inspector, ent, 1);
    CHECK(widgets.isArray() && widgets.size() == 1);
    CHECK(widgets[0].getStr("kind", "label") == "label");
    CHECK(!widgets[0].getBool("hidden"));
    CHECK(widgets[0].getInt("min", 7) == 7);
    rejects([&] { load("setmetatable({}, {__gc=function() while true do end end})"); }, "__gc");
    load("local i=0; function inspector(ctx) i=i+1; if i==1 then return string.rep('x', 1 << 30) end return i end");
    rejects([&] { ins.call(Call::Inspector, ent, 1); }, "memory");
    CHECK(ins.call(Call::Inspector, ent, 1).integer() == 2);
    load("function inspector(ctx) while true do end end");
    rejects([&] { ins.call(Call::Inspector, ent, 1); }, "budget");
    load("setmetatable(_G, {__index=function() while true do end end})");
    const auto one = Json::number(int64_t(1));
    CHECK(ins.call(Call::Validate, ent, 1, "k", &one).isNull());
    load("function on_action(ctx, id) local t = {} for i=1,4096 do t[i]=t end return t end");
    rejects([&] { ins.call(Call::Action, ent, 1, "x"); }, "too large");
    load(R"(function on_validate(ctx, key, v)
        assert(io == nil and os == nil and load == nil and string.dump == nil)
        for _,t in ipairs({ctx.values.deep, v}) do
            local depth = 0
            while t do depth = depth + 1; t = t.a end
            assert(depth > 0 and depth <= 13)
        end
        return 42
    end)");
    auto deep = one;
    for (int i = 0; i < 64; ++i) { auto o = Json::object(); o.set("a", deep); deep = std::move(o); }
    ent.extra.set("deep", deep);
    CHECK(ins.call(Call::Validate, ent, 1, "deep", &deep).integer() == 42);
    CHECK(ins.changes(ent, 1, "deep", &deep).size() == 1);
    load(R"(
        function on_validate(ctx,k,v) if v<0 then return 'negative' end end
        function on_change(ctx,k,v) assert(ctx.selection_count==2); return v+1 end
        function on_action(ctx,id) return {edits={{key='stats.hp',value=5},{key='items',op='append',value=id}}} end
    )");
    auto negative = Json::number(int64_t(-1));
    rejects([&] { ins.changes(ent, 2, "stats.hp", &negative); }, "negative");
    CHECK(ins.edited(ent, ins.changes(ent, 2, "stats.hp", &one))["stats"].getInt("hp") == 2);
    auto result = ins.edited(ent, ins.changes(ent, 2, "reset", nullptr));
    CHECK(result["stats"].getInt("hp") == 5 && result["items"][0].str() == "reset");
    CHECK(!ent.extra.has("stats"));
    load("function on_action() return {edits={{key='p',value=1},{key='a[1]',value=2}}} end");
    rejects([&] { ins.edited(ent, ins.changes(ent, 1, "bad", nullptr)); }, "Array index");
    CHECK(!ent.extra.has("p"));
    load(R"(function inspector(ctx) return {
        {kind='array',key='items',default={count=1},element={kind='group',children={{kind='int',key='count'}}}},
        {kind='text',key='name',readonly=true}, {kind='asset',key='model'}
    } end)");
    auto controls = ins.call(Call::Inspector, ent, 1);
    auto ctx = Json::object();
    ctx.set("op", Json::string("append"));
    ent.extra = ins.edited(ent, ins.request(controls, ent, 1, "items", ctx));
    CHECK(ent.extra["items"][0].getInt("count") == 1);
    ctx = Json::object();
    ctx.set("value", Json::number(int64_t(2)));
    ent.extra = ins.edited(ent, ins.request(controls, ent, 1, "items[1].count", ctx));
    CHECK(ent.extra["items"][0].getInt("count") == 2);
    ctx.set("value", Json::string("../x"));
    rejects([&] { ins.request(controls, ent, 1, "model", ctx); }, "asset");
    ctx.set("value", Json::string("missing.png"));
    rejects([&] { ins.request(controls, ent, 1, "model", ctx); }, "asset");
    { std::ofstream out(dir / "asset.txt"); CHECK(out << "asset"); }
    ctx.set("value", Json::string("asset.txt"));
    CHECK(ins.edited(ent, ins.request(controls, ent, 1, "model", ctx)).getStr("model") == "asset.txt");
    rejects([&] { ins.request(controls, ent, 1, "name", ctx); }, "unavailable");
    rejects([&] { ins.request(controls, ent, 1, "absent", ctx); }, "unavailable");
    ctx.set("op", Json::string("remove"));
    ent.extra = ins.edited(ent, ins.request(controls, ent, 1, "items[1]", ctx));
    CHECK(ent.extra["items"].size() == 0);
    rejects([&] { load(std::string(128*1024+1, ' ')); }, "128 KiB");
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(30));
    fs::remove_all(dir);
    std::cout << "Studio Lua inspector sandbox passed\n";
}
