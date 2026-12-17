// Project-local declarative inspectors. Only data crosses the Studio bridge.
#pragma once
#include "apps/editor/core/MapDoc.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}

namespace aiverse::studio {
class StudioLuaInspector {
    using DocEntity = editor::DocEntity;
    std::string message_;
    std::filesystem::path project_;
    // Sandbox contract (review fix 2026-11-21):
    // - every call into script code runs inside lua_pcall of a C trampoline with the
    //   instruction-budget hook and the memory cap active, so a script error never
    //   reaches the panic handler;
    // - tables returned by scripts are read only with raw access (lua_rawget / lua_next),
    //   so __index / __len metamethods can neither error outside pcall nor loop;
    // - globals are looked up raw (a metatable on _G cannot intercept the lookup);
    // - setmetatable rejects __gc (finalizers run without hooks, also at lua_close);
    struct LuaMem { size_t used = 0; };
    lua_State* L_ = nullptr;
    std::unique_ptr<LuaMem> mem_;
    static constexpr int kMaxDepth = 12;
    static constexpr int kMaxEdits = 128;
    static constexpr int kMaxJsonNodes = 65536;   // values converted from one script result
    static constexpr size_t kMaxSource = 128 * 1024;
    static constexpr size_t kMaxLuaMemory = size_t(64) << 20;

    static void* luaAlloc(void* ud, void* ptr, size_t osize, size_t nsize) {
        auto* mem = static_cast<LuaMem*>(ud);
        const size_t old = ptr ? osize : 0;
        if (nsize == 0) { std::free(ptr); mem->used -= old; return nullptr; }
        if (nsize > old && nsize - old > kMaxLuaMemory - mem->used) return nullptr;
        void* p = std::realloc(ptr, nsize);
        if (p) mem->used = mem->used - old + nsize;
        return p;
    }
    static int safeSetMetatable(lua_State* L) {
        lua_settop(L, 2);
        if (lua_type(L, 2) == LUA_TTABLE) {
            lua_pushstring(L, "__gc");
            const bool gc = lua_rawget(L, 2) != LUA_TNIL;
            lua_pop(L, 1);
            if (gc) return luaL_error(L, "setmetatable: __gc is not allowed in inspector scripts");
        }
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_insert(L, 1);
        lua_call(L, 2, 1);
        return 1;
    }
    static void hook(lua_State* L, lua_Debug*) { luaL_error(L, "Lua Inspector exceeded instruction budget"); }
    static void budget(lua_State* L) { lua_sethook(L, hook, LUA_MASKCOUNT, 100000); }
    static void unbudget(lua_State* L) { lua_sethook(L, nullptr, 0, 0); }
    static std::string safeName(const std::string& type) {
        std::string out;
        for (unsigned char c : type) out += std::isalnum(c) || c == '_' || c == '-' ? char(c) : '_';
        return out.empty() ? "unnamed" : out;
    }
    static int rawGlobal(lua_State* L, const char* name) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
        lua_pushstring(L, name);
        lua_rawget(L, -2);
        lua_remove(L, -2);
        return lua_type(L, -1);
    }
    static bool safePath(const std::string& path) {
        if (path.empty() || path.size() > 192) return false;
        for (unsigned char c : path) if (!std::isalnum(c) && c != '_' && c != '-' && c != '.' && c != '[' && c != ']') return false;
        if (path.find("..") != std::string::npos || path.front() == '.' || path.back() == '.') return false;
        return true;
    }
    struct Token { std::string key; int arrayIndex = -1; }; // Lua arrays: 1-based
    static bool tokenize(const std::string& path, std::vector<Token>& tokens) {
        if (!safePath(path)) return false;
        size_t i = 0;
        while (i < path.size()) {
            size_t start = i;
            while (i < path.size() && path[i] != '.' && path[i] != '[') ++i;
            if (start == i) return false;
            tokens.push_back({path.substr(start, i - start), -1});
            while (i < path.size() && path[i] == '[') {
                ++i;
                const size_t from = i;
                while (i < path.size() && std::isdigit(static_cast<unsigned char>(path[i]))) ++i;
                if (from == i || i >= path.size() || path[i] != ']') return false;
                int index = 0;
                for (size_t j = from; j < i; ++j) {
                    index = index * 10 + (path[j] - '0');
                    if (index > 4096) return false;
                }
                if (index < 1) return false;
                tokens.push_back({{}, index});
                ++i;
            }
            if (i < path.size()) {
                if (path[i++] != '.' || i == path.size()) return false;
            }
            if (tokens.size() > 32) return false;
        }
        return !tokens.empty();
    }
    static const Json& getPath(const Json& root, const std::string& path) {
        static const Json nil;
        std::vector<Token> tokens;
        if (!tokenize(path, tokens)) return nil;
        const Json* p = &root;
        for (auto& t : tokens) {
            if (t.arrayIndex > 0) {
                if (!p->isArray() || p->size() < size_t(t.arrayIndex)) return nil;
                p = &(*p)[size_t(t.arrayIndex - 1)];
            } else {
                if (!p->isObject()) return nil;
                p = &(*p)[t.key];
            }
        }
        return *p;
    }
    static bool setPath(Json& root, const std::string& path, const Json& value, std::string& error) {
        std::vector<Token> ts;
        if (!tokenize(path, ts)) { error = "Invalid property path: " + path; return false; }
        Json* dst = &root;
        for (size_t i = 0; i < ts.size(); ++i) {
            const bool last = i + 1 == ts.size();
            auto& t = ts[i];
            if (t.arrayIndex > 0) {
                if (!dst->isArray()) { error = "Property is not an array: " + path; return false; }
                if (size_t(t.arrayIndex) > dst->size()) { error = "Array index out of range: " + path; return false; }
                if (last) dst->at(size_t(t.arrayIndex - 1)) = value;
                else dst = &dst->at(size_t(t.arrayIndex - 1));
            } else {
                if (!dst->isObject()) { error = "Property is not an object: " + path; return false; }
                if (last) dst->set(t.key, value);
                else {
                    if (const Json* found = &(*dst)[t.key]; found->isNull()) {
                        dst->set(t.key, ts[i + 1].arrayIndex > 0 ? Json::array() : Json::object());
                    }
                    dst = &dst->member(t.key);
                }
            }
        }
        return true;
    }
    // Raw, allocation-free (on the Lua side) conversion; `nodes` bounds the total work
    // so shared / self-referencing tables cannot blow up (t = {t, t, ...}).

