import { useEffect, useState } from 'react';

/** Studio interface language. One setting for every Studio window and every plugin window. */
export type StudioLocale = 'en' | 'ru';
export const STUDIO_LOCALES: ReadonlyArray<{ id: StudioLocale; label: string }> = [
  { id: 'en', label: 'English' },
  { id: 'ru', label: 'Русский' },
];
const KEY = 'aiverse.studio.locale';
const EVENT = 'aiverse:locale-change';

export function isLocale(value: unknown): value is StudioLocale {
  return value === 'en' || value === 'ru';
}

export function readLocale(): StudioLocale {
  try {
    const stored = window.localStorage.getItem(KEY);
    return isLocale(stored) ? stored : 'en';
  } catch { return 'en'; }
}

export function saveLocale(locale: StudioLocale): void {
  try { window.localStorage.setItem(KEY, locale); } catch { /* private mode: this window only */ }
  document.documentElement.lang = locale;
  window.dispatchEvent(new CustomEvent(EVENT, { detail: locale }));
}

/** Calls back when this window or another Studio window (same origin, `storage` event) changes the language. */
export function observeLocale(callback: (locale: StudioLocale) => void): () => void {
  const local = (event: Event) => { const value = (event as CustomEvent).detail; if (isLocale(value)) callback(value); };
  const other = (event: StorageEvent) => { if (event.key === KEY) { const value = readLocale(); document.documentElement.lang = value; callback(value); } };
  window.addEventListener(EVENT, local);
  window.addEventListener('storage', other);
  return () => { window.removeEventListener(EVENT, local); window.removeEventListener('storage', other); };
}

export function useLocale(): StudioLocale {
  const [locale, setLocale] = useState(readLocale);
  useEffect(() => observeLocale(setLocale), []);
  return locale;
}

/** Catalog text keyed by language: the Studio language, then English, then any. */
export function pickText(texts: Record<string, string> | undefined, locale: StudioLocale, fallback = ''): string {
  if (!texts) return fallback;
  return texts[locale] || texts.en || Object.values(texts)[0] || fallback;
}

/** Plugin locale protocol (aiverse-panel-1 windows, see docs/handoff/studio-html5/plugin-windows.md):
 * the panel posts {type:'aiverse:get-locale'} to its parent; Studio answers {type:'aiverse:locale', locale}
 * and sends the same message again on every change. A panel that gets no answer uses 'en'. */
export const LOCALE_REQUEST = 'aiverse:get-locale';
export const LOCALE_MESSAGE = 'aiverse:locale';
export function localeMessage(locale: StudioLocale) { return { type: LOCALE_MESSAGE, locale } as const; }
export function isLocaleRequest(data: unknown): boolean {
  return !!data && typeof data === 'object' && (data as { type?: unknown }).type === LOCALE_REQUEST;
}

