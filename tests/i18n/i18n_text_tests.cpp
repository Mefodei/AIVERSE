// Localization text tests: right-to-left shaping and reorder, font coverage and metrics, the agent
// translation round trip (pending batch -> checked apply). Argument: path to engine/assets/fonts/ui.ttf.
#include "engine/data/Json.h"
#include "engine/i18n/FontSet.h"
#include "engine/i18n/SourceStrings.h"
#include "engine/i18n/TextDirection.h"
#include "engine/i18n/Translation.h"
#include "tests/TestCheck.h"

#include <cstdio>
#include <fstream>
#include <sstream>

using namespace aiverse;
using namespace aiverse::i18n;
#define CHECK AIVERSE_TEST_CHECK

namespace {

std::string u8(std::u32string_view s) { return encodeUtf8(s); }

void testSourceStrings() {
    const auto manifest = Json::parse(R"({"name":"Example","maps":[{"file":"maps/a.b.json","title":"Valley"}]})");
    const auto rules = Json::parse(R"({"resources":{"wood":{}},"types":{
        "builder":{"name":"@unit.builder","abilities":[{"id":"work","name":"Work"},{"id":"work","name":"Duplicate"}]}
    }, "commands":{
        "work":{"label":"Work order"}, "restore":{}, "explicit":{"label":"@custom.key"},
        "literal":{"label":"@@literal"}, "missing":null
    }})");
    const auto map = Json::parse(R"({"name":"Home","players":[{"name":"@team.red"},{"name":"Blue"}]})");
    const auto strings = game::collectSourceStrings(manifest, rules, {{"maps/a.b.json", map}});
    CHECK(strings.size() == 8);
    CHECK(strings[0].key == "game.name" && strings[0].text == "Example");
    CHECK(strings[1].key == "map.a.b.title" && strings[1].where == "game.json");
    CHECK(strings[2].key == "map.a.b.name" && strings[2].where == "maps/a.b.json");
    CHECK(strings[3].key == "map.a.b.player.2" && strings[3].text == "Blue");
    CHECK(strings[4].key == "resource.wood" && strings[4].text == "wood");
    CHECK(strings[5].key == "ability.work" && strings[5].text == "Work");
    CHECK(strings[6].key == "scriptCommand.work" && strings[6].text == "Work order");
    CHECK(strings[6].where == "rules.json commands");
    CHECK(strings[7].key == "scriptCommand.restore" && strings[7].text == "restore");
}

void testUtf8() {
    const std::string s = "Aé日😀";
    const auto u = decodeUtf8(s);
    CHECK(u.size() == 4 && u[1] == 0xE9 && u[2] == 0x65E5 && u[3] == 0x1F600);
    CHECK(encodeUtf8(u) == s);
    CHECK(decodeUtf8("\xff" "a") == U"�a");
    CHECK(decodeUtf8("\xe6\x97") == U"��");   // cut sequence
}

void testDirection() {
    CHECK(isRtlLanguage("ar") && isRtlLanguage("he-IL") && isRtlLanguage("fa") && !isRtlLanguage("en") && !isRtlLanguage("zh-CN"));
    CHECK(languageDirection("en", "rtl") == Direction::Rtl && languageDirection("ar", "") == Direction::Rtl);
    CHECK(!hasRtl("Hello, мир 日本") && hasRtl("שלום") && hasRtl("abc سلام"));
    CHECK(firstStrong(U"123 שלום abc") == Direction::Rtl && firstStrong(U"!? abc שלום") == Direction::Ltr);
    CHECK(toVisual("plain text") == "plain text");   // no RTL characters: untouched
}