    static Json luaJson(lua_State* L, int index, int depth, int& nodes) {
        index = lua_absindex(L, index);
        if (depth > kMaxDepth || --nodes < 0 || !lua_checkstack(L, 3)) { nodes = 0; return {}; }
        const int type = lua_type(L, index);
        if (type == LUA_TBOOLEAN) return Json::fromBool(lua_toboolean(L, index) != 0);
        if (type == LUA_TNUMBER) {
            if (lua_isinteger(L, index)) return Json::number(int64_t(lua_tointeger(L, index)));
            double v = lua_tonumber(L, index);
            return std::isfinite(v) ? Json::number(v, 4) : Json{};
        }
        if (type == LUA_TSTRING) {
            size_t len = 0;
            const char* s = lua_tolstring(L, index, &len);
            if (len > 65536 || int(len / 32) >= nodes) { nodes = 0; return {}; }
            nodes -= int(len / 32);
            return Json::string(std::string(s, len));
        }
        if (type != LUA_TTABLE) return {};
        const size_t n = lua_rawlen(L, index);
        if (n > 4096) { nodes = 0; return {}; }
        bool isArray = n > 0;
        lua_pushnil(L);
        while (lua_next(L, index)) {
            if (!lua_isinteger(L, -2) || lua_tointeger(L, -2) < 1 || size_t(lua_tointeger(L, -2)) > n) isArray = false;
            lua_pop(L, 1);
            if (--nodes < 0) { lua_pop(L, 1); return {}; }
        }
        if (isArray) {
            Json a = Json::array();
            for (size_t i = 1; i <= std::min(n, size_t(4096)) && nodes > 0; ++i) {
                lua_rawgeti(L, index, lua_Integer(i)); a.push(luaJson(L, -1, depth + 1, nodes)); lua_pop(L, 1);
            }
            return a;
        }
        Json object = Json::object();
        lua_pushnil(L);
        while (lua_next(L, index)) {
            if (--nodes < 0 || object.size() >= 512) { nodes = 0; lua_pop(L, 2); break; }
            if (lua_type(L, -2) == LUA_TSTRING && nodes > 0) {
                size_t len = 0;
                const char* k = lua_tolstring(L, -2, &len);
                if (k && len <= 128 && std::strlen(k) == len) object.set(k, luaJson(L, -1, depth + 1, nodes));
            }
            lua_pop(L, 1);
        }
        return object;
    }
    // Only called inside the protected trampoline (callProtected).
    static void pushJson(lua_State* L, const Json& value, int depth = 0) {
        if (!lua_checkstack(L, 3)) luaL_error(L, "Lua Inspector: value too deep");
        if (depth > kMaxDepth) { lua_pushnil(L); return; }
        if (value.isString()) {
            // Borrow Json's text buffer. A temporary std::string would leak on a Lua longjmp.
            const auto& s = value.numberLiteral();
            lua_pushlstring(L, s.data(), s.size());
        }
        else if (value.isNumber()) lua_pushnumber(L, value.toDouble());
        else if (value.type() == Json::Type::Bool) lua_pushboolean(L, value.boolean());
        else if (value.isObject()) {
            lua_newtable(L);
            for (const auto& [k, v] : value.members()) { pushJson(L, v, depth + 1); lua_setfield(L, -2, k.c_str()); }
        } else if (value.isArray()) {
            lua_newtable(L);
            for (size_t i = 0; i < value.size() && i < 4096; ++i) { pushJson(L, value[i], depth + 1); lua_rawseti(L, -2, lua_Integer(i + 1)); }
        } else lua_pushnil(L);
    }
    static void context(lua_State* L, const DocEntity& ent, size_t count) {
        lua_newtable(L);
        lua_pushstring(L, ent.type.c_str()); lua_setfield(L, -2, "type");
        lua_pushstring(L, ent.id.c_str()); lua_setfield(L, -2, "id");
        lua_pushinteger(L, ent.owner); lua_setfield(L, -2, "owner");
        lua_pushnumber(L, ent.x); lua_setfield(L, -2, "x");
        lua_pushnumber(L, ent.z); lua_setfield(L, -2, "z");
        lua_pushinteger(L, lua_Integer(count)); lua_setfield(L, -2, "selection_count");
        pushJson(L, ent.extra); lua_setfield(L, -2, "values");
    }
    void reset() {
        if (L_) lua_close(L_);   // no finalizers: setmetatable rejects __gc
        L_ = nullptr;
        mem_.reset();
    }
    std::string errorText(const char* fallback) const {
        return lua_type(L_, -1) == LUA_TSTRING ? std::string(lua_tostring(L_, -1), std::min<size_t>(4096, lua_rawlen(L_, -1))) : std::string(fallback);
    }
    struct CallArgs {
        const char* function; const DocEntity* ent; size_t count;
        const std::string* key; const Json* value;
    };
    // Runs entirely under lua_pcall: global lookup, argument construction and the
    // script call itself. Returns (found, result).
    static int callProtected(lua_State* L) {
        auto* a = static_cast<CallArgs*>(lua_touserdata(L, 1));
        lua_settop(L, 0);
        if (!lua_checkstack(L, 2 * kMaxDepth + 16)) return luaL_error(L, "Lua Inspector: stack exhausted");
        if (rawGlobal(L, a->function) != LUA_TFUNCTION) { lua_pushboolean(L, 0); lua_pushnil(L); return 2; }
        context(L, *a->ent, a->count);
        int nargs = 1;
        if (a->key) { lua_pushlstring(L, a->key->data(), a->key->size()); ++nargs; }
        if (a->value) { pushJson(L, *a->value); ++nargs; }
        budget(L);
        lua_call(L, nargs, 1);
        unbudget(L);
        lua_pushboolean(L, 1);
        lua_insert(L, -2);
        return 2;
    }
    // On LUA_OK with found == true the script's single result is left on the stack.
    int invoke(const char* function, const DocEntity& ent, size_t count, const std::string* key,
               const Json* value, bool& found) {
        found = false;
        if (!L_ || !lua_checkstack(L_, 8)) return LUA_ERRMEM;
        CallArgs args{function, &ent, count, key, value};
        lua_pushcfunction(L_, callProtected);
        lua_pushlightuserdata(L_, &args);
        const int rc = lua_pcall(L_, 1, 2, 0);
        unbudget(L_);
        if (rc != LUA_OK) { message_ = errorText("Lua callback failed"); lua_pop(L_, 1); return rc; }
        found = lua_toboolean(L_, -2) != 0;
        lua_remove(L_, -2);
        if (!found) lua_pop(L_, 1);
        return LUA_OK;
    }
    struct Edit { std::string path; Json value; std::string op = "set"; };
    static bool applyEdit(Json& object, const Edit& e, std::string& error) {
        if (e.op == "set") return setPath(object, e.path, e.value, error);
        std::vector<Token> tokens;
        if (!tokenize(e.path, tokens)) { error = "Invalid path: " + e.path; return false; }
        // Immutable lookup + mutable traversal: no partial changes to document (transaction uses a copy).
        Json* p = &object;
        for (size_t i = 0; i < tokens.size(); ++i) {
            const auto& t = tokens[i];
            const bool final = i + 1 == tokens.size();
            if (t.arrayIndex > 0) {
                if (!p->isArray() || p->size() < size_t(t.arrayIndex)) { error = "Array index out of range: " + e.path; return false; }
                if (final) { if (e.op != "remove") return false; p->eraseAt(size_t(t.arrayIndex - 1)); return true; }
                p = &p->at(size_t(t.arrayIndex - 1));
            } else {
                if (!p->isObject()) { error = "Expected object: " + e.path; return false; }
                if (final) {
                    if (e.op == "remove") { p->erase(t.key); return true; }
                    Json array = (*p)[t.key];
                    if (!array.isArray()) { if (!array.isNull()) { error = "Expected array: " + e.path; return false; } array = Json::array(); }
                    if (array.size() >= 4096) { error = "Array exceeds 4096 entries"; return false; }
                    array.push(e.value); p->set(t.key, std::move(array)); return true;
                }
                Json* found = p->find(t.key);
                if (!found) { error = "Missing property: " + e.path; return false; }
                p = found;
            }
        }
        return false;
    }

public:
    StudioLuaInspector() = default;
    StudioLuaInspector(const StudioLuaInspector&) = delete;
    StudioLuaInspector& operator=(const StudioLuaInspector&) = delete;
    ~StudioLuaInspector() { reset(); }