type Strings = Record<string, string>;
/** Shell strings. Missing Russian entries fall back to English. */
const RU: Strings = {
  'Project map':'Карта проекта', 'Capture grid':'Сетка записи', 'Map view':'Вид карты',
  'The open project has unsaved changes. Showing the capture grid.':'В проекте есть несохранённые изменения. Показана сетка записи.',
  'The project or map differs from the recording. Showing the capture grid.':'Проект или карта не совпадают с записью. Показана сетка записи.',
  'The open map changed. Reload the capture for a new plan.':'Карта изменилась. Обновите запись, чтобы заново получить план.',
  'This scene has no planar terrain. Showing the capture grid.':'В сцене нет плоской сетки местности. Показана сетка записи.',
  'Map identity unavailable. Showing the capture grid.':'Не удалось проверить карту. Показана сетка записи.',
  'Select a colored cell to inspect its slowest frame. Rings mark camera positions.':'Выберите цветную клетку для разбора её самого долгого кадра. Кольца отмечают позиции камеры.',
  'Outside the map or missing coordinates':'Вне карты или без координат',
  'Sampled scene plan':'Упрощённый план сцены', 'Stride':'Шаг', 'Host scope groups':'Группы замеров хоста',
  'Reproduction':'Повторы', 'Original frame within budget':'Исходный кадр в бюджете',
  'Not reproduced':'Не воспроизведено', 'Inconsistent repeats':'Нестабильные повторы', 'Reproduced':'Воспроизведено',
  'Improved':'Улучшение', 'Regressed':'Регрессия', 'Unchanged':'Без изменений',
  'Camera replay':'Повтор камеры', 'Match and camera replay':'Повтор матча и камеры',
  'Same build':'Одна сборка', 'Maximum repeat drift':'Максимальная разница при повторе',
  'Check AIVERSE_PULSE_REPRODUCTION and reload the report.':'Проверьте AIVERSE_PULSE_REPRODUCTION и обновите отчёт.',
  'Data source':'Источник данных', 'Capture':'Запись', 'Map survey':'Обход карты', 'Experiment':'Эксперимент',
  'Report snapshot':'Снимок отчёта', 'Reading report':'Чтение отчёта', 'Reload report':'Обновить отчёт',
  'Check AIVERSE_PULSE_SURVEY and reload the report.':'Проверьте AIVERSE_PULSE_SURVEY и обновите отчёт.',
  'Check AIVERSE_PULSE_EXPERIMENT and reload the report.':'Проверьте AIVERSE_PULSE_EXPERIMENT и обновите отчёт.',
  'Timeline':'Шкала времени', 'Resources':'Ресурсы', 'Peak frame time by interval':'Пик времени кадра по интервалам',
  'GPU peak':'Пик GPU', 'No intervals recorded':'Нет измеренных интервалов', 'Budget line':'Порог кадра',
  'Peaks in one interval can come from different frames.':'Внутри интервала пики могут приходиться на разные кадры.',
  'Capture window':'Окно записи', 'Full session':'Вся сессия', 'Sample mix unknown':'Состав выборок неизвестен',
  'Frames per window':'Кадров в каждом окне', 'Associated resources':'Связанные ресурсы',
  'Resource ID':'Код ресурса', 'Host peak':'Пик на хосте', 'Samples':'Замеры', 'No resource samples':'Нет замеров ресурсов.',
  'Excess time covers whole frames. Resources can overlap. An association does not establish a cause.':'Превышение рассчитано по целым кадрам. На один кадр могут приходиться несколько ресурсов. Связь не доказывает причину.',
  'Memory':'Память', 'Metric':'Метрика', 'First sample':'Первый замер', 'Last sample':'Последний замер',
  'Peak frame':'Кадр пика', 'No memory samples':'Нет замеров памяти', 'Memory and streaming':'Память и подгрузка',
  'Streaming peaks':'Пики подгрузки', 'New stalls':'Новые задержки', 'Process footprint':'Память процесса',
  'Working set':'Рабочий набор', 'Wasm heap':'Куча Wasm', 'Available memory':'Доступная память',
  'Texture bytes':'Память текстур', 'Buffer bytes':'Память буферов', 'Textures of unknown size':'Текстур неизвестного размера',
  'Buffers of unknown size':'Буферов неизвестного размера', 'Types pending':'Типов в очереди',
  'Variants pending':'Вариантов в очереди', 'Stalls to date':'Задержек с начала сессии', 'Loaded types':'Загружено типов',
  'Cached models':'Моделей в кеше', 'GPU textures':'Текстуры GPU', 'Wait':'Ожидание', 'Prepare':'Подготовка', 'Load':'Загрузка',
  'Through endFrame':'До завершения endFrame', 'Until next host frame':'До входа в следующий кадр хоста',
  'Lanes':'Полосы', 'Lane':'Полоса',
  'Inspect a lane by selecting its recording in AIVERSE_PULSE_CAPTURE before launching Studio.':'Для разбора полосы укажите её запись в AIVERSE_PULSE_CAPTURE до запуска Studio.',
  'Model LOD':'Детализация моделей', 'Texture detail':'Детализация текстур', 'Changed pixels (>16/255)':'Изменённые пиксели (>16/255)',
  'Shadows':'Тени', 'Post-processing':'Постобработка', 'Run':'Прогон', 'Level':'Уровень',
  'Paired differences':'Попарные разницы', 'Repeat drift':'Разница при повторе',
  'GPU differences require full coverage in both runs. These results are descriptive.':'Разница по GPU видна при полном покрытии обоих прогонов. Замеры сами по себе не доказывают причину.',
  'Local capture':'Локальная запись', 'Frames':'Кадры', 'Frame p95':'Кадр p95', 'Peak':'Пик',
  'Over budget':'Сверх бюджета', 'Excess time':'Превышение', 'Peak frame time · XZ':'Пик времени кадра · XZ',
  'Height slice':'Слой по высоте', 'All heights':'Все высоты', 'Region · XYZ · yaw':'Регион · XYZ · угол',
  'Each cell shows the highest peak among the listed groups. Blank cells have no displayed samples.':'В клетке показан максимум среди групп в списке. Для пустых клеток в списке нет замеров.',
  'No camera positions':'Нет позиций камеры', 'No camera or region samples':'Нет данных о камере или регионе',
  'Outside host body':'Вне замера хоста',
  'Host':'Хост', 'Yaw':'Угол', 'Tick':'Тик', 'Trigger':'Триггер', 'Host scopes':'Участки кода хоста',
  'GPU passes':'Проходы GPU', 'No GPU pass timings':'Нет замеров отдельных проходов GPU',
  'Scopes can overlap. Bars are relative to the longest scope in each column.':'Интервалы могут пересекаться. Полосы показывают долю от максимума в колонке.',
  'Increases vs. matching in-budget frames':'Рост затрат относительно похожих кадров в бюджете',
  'No comparable increases':'Сопоставимого роста нет', 'Matching sample mix':'Состав выборок совпадает',
  'Sample mix differs':'Состав выборок отличается', 'Matching route':'Маршрут совпадает',
  'Route unknown':'Маршрут неизвестен', 'Routes differ':'Маршруты различаются', 'Baseline':'Эталон',
  'Current':'Текущая', 'GPU samples':'Замеры GPU', 'Positioned frames':'Кадры с позицией',
  'Compare identical hardware, settings and cache conditions. These differences do not establish a cause.':'Сравнивайте на одном устройстве с одинаковыми настройками и состоянием кеша. Разница сама по себе не доказывает причину.',
  'Capture changed. Reload the overview.':'Запись изменилась. Обновите сводку.',
  'Check AIVERSE_PULSE_BASELINE and retry.':'Проверьте AIVERSE_PULSE_BASELINE и повторите сравнение.',
  'Could not load this frame. Check the ID and reload.':'Кадр недоступен. Проверьте номер и обновите данные.',
  'Set AIVERSE_PULSE_CAPTURE before launching Studio, then open a valid recording.':'До запуска Studio укажите корректную запись в AIVERSE_PULSE_CAPTURE.',
  'Target FPS':'Цель FPS', 'Cell size':'Размер клетки', 'Reload capture':'Обновить запись',
  'Native Studio required':'Откройте панель в Studio', 'Reading capture':'Чтение записи',
  'Situations':'Ситуации', 'Frame':'Кадр', 'Compare':'Сравнить', 'Worst frame':'Самый долгий кадр',
  'Event associations':'Связь с событиями', 'No recorded events':'Событий нет',
  'Frames with event context':'Кадры с контекстом событий', 'An association does not establish a cause.':'Связь не доказывает причину.',
  'Inspect':'Разобрать', 'Frame ID':'Номер кадра',
  'File': 'Файл', 'Edit': 'Правка', 'Window': 'Окно',
  'Hierarchy':'Иерархия', 'Inspector':'Инспектор', 'Assets':'Ресурсы', 'Console':'Консоль', 'Agent':'Агент',
  'Scene & Editing':'Сцена и редактирование', 'World & Terrain':'Мир и рельеф',
  'Rendering & Materials':'Рендеринг и материалы', 'Effects & Environment':'Эффекты и окружение',
  'Animation & Rigging':'Анимация и риггинг', 'Characters':'Персонажи', 'Assets & Modeling':'Ресурсы и моделирование',
  'Gameplay & Logic':'Игра и логика', 'Runtime & Diagnostics':'Выполнение и диагностика', 'Project & Publishing':'Проект и публикация',
  'Focus graph':'Развернуть граф', 'Restore graph':'Свернуть граф', 'Compact nodes':'Компактные узлы',
  'Trace branch':'Подсветить ветвь', 'Minimap':'Мини-карта', 'Asset thumbnail size':'Размер миниатюр',
  'Rename':'Переименовать', 'Duplicate all':'Дублировать все', 'Delete all':'Удалить все',
  'Player properties':'Свойства игрока', 'Add wave':'Добавить волну', 'Add trigger':'Добавить триггер',
  'Add area':'Добавить зону', 'Paint this region':'Рисовать этот регион', 'Copy reference':'Скопировать ссылку',
  'Show game objects in Scene':'Показать игровые объекты в сцене',
  'Draw area':'Нарисовать зону', 'Focus in Scene':'Показать в сцене', 'Auto refresh preview':'Обновлять предпросмотр автоматически',
  'Reference copied':'Ссылка скопирована', 'Cannot copy reference':'Не удалось скопировать ссылку',
  'Record actions':'Действия с записью', 'Rename object':'Переименовать объект',
  'Change owner':'Сменить владельца', 'Change type':'Сменить тип',
  'Neutral':'Нейтральные', 'Hostile':'Враждебные', 'Player':'Игрок',
  'Select all of this type':'Выделить все объекты этого типа', 'Open type in Rules':'Открыть тип в правилах',
  'Hide group':'Скрыть группу', 'Show group':'Показать группу', 'Lock group':'Заблокировать группу',
  'Unlock group':'Разблокировать группу', 'Group actions':'Действия с группой',
  'Drop objects to change owner':'Перетащите объекты, чтобы сменить владельца',
  'Select only map objects':'Выберите только объекты карты',
  'Group scene objects by':'Группировка объектов', 'Scene order':'Порядок сцены',
  'Type':'Тип', 'Owner → type':'Владелец → тип',
  'Undo panel move':'Отменить перенос панели',
  'Before':'Перед',
  'Last tab':'В конец',
  'Tab with':'Вкладка рядом с',
  'Add tab':'Добавить вкладку',
  'Split':'Разделить',
  'left':'слева',
  'right':'справа',
  'top':'сверху',
  'bottom':'снизу',
  'Pin assets':'Закрепить ресурсы', 'Unpin assets':'Открепить ресурсы',
  'Hide assets':'Скрыть ресурсы','Show assets':'Показать ресурсы','Maps':'Карты','Graphite':'Графит',
  'Project Hub…': 'Центр проектов…', 'Open Project…': 'Открыть проект…', 'Migrate Project…': 'Обновить формат проекта…', 'New / Open Map…': 'Создать / открыть карту…',
  'Save': 'Сохранить', 'Save As…': 'Сохранить как…', 'Undo': 'Отменить', 'Redo': 'Повторить',
  'Duplicate': 'Дублировать', 'Delete': 'Удалить', 'Frame Selected': 'Показать выделенное', 'Frame All': 'Показать всё',
  'Align': 'Выравнивание', 'Preferences…': 'Настройки…', 'Find Window…': 'Найти окно…', 'Appearance': 'Оформление',
  'Light theme': 'Светлая тема', 'Dark theme': 'Тёмная тема', 'Workspaces': 'Рабочие области',
  'Command Palette…': 'Палитра команд…', 'Welcome Tour…': 'Знакомство со Studio…', 'Language': 'Язык',
  'Plugins': 'Плагины', 'Plugin Manager': 'Менеджер плагинов',
  'Editor settings': 'Настройки редактора', 'UI scale': 'Масштаб интерфейса', 'Reset scale to 100%': 'Сбросить масштаб до 100%',
  'Search or run…': 'Поиск и команды…',
  // Plugin Manager
  'Installed for this user across all projects': 'Устанавливаются для пользователя во все проекты',
  'Desktop Studio required': 'Нужна настольная Studio',
  'Open this panel in the desktop app to manage plugins.': 'Откройте эту панель в настольном приложении, чтобы управлять плагинами.',
  'Check for updates': 'Проверить обновления', 'Reload': 'Обновить',
  'Reading plugins…': 'Читаю плагины…', 'Checking the catalog…': 'Проверяю каталог…', 'Installing…': 'Устанавливаю…',
  'Updating…': 'Обновляю…', 'Removing…': 'Удаляю…', 'Plugin operation failed': 'Операция с плагином не удалась',
  'Install': 'Установить', 'Remove': 'Удалить', 'Cancel': 'Отмена', 'Confirm removal': 'Подтвердить удаление',
  'Installed': 'Установлен', 'Not installed': 'Не установлен', 'Update available': 'Есть обновление',
  'Restart required': 'Нужен перезапуск', 'Not available for this platform': 'Нет сборки для этой платформы',
  'Installed version': 'Установлена', 'Running': 'Запущена', 'Available': 'Доступна', 'Source': 'Источник', 'Requires': 'Требует',
  'Windows': 'Окна', 'HTML window': 'HTML-окно', 'Native code': 'Нативный код',
  'Restart Studio and any running MCP servers to apply the change.': 'Перезапустите Studio и запущенные MCP-серверы, чтобы применить изменения.',
  'Project files are kept.': 'Файлы проектов сохранятся.',
  'Not in the catalog': 'Нет в каталоге', 'In the catalog': 'В каталоге', 'Check installation': 'Проверьте установку',
  'No plugins in the catalog yet.': 'В каталоге пока нет плагинов.', 'No newer releases found.': 'Новых версий нет.',
  'Open': 'Открыть', 'Website': 'Сайт',
  'Enable': 'Включить', 'Disable': 'Выключить', 'Disabled': 'Выключен', 'Enabling…': 'Включаю…', 'Disabling…': 'Выключаю…',
  'Studio plugin': 'Плагин Studio', 'Access': 'Доступ', 'Permissions': 'Разрешения', 'none': 'нет',
  'Sandboxed': 'В песочнице', 'Full access': 'Полный доступ',
  'Plugin did not load': 'Плагин не загрузился',
  'Full access to Studio and this computer': 'Полный доступ к Studio и к этому компьютеру',
  'This plugin runs inside Studio and can change any window, project and file your user account can reach. Install it only if you trust its author.':
    'Плагин работает внутри Studio и может менять любые окна, проекты и файлы, доступные вашей учётной записи. Устанавливайте его, только если доверяете автору.',
  'Install anyway': 'Всё равно установить',
  'Search plugins': 'Поиск плагинов', 'Filter plugins': 'Фильтр плагинов', 'All': 'Все', 'Updates': 'Обновления',
  'No plugins match the search.': 'Ничего не найдено.', 'Select a plugin': 'Выберите плагин',
  'Its description, screenshots, versions and requirements open here.': 'Здесь откроются описание, скриншоты, версии и зависимости.',
  'All plugins': 'Все плагины', 'Preview': 'Предварительная версия', 'Release notes': 'Описание выпуска',
  'Version': 'Версия', 'Download size': 'Размер загрузки', 'Platform': 'Платформа', 'Any': 'Любая', 'License': 'Лицензия',
  'Dependencies': 'Зависимости', 'Required by': 'Нужен для', 'Nothing': 'Нет', 'Installs with it': 'Установится вместе с ним',
  'Try again': 'Попробовать снова', 'The plugin did not register this window.': 'Плагин не зарегистрировал это окно.',
  'Reload plugin': 'Перезагрузить плагин', 'Running now': 'Работает', 'Plugin is off': 'Плагин выключен',
  'Plugin did not start': 'Плагин не запустился', 'Plugin skipped': 'Плагин пропущен', 'Safe mode': 'Безопасный режим',
  'Safe mode: no plugin code runs in Studio windows until you turn it off.': 'Безопасный режим: код плагинов не запускается в окнах Studio, пока вы его не выключите.',
  'Author': 'Автор', 'Verified author': 'Подтверждённый автор', 'Signed by the author': 'Подписано автором', 'This build is not signed by its author, so Studio will refuse to install it with full access.': 'Эта сборка не подписана автором, поэтому Studio откажется ставить её с полным доступом.', 'The author is not verified.': 'Автор не подтверждён.',
  'Remove it first.': 'Сначала удалите его.', 'Remove or disable it first.': 'Сначала удалите или отключите его.',
  'Connecting to download': 'Подключение для загрузки',
  'Dev mode': 'Режим разработчика', 'Install from folder': 'Установить из папки', 'Reload from folder': 'Перезагрузить из папки',
  'Local': 'Локальный', 'Plugin folder (full path)': 'Папка плагина (полный путь)', 'Turn on Dev mode': 'Включить режим разработчика',
  'Dev mode: plugins install from a folder on this computer without the catalog, signatures or review, full-access ones included. Turn it on only for plugins you write or trust.':
    'Режим разработчика: плагины ставятся из папки на этом компьютере без каталога, подписи и проверки, в том числе с полным доступом. Включайте его только для своих плагинов или тех, которым доверяете.',
  'Turning Dev mode off disables plugins installed from a folder.': 'При выключении режима разработчика плагины из папки отключаются.',
  'Installed from a folder on this computer.': 'Установлен из папки на этом компьютере.',
  'Run sdk.py digest after editing, then reload.': 'После правок запустите sdk.py digest и перезагрузите.',
  'Installing from folder…': 'Установка из папки…', 'Reloading from folder…': 'Перезагрузка из папки…', 'Switching Dev mode…': 'Переключение режима разработчика…',
  'Enabled': 'Включён', 'Screenshots and videos': 'Скриншоты и видео', 'Previous': 'Назад', 'Next': 'Далее',
  'Preparing download…': 'Готовлю загрузку…', 'Downloading': 'Скачиваю', 'Installing': 'Устанавливаю',
  // Plugin windows
  'Loading plugin…': 'Загружаю плагин…', 'Plugin window unavailable': 'Окно плагина недоступно',
  'Open a project first': 'Сначала откройте проект',
  // Catalog window and asset packs
  'Installed packages': 'Установлено',
  'Apply environments to': 'Применять окружения к',
  'Catalog': 'Каталог',
  'Category': 'Категория',
  'Contents': 'Содержимое',
  'Every package of the project was restored from aiverse.lock.': 'Все пакеты проекта восстановлены из aiverse.lock.',
  'In this pack': 'В этом паке',
  'Installed asset packs': 'Установленные паки',
  'Installs to': 'Ставится в',
  'Licence': 'Лицензия',
  'Loading the catalog': 'Загружаю каталог',
  'Map': 'Карта',
  'Needs': 'Требует',
  'No project open': 'Проект не открыт',
  'No project': 'Нет проекта',
  'Nothing found.': 'Ничего не найдено.',
  'Open a project': 'Откройте проект',
  'Pack files are read-only. Editing makes a copy in the project; models and textures stay in the pack.': 'Файлы пака только для чтения. Правка создаёт копию в проекте; модели и текстуры остаются в паке.',
  'Packages are installed into the open project: its game.json lists them and aiverse.lock pins their files.': 'Пакеты ставятся в открытый проект: game.json их перечисляет, aiverse.lock фиксирует их файлы.',
  'Packages': 'Пакеты',
  'Project packages need attention': 'Пакетам проекта нужно внимание',
  'Remove anyway': 'Всё равно удалить',
  'Restore from aiverse.lock': 'Восстановить из aiverse.lock',
  'Search the catalog': 'Поиск по каталогу',
  'Search': 'Найти',
  'Search: rocks, terrain, characters…': 'Поиск: камни, terrain, персонажи…',
  'Size': 'Размер',
  'This package is fetched into the package cache by tools; it is not copied into projects.': 'Этот пакет загружается инструментами в кэш пакетов и не копируется в проекты.',
  'engine': 'движок',
  'files': 'файлов',
  'install': 'установить',
  'installed with it': 'ставится вместе с ним',
  'installed': 'установлен',
  'missing or changed files.': 'отсутствующие или изменённые файлы.',
  'removed': 'удалён',
  'with': 'с',
  'Add to project': 'Добавить в проект',
  'Add to rules': 'Добавить в правила',
  'Apply to map': 'Применить к карте',
  'Environments': 'Окружения',
  'Looks': 'Облики',
  'Make a copy': 'Сделать копию',
  'Materials': 'Материалы',
  'Models': 'Модели',
  'Prefabs': 'Префабы',
  'Scenes': 'Сцены',
  'Wardrobe': 'Гардероб',
  'Characters (VIVID)': 'Персонажи (VIVID)',
  'Textures': 'Текстуры',
  'Templates': 'Шаблоны',
  'Audio': 'Звук',
  'Effects': 'Эффекты',
  'Interface': 'Интерфейс',
  'Scripts': 'Скрипты',
  'Tools': 'Инструменты',
};

export function tr(locale: StudioLocale, text: string): string {
  return locale === 'ru' ? RU[text] ?? text : text;
}
