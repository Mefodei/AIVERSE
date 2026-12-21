# Игровые механики 5.2.0

В [мастерской](../../examples/native/mechanics520/README.md) доступны 19 команд для 11 механик. [Последний этап](mechanics-520-client.md) охватывает игровую сцену, управление через InputFlow и локальный матч с откатами. Отдельно проверяются физические устройства, удалённый сервер и другие платформы.

## Третий этап

Все 11 механик остаются в разработке. [Общий отчёт](mechanics-520-host.md) содержит проверенные ревизии и ограничения. [Протокол CTest](../evidence/mechanics-520-host-matrix.log.txt) охватывает 27 проверок в каждом из двух числовых режимов.

| Механика | Что проверили на игровом хосте |
|---|---|
| CHRONOS | Проверка владельца при исполнении отложенной команды, сохранение очереди, отказ при повторной доставке. |
| NEXUS | Передача доли теплового импульса между устройствами. Повтор удара двойником не дублирует урон. |
| POLARIS | Управление от CIRCUIT, смена полярности, захват и отпускание одного предмета через Box3D. |
| PALIMPSEST | Восстановление детали, коллайдера и маршрута с расходом одного обломка. |
| OATH | Последствия смены экипировки наступают после подтверждения инвентарём. |
| RESONANCE | Импульс переключает цепь и передаёт урон владельцу разрушения один раз. |
| PARALLAX | Проверка прав, опоры и конкурирующей заявки перед изменением размера, массы и навигации. |
| FORENSICS | История владения меняется вместе с передачей уникального предмета между инвентарями. |
| UMBRA | Опора переносит персонажа и освобождает его при исчезновении владельца. |
| FOLD | Недоступный выход закрывает маршрут и видимость. Отказ не расходует переход. |
| GLYPH | Житель показывает фразу, открывает ворота и делает путь доступным на сетке карты. |

[Тест сетевого отката](../evidence/mechanics-520-host-replay.log.txt) проверяет CHRONOS и NEXUS через локальный транспорт в Fixed. После двух тактов предсказания пакет с историей приходит дважды. Клиент делает один откат и получает ту же контрольную сумму, что и исходная симуляция. В Float проверены локальное сохранение и откат.

Следующие этапы включают подключение к игровым проектам, сохранение и сетевые проверки остальных механик, Studio, MCP и интерактивные демо AIVERSE через WebGPU. До выпуска нужны платформенные проверки и полный Mac quick на дереве интеграции с main.

---

## Архив · второй этап

Для всех 11 механик опубликован следующий проверенный этап. В [дорожной карте](../devlog/systems.json) они остаются в работе. [TRANSMUTE](../gameplay/transmute.md) входит в 5.1.0.

