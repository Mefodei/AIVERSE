# Localizing a game

AIVERSE games ship in as many languages as you want. The engine's own strings (menus, lobby, HUD,
pause screen, network messages) already come in the nine languages of the project site: English,
Russian, Simplified Chinese, Japanese, Korean, Spanish, Brazilian Portuguese, German and French. Your
game adds its own texts (game name, maps, unit and ability names, your UI screens) in tables next to
it, and an agent translates them.

Runtime details (table format, plurals, lookup chain, the RmlUi `tr` transform) are in
[engine/i18n/README.md](../engine/i18n/README.md). This page is the workflow.

## 1. Add languages

```sh
aiverse_i18n languages --project my-game --add site          # the 9 site languages
aiverse_i18n languages --project my-game --add ar,he          # any BCP 47 tags
```

Or MCP `i18n_languages_add {"languages": ["site"]}`, or **Localization → Add the 9 site languages** in
Studio. This writes `"languages"` to `game.json` and creates `lang/<tag>.json` for each language
with every translatable key of the game: the game name, map titles and player names, resource,
type, tech, faction and ability names, command labels, and every key your UI documents use. New keys carry the
source text and a `// TODO` mark until they are translated.

For a rule in `commands`, the card and the targeting hint share `scriptCommand.<id>`. The
source text comes from `label` or the command ID when the field is absent. A label such as
`@custom.key` uses that project key directly. Use `@@` for a literal leading at sign.
Translation changes only the client display. The original command ID and payload stay intact.

## 2. Translate with an agent

The agent works in batches:

1. `i18n_pending {"lang": "ja", "limit": 50}` (CLI: `aiverse_i18n pending --lang ja --limit 50`)
   returns the untranslated strings with everything needed to translate them well: the language
   name, its text direction, the plural forms it needs, the placeholders of each string and short
   rules (keep `{placeholders}`, keep UI length, game register).
2. The agent answers `{"key": "translation", ...}` (plural keys take an object with the listed
   forms) and passes it to `i18n_apply {"lang": "ja", "translations": {...}}` (CLI:
   `aiverse_i18n apply --lang ja --in answers.json`).
3. `i18n_apply` checks every answer before writing: the key exists, placeholders match the source,
   every required plural form is there (Russian needs one/few/many/other, Japanese only other), no
   empty text, balanced braces. Accepted answers replace the line in place and drop its `// TODO`;
   refused ones are listed with the reason and stay pending. Comments and layout of the file stay.
4. Repeat until `i18n_status` shows no TODO.

In Studio, **Localization → Translate** shows the same list with input fields and a
**Copy task for the agent** button that puts the batch on the clipboard.

Engine tables are translated the same way with `"scope": "engine"` (CLI `--engine-tables`): that is
how the nine site languages of `engine/assets/lang/` were made.

## 3. Fonts: CJK, Arabic, Hebrew, Thai...

The engine UI font covers Latin, Cyrillic and Greek. Other scripts need a font in the game:

```sh
aiverse_i18n fonts --project my-game
# ja: error: 513 characters have no glyph in any UI font (engine/fonts/ui.ttf): ...
#   fix: put a font that covers them (Noto Sans JP) into the game, e.g. fonts/ja.ttf, and add
#        "@font": "fonts/ja.ttf" to lang/ja.json
```

Put the font into the game and name it in the language's table:

```jsonc
{
  "@language": "日本語",
  "@font": "fonts/NotoSansJP-Regular.otf",     // several: "a.ttf, b.ttf"
  ...
}
```

The UI uses that font only for characters the game's own font lacks, so Latin text keeps its look.
The check counts the engine strings the player will see in that language too. TrueType, OpenType
(CFF) and font collections (`.ttc`) all work. The fonts of the *other* languages are registered as
well, but read only when some text needs them: the language picker draws every language's own
name (日本語, العربية) without keeping every CJK font in memory on screens that never show one.

## 4. Right-to-left languages

Arabic, Hebrew, Persian, Urdu and the other RTL languages need no extra work in the game:

- the font engine shapes Arabic letters (initial, medial, final and isolated forms, lam-alef
  ligatures) and puts each line in visual order (Unicode bidirectional algorithm: numbers and Latin
  words inside Arabic text keep their order, brackets mirror);
- every UI document gets class `rtl`, and the default theme starts text at the right edge. Mirror
  your own layouts with `.rtl` rules in your stylesheet (`.rtl .row { flex-direction: row-reverse; }`).

`"@direction": "rtl"` or `"ltr"` in a table overrides the language's own direction.

## 5. Does the text fit?

Translations are often longer than English (German +30%, Russian +20%). Two checks:

- `i18n_fit_estimate` (CLI `aiverse_i18n fit`): instant, no game run. Measures each translation with
  the real fonts and lists the ones much wider than the source (default 1.5×).
- `i18n_fit_check`: runs the real game client for each language on a small phone (default iPhone SE)
  and reports every text that overflows its box or is cut by a clipping parent or by the screen
  edge, after real layout with real fonts. The pseudo-locale `qps` (every string accented and ~35%
  longer) is included by default, so you can find tight layouts before any translation exists.
  `"screenshots": true` adds a picture of each run that has problems.

Fix a problem by shortening the translation (apply it again) or by giving the layout room.

## 6. Switching language in the game

The engine menu has a language picker; Lua can call `game.setLanguage("ja")`. The switch is live:
RmlUi re-evaluates every `{{ 'key' | tr(lang) }}`, data names are re-translated, the language's
fonts load and the text direction changes, all without reloading documents. The choice is saved per
player. `--lang ja` on the client command line, or `AIVERSE_LANG=ja`, forces a language for a test.

## Reference

| Task | MCP | CLI (`aiverse_i18n`) |
|---|---|---|
| Progress per language | `i18n_status` | `status` |
| Add languages | `i18n_languages_add` | `languages --add` |
| Strings to translate | `i18n_pending` | `pending` |
| Write translations | `i18n_apply` | `apply --in` |
| Missing glyphs | `i18n_fonts` | `fonts` |
| Width estimate | `i18n_fit_estimate` | `fit` |
| Real layout check | `i18n_fit_check` | (client: `AIVERSE_UI_TEXT_REPORT`) |
| Tables and documents | `ui_validate` | `check`, `extract` |

All ops take `"scope": "engine"` to work on `engine/assets/lang/` instead of the game.
