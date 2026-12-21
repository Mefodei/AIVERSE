# Rating signs in shipped translations

Base `3c3272df409baab18add0cabddad1b748dc05a0f`. The client receives the magnitude of the rating change with `net.rating_up` or `net.rating_down` from `engine/net/NetClient.cpp`. The nine engine catalogs in `engine/assets/lang` supply the sign. English is the source table. English and Russian nest the key under `net`, while the other seven tables use dotted keys. The engine table translation tool edits these files directly.

## Plan

The original `aiverse_i18n fonts --engine engine/assets --engine-tables --lang TAG` reported U+2212 missing for every shipped language. It was the only missing glyph in de, en, es, fr, pt-BR and ru. Use the supported ASCII hyphen-minus with the existing positive magnitude. Keep every placeholder and the positive sign intact. Add a regression for the actual translated network messages, run text and font checks and compare the affected tables. Preserve fonts, artwork, simulation and network code.

## Use ASCII signs throughout the rating catalogs · 163765a4d7795a9326e126b6fafd9f35bed42526

Changed one character in each of `engine/assets/lang/{de,en,es,fr,ja,ko,pt-BR,ru,zh-CN}.json`. A repository search located no other shipped source for this key. The nine `net.rating_up` entries retain their original plus sign. All eighteen messages still use `{delta}`. The regression in `tests/net_tests.cpp` uses each catalog in isolation and calls `net::translate` for both signs. The existing Russian network assertion now expects `Рейтинг -18`. The stage also updates `docs/features/rating-sign-520.json`, `docs/agents/feature-policy.json`, `docs/devlog/systems.json` and the generated `docs/devlog/live/site.json`.

Before the change the new case reported 9 failures in 18 checks. After the change all 18 passed. The [recorded command](../evidence/rating-sign-520.json) takes `NET_TEST`, `TEXT_TEST` and `I18N` pointing to the arm64 Debug network suite, text test and engine translation CLI respectively. [Results](../evidence/rating-sign-520.log.txt) include the passing text test, zero errors and 389 warnings from the engine table check, plus a clean Russian Workshop font check. The original CLI detected U+2212 in all nine tables. It now detects none. The complete font checks pass for six languages. Japanese, Korean and Simplified Chinese still report 509, 457 and 659 missing characters respectively, down by one each from 510, 458 and 660. No fonts changed.

The first full network run mixed base headers with newer integration libraries and crashed. The integration had added fields to both NetClient and RollbackSession. Recompiled this branch's `tests/net_tests.cpp` against the matching headers and archives of the client build at `4f3af956a0fdac23474f61377d438b2a529e511a`, with temporary output separate from the shared build. Ran `aiverse_net_tests` from this checkout so the test read the changed catalogs. All 32 cases passed with 1199 checks and no failures, including the existing network localization case.

[Metal HUD capture](../evidence/rating-sign-520.png) shows the Russian rating loss with the original font. The temporary Workshop fixture called the client UI's `game.tr` on both rating keys with delta 18 and passed the loss to `game.notice`. The background client rendered 1024 × 640 with `--lang ru` and reported no overflow. The capture checks the display independently of the network test. No match result or account rating was changed. No new interactive feature or demo was introduced.

Next run the normal Mac gate on the merged tree. Separate font coverage for East Asian languages remains outside this correction.