void testHebrewReorder() {
    // "שלום" (shin lamed vav final-mem) reads right to left: drawn left to right it is reversed.
    CHECK(visualOrder(U"שלום") == U"םולש");
    // Numbers keep their order inside right-to-left text: "שלב 12" -> "12 בלש"
    CHECK(visualOrder(U"שלב 12") == U"12 בלש");
    // A Latin word inside RTL keeps its order and the runs swap: "אב GO גד" -> "דג GO בא"
    CHECK(visualOrder(U"אב GO גד") == U"דג GO בא");
    // Brackets mirror in RTL runs: "(אב)" -> "(בא)"
    CHECK(visualOrder(U"(אב)") == U"(בא)");
    // Hebrew inside an English sentence: only the Hebrew run is reversed.
    CHECK(visualOrder(U"Say אב now") == U"Say בא now");
    // A decimal number stays one number: "3.5 אב" in an RTL line -> "בא 3.5"
    CHECK(visualOrder(U"3.5 אב", Direction::Rtl) == U"בא 3.5");
    // Trailing space stays at the logical end (paragraph level), punctuation joins the RTL run.
    CHECK(visualOrder(U"אב!", Direction::Rtl) == U"!בא");
}

void testArabicShaping() {
    // "سلام" = seen lam alef meem: seen initial, lam+alef ligature (final, joined to seen), meem isolated.
    const auto shaped = shapeArabic(U"سلام");
    CHECK(shaped == U"ﺳﻼﻡ");
    // "باب": beh initial, alef final, beh isolated (alef does not join forward).
    CHECK(shapeArabic(U"باب") == U"ﺑﺎﺏ");
    // Medial: "بيت" beh initial, yeh medial, teh final.
    CHECK(shapeArabic(U"بيت") == U"ﺑﻴﺖ");
    // Harakat are transparent: "بَيت" keeps beh initial and the mark.
    CHECK(shapeArabic(U"بَيت") == U"ﺑَﻴﺖ");
    // Isolated "لا" ligature.
    CHECK(shapeArabic(U"لا") == U"ﻻ");
    // Visual: shaped and reversed.
    CHECK(toVisual(u8(U"سلام")) == u8(U"ﻡﻼﺳ"));
    // Arabic with a placeholder value: "النقاط: 25" keeps 25 in order, at the left end.
    const std::u32string v = decodeUtf8(toVisual(u8(U"نقاط: 25")));
    CHECK(v.substr(0, 2) == U"25");
}