    static std::string example() {
        return
                "function inspector(ctx)\n  return {\n"
                "    {kind='group', label='Gameplay', children={\n"
                "      {kind='slider', key='stats.health', label='Health', min=0, max=100},\n"
                "      {kind='checkbox', key='enabled', label='Enabled'},\n"
                "      {kind='enum', key='ai.mode', label='AI Mode', options={'Idle','Patrol','Attack'}},\n"
                "      {kind='asset', key='model', label='Model path'},\n"
                "      {kind='array', key='inventory', label='Inventory', default={name='New', count=1},\n"
                "        element={kind='group', label='Item', children={\n"
                "          {kind='text', key='name', label='Name'},\n"
                "          {kind='int', key='count', label='Count'}\n"
                "        }}}\n"
                "    }},\n    {kind='button', key='reset', label='Reset Health'}\n  }\nend\n\n"
                "function on_action(ctx, id)\n  if id == 'reset' then\n"
                "    return {edits={{key='stats.health',value=100},{key='enabled',value=true}}}\n"
                "  end\nend\n";
    }
    static std::string relativePath(const std::string& type) {
        const auto name = safeName(type);
        if (name.size() > 251) throw std::runtime_error("Inspector type too long");
        return "editor/inspectors/" + name + ".lua";
    }
    // Never accept a file path from the WebView, even on a failed script load.
    static bool read(const std::filesystem::path& project, const std::string& type, std::string& source) {
        namespace fs = std::filesystem;
        source.clear();
        fs::path script = project;
        const fs::path relative(relativePath(type));
        for (const auto& part : relative) {
            script /= part;
            std::error_code ec;
            const auto status = fs::symlink_status(script, ec);
            if (ec == std::errc::no_such_file_or_directory || status.type() == fs::file_type::not_found) return false;
            if (ec || fs::is_symlink(status) ||
                (part == relative.filename() ? !fs::is_regular_file(status) : !fs::is_directory(status)))
                throw std::runtime_error("Invalid inspector path");
        }
        std::ifstream in(script, std::ios::binary);
        source.resize(kMaxSource + 1);
        in.read(source.data(), std::streamsize(source.size()));
        if (in.bad() || !in.eof()) throw std::runtime_error("Cannot read inspector or script exceeds 128 KiB");
        source.resize(size_t(in.gcount()));
        return true;
    }
    bool load(const std::filesystem::path& project, const std::string& type) {
        reset();
        std::string source;
        if (!read(project, type, source)) return false;
        start(project, type, source);
        return true;
    }
    void start(const std::filesystem::path& project, const std::string& type, const std::string& source) {
        reset();
        if (source.size() > kMaxSource || source.find(char{}) != std::string::npos)
            throw std::runtime_error("Invalid Lua script or script exceeds 128 KiB");
        message_.clear();
        project_ = project;
        const auto file = safeName(type) + ".lua";
        mem_ = std::make_unique<LuaMem>();
        L_ = lua_newstate(luaAlloc, mem_.get());
        if (!L_) { throw std::runtime_error("Could not allocate Lua state"); }
        const luaL_Reg libs[] = {{LUA_GNAME, luaopen_base}, {LUA_STRLIBNAME, luaopen_string},
            {LUA_TABLIBNAME, luaopen_table}, {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}};
        for (const auto& lib : libs) { luaL_requiref(L_, lib.name, lib.func, 1); lua_pop(L_, 1); }
        for (const char* k : {"dofile", "loadfile", "load", "collectgarbage", "pcall", "xpcall", "print", "warn"}) { lua_pushnil(L_); lua_setglobal(L_, k); }
        lua_getglobal(L_, "string"); lua_pushnil(L_); lua_setfield(L_, -2, "dump"); lua_pop(L_, 1);
        lua_getglobal(L_, "setmetatable"); lua_pushcclosure(L_, safeSetMetatable, 1); lua_setglobal(L_, "setmetatable");
        budget(L_);
        int err = luaL_loadbufferx(L_, source.data(), source.size(), file.c_str(), "t");
        if (err == LUA_OK) err = lua_pcall(L_, 0, 0, 0);
        unbudget(L_);

        if (err != LUA_OK) throw std::runtime_error(errorText("Lua error"));
    }

