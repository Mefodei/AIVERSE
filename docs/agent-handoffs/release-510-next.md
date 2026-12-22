# Передача выпуска AIVERSE 5.1.0

Начни с AGENTS.md и актуального origin/main. Для работы создай своё дерево от main. Не вливай эту ветку повторно. Ветка codex/integrate-510-final хранит историю интеграции и эту записку.

## Что уже сделано

- В main отправлен squash 0dd4c0dcb55ec1b72b559f40650cbfafadd644a3. Он завершает перенос 5.1.0 по 339f4f4909dea190e8b87e4a2287ded03a587fd2 включительно. До 0299a50d48 изменения уже пришли через #657. Не повторяй перенос #658–660.
- [CI ветки](https://github.com/chromealex/AIVERSE/actions/runs/51065743129) прошёл 15 заданий после повторов Android (HTTP 429) и macOS (не хватало временного места). На Windows оба проблемных теста прошли с RUN_SERIAL без изменения порогов.
- Mac quick arm64 на 187ff239e0a87e5dcfeade42f59f2f9545f083e2 прошёл 1077 тестов, 7 пропущено, 0 падений. На x86_64 остались риски таймаута Metal и нестабильного восстановления на тике 96. Подробности в [отчёте](main-510-android-depth.md).
- [Site](https://github.com/chromealex/AIVERSE/actions/runs/51147739564) опубликовал этот main. Pose performance прошёл. [Отдельный CI main](https://github.com/chromealex/AIVERSE/actions/runs/51147739180) ещё выполнялся при передаче. Сначала проверь его результат и новые коммиты.
- Последний опубликованный релиз v5.0.0. Тег 5.1.0 не создавался. Сайт показывает 5.1.0 как следующую версию.

## До выпуска

1. Синхронизируй main. Отдельно интегрируй через squash проверенное исправление Release из codex/release-webgpu-510 на f2fc666dac230ce93e825545caf7748599c148a8. Оно ещё не в main. [Пробная сборка](https://github.com/chromealex/AIVERSE/actions/runs/51034391016) на c4d89bb169cef0d80c9d5862de9f942c8fba9299 прошла 8 из 8, WebGPU и резервный WebGL2 проверены. Публикация и обновление builds пропущены. Это проверка сценария на базе 9ab57827cf с номером 5.0.0, не приёмка финальных пакетов 5.1.0.
2. Согласуй состав выпуска. В дорожной карте 58 готовых пунктов, MIMIC в работе и восемь планов. Пересмотри heat-phase-change, distributed-world-sim, deformable-matter, material-contact-sound, spatial-sound-propagation, description-to-mechanics, neural-materials, map-softlock-check. Не объявляй их готовыми автоматически.
3. Физическую камеру MIMIC пользователь оставил на ручную приёмку. Не активируй камеру и не закрывай её записью. Для FLiTo разрешён только импорт разрешённых экспортов. Отдельного разрешения на использование модели нет.
4. Подготовь номер в CMakeLists.txt и заметки в docs/devlog/releases.json по [черновику](release-510-preview.json). Обнови связанные файлы версии и сайт по контракту. Сначала зафиксируй изменения общих файлов, затем перепроверь отчёты, иначе они снова устареют.
5. Перезапусти затронутые проверки и обнови доказательства с реальными командами, SHA, логами и хешами. Не перепривязывай результаты к непроверенному SHA. Сверь [исходный перечень](release-510-acceptance.md), [публикацию](release-510-publication.md) и изменения ниже. Сохрани ветку codex/evidence-510-workshop для проверки происхождения 66fd502f.
6. Проверь итоговый Mac quick, CI, манифесты и пробную упаковку точного кандидата через Release с publish=false. Проверь комплект платформ, содержимое архивов, контрольные суммы и приватные пути. Перед тегом и публикацией нужно явное разрешение пользователя на выпуск. Ранее разрешена только пробная сборка.

## Повторная проверка отчётов

На 0dd4c0dcb5 команда python3.12 -B tools/agents/audit_compliance.py --base 773b14710f --head HEAD проверила 57 изменённых манифестов. Из 129 диагностик 126 связаны с устареванием 32 отчётов в 34 манифестах. Ещё три относятся к одной ручной проверке MIMIC. Этот диапазон Git не совпадает с исходным списком 54 манифестов. Три манифеста последнего squash отдельно прошли строгую проверку. Общие изменения затрагивают CMakeLists.txt, docs/devlog/live/site.json и реестр флагов.

Имена ниже указаны относительно docs/evidence. Повторяющиеся отчёты сгруппированы.

| Отчёт | Манифесты |
|---|---|
| cpu-budget-510-4756de8.json | asset-license-ledger |
| desktop-qa-773b14710f.json | asset-license-ledger, flito-image-to-3d |
| ledger-example-773b14710f.json | asset-license-ledger |
| network-feed-38fe19dd48.json | multiplayer-wave-one, project-place, replica-fields, typed-ecs-replication |
| network-platform-a738060947.json | multiplayer-wave-two |
| network-tail-66098cc11b.json | multiplayer-wave-two |
| pr657-shared-38fe19dd48.json | transmute |
| pr657-shared.json | compute-gpu-twins |
| pr657-workshop-38fe19dd48.json | fold, forensics, glyph, oath, palimpsest, parallax, rating-sign-520, tests-tools-off-520, transmute |
| pr657-workshop-99e6ca9dee.json | chronos-doubles, nexus, polaris, resonance, umbra |
| pr657-workshop.json | compute-gpu-twins |
| pub4-bake-dbf6bb66d0.json | lightbake-extensions |
| pub4-bench-38fe19dd48.json | grass-ecosystem-traits, living-ecosystem-traits, terraweave-photo-foliage |
| pub4-desktop-38fe19dd48.json | sprite-deformation |
| pub4-eco-38fe19dd48.json | grass-ecosystem-traits, living-ecosystem-traits, terraweave-photo-foliage |
| pub4-mac-38fe19dd48.json | sprite-deformation |
| pub4-mimic-38fe19dd48.json | video-mocap |
| pub4-motion-0602c5a441.json | motion-director |
| pub4-platform-38fe19dd48.json | grass-ecosystem-traits, living-ecosystem-traits, terraweave-photo-foliage |
| pub4-portal-38fe19dd48.json | grass-ecosystem-traits, living-ecosystem-traits, sprite-deformation, terraweave-photo-foliage |
| pub4-simd-38fe19dd48.json | simd-hot-loops |
| pub4-sprite-38fe19dd48.json | sprite-deformation |
| pub4-web-38fe19dd48.json | grass-ecosystem-traits, living-ecosystem-traits, sprite-deformation, terraweave-photo-foliage |
| qa3-combined-66098cc11b.json | asset-license-ledger |
| qa3-vivid-66098cc11b.json | flito-image-to-3d |
| strata-dual-510.json | strata-vertex-pages |
| studio-publication-510.json | asset-license-ledger, flito-image-to-3d, strata-vertex-pages |
| studio-vertex-import-510.json | flito-image-to-3d, strata-vertex-pages |
| web-startup-773b14710f.json | web-map-ready, web-transfer |
| workshop-bad-seeds-ba95c22557.json | multiplayer-wave-nineteen |
| workshop-loss-510.json | multiplayer-wave-nineteen |
| workshop-loss-interruption-510.json | multiplayer-wave-nineteen |

## Состав выпуска (2026-12-22)

Владелец решил выпустить 5.1.0 вместе с деревьями из PR 661. Восемь пунктов, к которым не приступали, перенесены в 5.2.0. Кроме них в main ещё не хватает моря NEREID (PR 663 и 664) и исправления Release. Всё это собрано на ветке `claude/project-thread-l28plj` и ждёт проверок.

Этот шаг меняет только данные сайта и эту записку, база 0dd4c0dcb5. Выполнены `build.py feed`, `build.py check` (337 записей, 0 ошибок) и `git diff --check`. Mac quick NOT RUN: изменения подпадают под исключение для документации и данных сайта.