Ветка `feature/aiv520_stage_reports` основана на `origin/5.2.0` [dbbf6c8f6c](https://github.com/chromealex/AIVERSE/commit/dbbf6c8f6c3914b540db037afd7a3e39e7f16e2b). В [предыдущей сводке](https://github.com/chromealex/AIVERSE/blob/dbbf6c8f6c3914b540db037afd7a3e39e7f16e2b/docs/agent-handoffs/mechanics-520-progress.md) зафиксированы начальные этапы. [План реализации и приёмки](../gameplay/mechanics-5.2.md) требует для каждой механики интерактивную сцену AIVERSE с ECS, InputFlow и штатным RHI WebGPU без WebGL.

## Проверенные этапы

Ссылки на код и отчёты закреплены за конкретными коммитами. Проверки выполнены исполнителями на Mac в отдельных ветках. Общая сборка этих веток ещё не проверена.

| Ветка | Код | Отчёт | Что проверили | Следующий шаг |
|---|---|---|---|---|
| `feature/aiv520_chronos` | [6528693f31](https://github.com/chromealex/AIVERSE/commit/6528693f3161e04400accea4eb87a779a95583ee) | [109b3c1f29](https://github.com/chromealex/AIVERSE/blob/109b3c1f29cbe83e21673af9399ba98a49dffe9c/docs/agent-handoffs/chronos-doubles-initial.md) | Clang ASan/UBSan, Fixed и Float. Два рычага, порядок захвата, отмена двойника, загрузка между действиями и совпадение контрольных сумм. | Проверить реальное переподключение и задержку ввода. |
| `feature/aiv520_nexus` | [e77d5e09e2](https://github.com/chromealex/AIVERSE/commit/e77d5e09e2aa84f2c1ed560b6a2231a02a8179ca) | [6decaa3f6e](https://github.com/chromealex/AIVERSE/blob/6decaa3f6e22ff032ca08a471f28bdb0963770fa/docs/agent-handoffs/nexus-initial.md) | Clang ASan/UBSan с Box3D Release. Импульс разделён между телами разной массы, второе тело достигло стены. Проверены повтор события и устаревшие ссылки. | Подключить передачу тепла и восстановление физической сцены. Проверить сочетание с CHRONOS. |
| `feature/aiv520_polaris` | [b143a6dc85](https://github.com/chromealex/AIVERSE/commit/b143a6dc85f5e1772d1d8e212be44a10ced3b119) | [5a333dcf6a](https://github.com/chromealex/AIVERSE/blob/5a333dcf6aebe4c56c5910cad17b5a296ec44c88/docs/agent-handoffs/polaris.md) | Box3D, ASan/UBSan, свободная и закреплённая пары, сенсоры, повторы и устаревшие ссылки. Metal на 4099 парах в каждом режиме. Fixed точен, ошибка Float до 2,76 × 10⁻⁷. | Подключить питание от CIRCUIT, захват детали, ограничение ускорения и отпускание. |
| `feature/aiv520_palimpsest` | [d2b9eddc64](https://github.com/chromealex/AIVERSE/commit/d2b9eddc64f2cb66982f08752f829f51f323c9ac) | [93f3096578](https://github.com/chromealex/AIVERSE/blob/93f3096578bbde1aca1319a845a60bf1f5cb9e11/docs/agent-handoffs/palimpsest-initial.md) | Clang ASan/UBSan, Fixed и Float. Проверены опора, занятый объём и право на уцелевшие обломки перед восстановлением одного фрагмента. | Повторить проверку под блокировкой мира и атомарно обновить конструкцию, коллизии и навигацию. |
| `feature/aiv520_oath` | [6b81a5a433](https://github.com/chromealex/AIVERSE/commit/6b81a5a433fc43300f3026d2f422acc14cea7915) | [d00124df93](https://github.com/chromealex/AIVERSE/blob/d00124df93b9abf775122b9343e56e3763f03947/docs/agent-handoffs/oath-initial.md) | CTest 2/2. Игрок и бот прошли через ECS-инвентарь. Проверены отказ, принуждение, один штраф за нарушение и откат. | Подключить смену экипировки и полное сохранение состояния хоста. |
| `feature/aiv520_resonance` | [68c1291ea1](https://github.com/chromealex/AIVERSE/commit/68c1291ea133866355ee0bc509d89fcb70dcaaad) | [4de0e78a9e](https://github.com/chromealex/AIVERSE/blob/4de0e78a9e1fd0839f954e6af779894a8a02cea1/docs/agent-handoffs/resonance.md) | ASan/UBSan, затухание, циклы и разрывы связей FRACTURE. На Metal 4099 передач и 4099 приёмов. Fixed точен, ошибка Float до 8,29 × 10⁻⁸. | Передать события превышения порога механизмам и разрушению. Сейчас обрабатывается один импульс. |
| `feature/aiv520_parallax` | [69c21f7326](https://github.com/chromealex/AIVERSE/commit/69c21f7326e4649d49a5c01c0bb76fd9a94e9251) | [5f58b01901](https://github.com/chromealex/AIVERSE/blob/5f58b019016c392ff884465e978ee14abeb91d76/docs/agent-handoffs/parallax-initial.md) | Clang ASan/UBSan, Fixed и Float. Предпросмотр учитывает видимость, свободный объём и центральную опору. | Повторно проверить права и конкурирующие заявки, применить размер, массу, коллизии и навигацию одной операцией. |
| `feature/aiv520_forensics` | [50b0d83095](https://github.com/chromealex/AIVERSE/commit/50b0d8309572909cd4e01588d0d4121ae02ed38d) | [bee8f55699](https://github.com/chromealex/AIVERSE/blob/bee8f55699e133eda25aa98a3dadee941c93a3a3/docs/agent-handoffs/forensics-initial.md) | CTest 1/1 и Clang ASan/UBSan. Проверены 11-байтовый архив зрителя, отзыв доступа, поздние обновления, скрытое алиби и восстановление локального представления. | Подключить подтверждённые передачи предметов и сетевую сессию с аутентификацией. |
| `feature/aiv520_umbra` | [f820b8fc7a](https://github.com/chromealex/AIVERSE/commit/f820b8fc7a766dde149c3e22acb0d8a60f70d93e) | [9152fe244a](https://github.com/chromealex/AIVERSE/blob/9152fe244a83a092936eb75120f752815d668c4d/docs/agent-handoffs/umbra.md) | ASan/UBSan и Metal. Опора принята для 220 из 521 кандидата в каждом режиме. Решения совпали с CPU, смещение Fixed точное, отклонение Float до 0,001 м. | Подключить движение персонажа и освобождение опоры при удалении владельца. Проверить разные настройки теней. |
| `feature/aiv520_fold` | [9a93a972ae](https://github.com/chromealex/AIVERSE/commit/9a93a972aefd40546da2a13b01b0c2c639bd6bd9) | [59b24b001f](https://github.com/chromealex/AIVERSE/blob/59b24b001fa4535a796628d3261b0f307883af01/docs/agent-handoffs/fold-initial.md) | Clang ASan/UBSan, Fixed и Float. Тела, лучи и снаряды пересекают шов. Проверены повороты, скорость, циклы и предел в восемь переходов за такт. | Подключить навигацию, видимость и обработку недоступного региона. |
| `feature/aiv520_glyph` | [85842417cc](https://github.com/chromealex/AIVERSE/commit/85842417ccab67493e19fa89c0e20ec1d6d85f85) | [d271242067](https://github.com/chromealex/AIVERSE/blob/d27124206776f46e89bb3c1938bb4d7fee1528ed/docs/agent-handoffs/glyph-initial.md) | CTest 1/1. Фраза открывает ворота через общий обработчик команды. Повторное открытие, смена владельца, устаревшая ссылка и откат проверены на сущностях ECS с наблюдением вызовов сетки. | Проверить сценарий жителей на игровой карте с поиском пути и сетевыми правами. |

## Передача для интеграции

Код и результаты прицельных проверок остаются в рабочих ветках. Перед переносом кода согласовать изменения общих каталогов, CMake, правил и документации. Сохранить все 11 статусов в исходной карте и после объединения повторить генерацию ленты. Проверить каждую функцию по её манифесту на согласованном дереве.

Этот срез не подтверждает готовность выпуска. Предстоят проверка общей сборки, сетевых сценариев, инструментов Studio и MCP, межплатформенные проверки и интерактивные демо. Статус CI проверяется отдельно.