    enum class Call { Inspector, Validate, Change, Action };
    Json call(Call fn, const DocEntity& entity, size_t count, const std::string& key = {}, const Json* value = nullptr) {
        const char* name = fn == Call::Inspector ? "inspector" : fn == Call::Action ? "on_action" :
                           fn == Call::Validate ? "on_validate" : "on_change";
        bool found = false;
        if (invoke(name, entity, count, fn == Call::Inspector ? nullptr : &key, value, found) != LUA_OK)
            throw std::runtime_error(message_.empty() ? "Inspector unavailable" : message_);
        if (!found) {
            if (fn == Call::Inspector) throw std::runtime_error("Define function inspector(ctx)");
            return {};
        }
        int nodes = kMaxJsonNodes;
        auto out = luaJson(L_, -1, 0, nodes);
        lua_pop(L_, 1);
        // Reject incomplete write sets rather than committing a prefix.
        if (nodes <= 0) throw std::runtime_error("Inspector result too large");
        return out;
    }

    std::vector<Edit> changes(const DocEntity& entity, size_t count, const std::string& key, const Json* value) {
        if (value) {
            if (!safePath(key)) throw std::runtime_error("Invalid inspector key");
            auto valid = call(Call::Validate, entity, count, key, value);
            if (valid.isString()) throw std::runtime_error(valid.str());
            if (!valid.boolean(true)) throw std::runtime_error("Inspector rejected the edit");
        }
        auto result = call(value ? Call::Change : Call::Action, entity, count, key, value);
        if (result.str() == "cancel") return {};
        std::vector<Edit> edits;
        auto append = [&](const Json& item) {
            auto path = item.getStr("key", item.getStr("path"));
            auto op = item.getStr("op", "set");
            if (!safePath(path) || (op != "set" && op != "remove" && op != "append"))
                throw std::runtime_error("Invalid inspector edit");
            edits.push_back({path, item["value"], op});
        };
        if (result.has("edits")) {
            const auto& list = result["edits"];
            if (!list.isArray() || list.size() > kMaxEdits) throw std::runtime_error("Invalid inspector edits");
            for (size_t i = 0; i < list.size(); ++i) append(list[i]);
        } else if (result.has("key") || result.has("path")) append(result);
        else if (value) edits.push_back({key, result.isNull() ? *value : result});
        return edits;
    }

