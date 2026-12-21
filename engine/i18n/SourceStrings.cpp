#include "SourceStrings.h"

#include <set>

namespace aiverse::game {

std::string mapStem(const std::string& mapFile) {
    size_t slash = mapFile.find_last_of("/\\");
    std::string s = slash == std::string::npos ? mapFile : mapFile.substr(slash + 1);
    size_t dot = s.rfind('.');
    return dot == std::string::npos ? s : s.substr(0, dot);
}

// GPU-TWIN: exempt — infrequent project JSON and string processing.
std::vector<SourceString> collectSourceStrings(const Json& manifest, const Json& rules,
                                               const std::vector<std::pair<std::string, Json>>& maps) {
    std::vector<SourceString> out;
    std::set<std::string> seen;
    auto add = [&](const std::string& key, const std::string& text, const std::string& where) {
        if (text.empty() || text[0] == '@') return;   // explicit keys are translated where they are defined
        if (seen.insert(key).second) out.push_back({key, text, where});
    };
    add("game.name", manifest.getStr("name"), "game.json");
    for (auto& m : manifest["maps"].items()) {
        std::string file = m.getStr("file");
        add("map." + mapStem(file) + ".title", m.getStr("title"), "game.json");
    }
    for (auto& [file, map] : maps) {
        std::string stem = mapStem(file);
        add("map." + stem + ".name", map.getStr("name"), file);
        size_t i = 0;
        for (auto& p : map["players"].items()) {
            ++i;
            add("map." + stem + ".player." + std::to_string(i), p.getStr("name"), file);
        }
    }
    // From JSON (no need for valid rules); a missing "name" shows the id, so the id is the source text.
    auto section = [&](const char* block, const char* prefix) {
        for (auto& [id, j] : rules[block].members()) add(std::string(prefix) + id, j.getStr("name", id), std::string("rules.json ") + block);
    };
    section("resources", "resource.");
    section("types", "type.");
    for (auto& [tid, t] : rules["types"].members()) {
        const Json& ab = t["abilities"];
        for (auto& a : ab.items()) {
            std::string id = a.getStr("id", "ability");
            add("ability." + id, a.getStr("name", id), "rules.json types." + tid);
        }
    }
    section("techs", "tech.");
    section("factions", "faction.");
    for (auto& [id, command] : rules["commands"].members())
        if (command.isObject())
            add(scriptCommandLabelKey(id), command.getStr("label", id), "rules.json commands");
    return out;
}

} // namespace aiverse::game