std::string readFile(const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

void testFontSet(const char* fontPath) {
    FontSet fonts;
    CHECK(!fonts.add("not a font", "junk") && fonts.size() == 0);
    const std::string ttf = readFile(fontPath);
    CHECK(!ttf.empty());
    CHECK(fonts.add(ttf, "ui.ttf") && fonts.size() == 1 && fonts.name(0) == "ui.ttf");
    // Noto Sans covers Latin and Cyrillic, not CJK.
    CHECK(fonts.missing("Play — Играть").empty());
    const auto miss = fonts.missing("开始 Play 开始");
    CHECK(miss.size() == 2 && miss[0] == 0x59CB && miss[1] == 0x5F00);
    CHECK(fonts.fontFor(U'A') == 0 && fonts.fontFor(0x5F00) == -1);
    // Metrics grow with size and with length.
    const float a = fonts.measure("Play", 16), b = fonts.measure("Play", 32), c = fonts.measure("Play the game", 16);
    CHECK(a > 10 && a < 60 && b > a * 1.9f && b < a * 2.1f && c > a * 2);
    // A second font fills in only what the first lacks.
    FontSet two;
    CHECK(two.add(ttf, "a") && two.add(ttf, "b") && two.fontFor(U'A') == 0);
    CHECK(std::string(suggestedFont("zh-CN")) == "Noto Sans SC" && std::string(suggestedFont("ja")) == "Noto Sans JP" &&
          std::string(suggestedFont("ko")) == "Noto Sans KR" && std::string(suggestedFont("ar")) == "Noto Sans Arabic" &&
          std::string(suggestedFont("zh-TW")) == "Noto Sans TC" && std::string(suggestedFont("de")).empty());
}

Catalog catalog(const char* json) {
    Catalog c;
    c.merge(Json::parse(json));
    return c;
}

void testTranslationRoundTrip() {
    CHECK(siteLanguages().size() == 9 && siteLanguages()[2] == "zh-CN");
    CHECK(builtinSelfName("de") == "Deutsch" && builtinSelfName("pt-BR") == "Português (Brasil)" && builtinSelfName("xx").empty());
    const Catalog base = catalog(R"({"menu.play": "Play", "hud.gold": "Gold: {amount}",
        "hud.units": {"one": "{count} unit", "other": "{count} units"}, "menu.quit": "Quit"})");
    // A table written by `aiverse_i18n extract`: one translated key, one TODO copy, two missing.
    const std::string raw = "// game - de\n{\n  \"@language\": \"Deutsch\",\n  \"menu.play\": \"Spielen\",\n"
                            "  \"hud.gold\": \"Gold: {amount}\",  // TODO\n}\n";
    const auto todo = todoKeys(raw);
    CHECK(todo.size() == 1 && todo.count("hud.gold"));
    const Catalog target = catalog(raw.c_str());
    const auto pending = pendingStrings(base, "en", target, "de", todo);
    CHECK(pending.size() == 3);   // hud.gold (TODO), hud.units, menu.quit
    const auto st = languageStatus(base, target, "de", todo);
    CHECK(st.total == 4 && st.translated == 1 && st.todo == 1 && st.missing == 2);
    const Json batch = pendingBatch(pending, "de", "en", 2);
    CHECK(batch.getStr("language") == "de" && batch.getStr("direction") == "ltr" && batch["strings"].size() == 2 &&
          batch.getInt("remaining") == 1 && batch["pluralForms"].size() == 2);
    // Answers: one with a wrong placeholder (refused), plural with both forms, the TODO line, a new key.
    const Json answers = Json::parse(R"({"hud.gold": "Gold: {amount}", "menu.quit": "Beenden",
        "hud.units": {"one": "{count} Einheit", "other": "{count} Einheiten"}, "menu.play": "Spielen {x}", "nope": "x"})");
    const ApplyResult r = applyTranslations(raw, base, "en", "de", answers);
    CHECK(r.errors() == 2);   // {x} unknown placeholder, "nope" unknown key
    CHECK(r.applied.size() == 3);
    const Catalog after = catalog(r.text.c_str());
    CHECK(after.find("menu.quit")->text == "Beenden" && after.find("menu.play")->text == "Spielen");
    CHECK(after.find("hud.units")->plural && after.find("hud.units")->forms[int(Plural::Other)] == "{count} Einheiten");
    CHECK(todoKeys(r.text).empty());   // the TODO marker of hud.gold is gone
    CHECK(r.text.find("// game - de") == 0);   // header comment kept
    // Missing plural form and missing placeholder are refused; Japanese takes a string for a plural key.
    const ApplyResult bad = applyTranslations(raw, base, "en", "ru", Json::parse(
        R"({"hud.units": {"one": "{count} отряд", "other": "{count} отряда"}, "hud.gold": "Золото"})"));
    CHECK(bad.errors() == 3 && bad.applied.empty());   // few + many missing, {amount} missing
    const ApplyResult ja = applyTranslations("", base, "en", "ja", Json::parse(R"({"hud.units": "{count} ユニット", "menu.play": "プレイ"})"));
    CHECK(ja.errors() == 0 && ja.applied.size() == 2);
    const Catalog jc = catalog(ja.text.c_str());
    CHECK(jc.meta().at("@language") == "日本語" && jc.find("hud.units")->plural && jc.find("menu.play")->text == "プレイ");
    // The batch shape with "translation" filled in is accepted too.
    const ApplyResult viaBatch = applyTranslations(raw, base, "en", "de",
        Json::parse(R"({"strings": [{"key": "menu.quit", "source": "Quit", "translation": "Beenden"}]})"));
    CHECK(viaBatch.errors() == 0 && viaBatch.applied.size() == 1);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: aiverse_i18n_text_tests <ui.ttf>\n"); return 2; }
    testSourceStrings();
    testUtf8();
    testDirection();
    testHebrewReorder();
    testArabicShaping();
    testFontSet(argv[1]);
    testTranslationRoundTrip();
    std::printf("i18n text tests: ok\n");
    return 0;
}