    // Resolve only controls declared for the primary selection. Array paths in
    // inspector Lua are one-based, including nested element controls.
private:
    static const Json* findWidget(const Json& widget, const Json& values, const std::string& prefix,
                                  const std::string& key, const std::string& op, int& left) {
        if (--left < 0 || !widget.isObject() || widget.getBool("hidden") || widget.getBool("readonly")) return nullptr;
        const auto kind = widget.getStr("kind", "label");
        const auto raw = widget.getStr("key");
        if (kind == "button")
            return op == "action" && key == (raw.empty() ? widget.getStr("label") : raw) ? &widget : nullptr;
        const auto path = prefix.empty() ? raw : raw.empty() ? prefix : prefix + "." + raw;
        if (kind == "row" || kind == "group" || kind == "foldout") {
            const auto& children = widget["children"];
            for (size_t i = 0; i < children.size() && left > 0; ++i)
                if (auto* found = findWidget(children[i], values, path, key, op, left)) return found;
            return nullptr;
        }
        if (!safePath(path)) return nullptr;
        if (kind == "array") {
            if (op == "append" && path == key) return &widget;
            const auto& items = getPath(values, path);
            if (!items.isArray()) return nullptr;
            for (size_t i = 0; i < std::min<size_t>(items.size(), 128) && left > 0; ++i) {
                const auto child = path + "[" + std::to_string(i + 1) + "]";
                if (op == "remove" && child == key) return &widget;
                if (auto* found = findWidget(widget["element"], values, child, key, op, left)) return found;
            }
            return nullptr;
        }
        if (op != "set" || key != path) return nullptr;
        for (auto type : {"checkbox", "bool", "slider", "number", "int", "text", "multiline",
                          "asset", "enum", "dropdown", "vector2", "vector3", "vector4", "color"})
            if (kind == type) return &widget;
        return nullptr;
    }

public:
    std::vector<Edit> request(const Json& controls, const DocEntity& entity, size_t count,
                              const std::string& key, const Json& context) {
        const auto op = context.getStr("op", context.has("value") ? "set" : "action");
        int left = 384;
        const Json* widget = nullptr;
        for (size_t i = 0; i < controls.size() && !widget && left > 0; ++i)
            widget = findWidget(controls[i], entity.extra, "", key, op, left);
        if (!widget) throw std::runtime_error("Inspector control unavailable");
        if (op == "append") return {{key, (*widget)["default"], "append"}};
        if (op == "remove") return {{key, {}, "remove"}};
        if (op == "action") return changes(entity, count, key, nullptr);
        const auto& value = context["value"];
        const auto kind = widget->getStr("kind");
        if (kind == "asset") {
            const auto asset = value.str();
            if (asset.find_first_of("\\:") != std::string::npos || asset.find('\0') != std::string::npos ||
                asset.starts_with('/') || asset == ".." || asset.starts_with("../") ||
                asset.find("/../") != std::string::npos || asset.ends_with("/.."))
                throw std::runtime_error("Invalid asset path");
            if (!asset.empty()) {
                namespace fs = std::filesystem;
                auto path = project_;
                std::error_code ec;
                for (const auto& part : fs::path(asset)) {
                    path /= part;
                    if (fs::is_symlink(fs::symlink_status(path, ec)) || ec)
                        throw std::runtime_error("Invalid project asset");
                }
                if (!fs::is_regular_file(path, ec) || ec) throw std::runtime_error("Expected a project asset");
            }
        }
        if (kind == "bool" || kind == "checkbox") {
            if (value.type() != Json::Type::Bool) throw std::runtime_error("Expected a boolean");
        } else if (kind == "int" || kind == "number" || kind == "slider") {
            const double n = value.toDouble();
            if (!value.isNumber() || !std::isfinite(n) || (kind == "int" && n != std::round(n)) ||
                (kind == "slider" && (n < (*widget)["min"].toDouble() || n > (*widget)["max"].toDouble(100))))
                throw std::runtime_error("Invalid inspector number");
        } else if (kind.starts_with("vector") || kind == "color") {
            const size_t n = kind == "vector2" ? 2 : kind == "vector3" ? 3 : 4;
            if (!value.isArray() || value.size() != n) throw std::runtime_error("Invalid inspector vector");
            for (size_t i = 0; i < n; ++i)
                if (!value[i].isNumber() || !std::isfinite(value[i].toDouble())) throw std::runtime_error("Invalid vector field");
        } else if (!value.isString() || value.str().size() > 65536) throw std::runtime_error("Invalid inspector text");
        return changes(entity, count, key, &value);
    }

    static Json edited(const DocEntity& entity, const std::vector<Edit>& edits) {
        auto extra = entity.extra.isObject() ? entity.extra : Json::object();
        std::string error;
        for (const auto& edit : edits)
            if (!applyEdit(extra, edit, error)) throw std::runtime_error(error.empty() ? "Invalid inspector edit" : error);
        return extra;
    }
};
} // namespace aiverse::studio
