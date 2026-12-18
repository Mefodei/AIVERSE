# Окна редактора AIVERSE

Новые панели HTML Studio делайте по [руководству по UI Studio](../studio-ui-agent-guide.md) и
[общей дизайн-системе](../studio-design-system.md).

## Предпросмотр игры в HTML Studio

1. Откройте вкладку Game. Чтобы Scene оставалась на виду, выберите **Open in New Window** в меню дока Game.
2. Выберите устройство в панели Game. Кнопки **Landscape** и **Portrait** поворачивают его, **Safe area** включает
   предпросмотр безопасной зоны. Размеры указаны в логических точках экрана.
3. Выберите **Project menu**, чтобы начать с меню проекта. Щёлкните по области просмотра, чтобы передать ей ввод.
   Кнопки воспроизведения находятся в заголовке.

## Окна ImGui удалены в 5.0

Редактор Dear ImGui (`aiverse_editor`, `apps/editor/*.cpp`, `apps/editor/windows/`) удалён в 5.0. Новые окна
редактора делайте панелями HTML Studio: создайте заготовку командой `python3 tools/studio/new_panel.py` и следуйте
руководствам выше. Операции редактора для агентов добавляйте в `apps/editor/core/<Subsystem>Ops.cpp` (см.
[покрытие MCP](../agents/mcp-coverage.md)). Прежние идентификаторы окон открывают соответствующие панели Studio;
соответствие — в [инвентаре переноса](../studio-html5-parity.md#window-inventory).
