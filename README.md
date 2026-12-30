# COH2-Fixing

Лёгкий open-source прокси-патч (`version.dll`) для **Company of Heroes 2** (Steam, x64, `RelicCoH2.exe` v4.0.24336.0), который исправляет старые движковые баги Relic без модификации файлов игры на диске.

> **English summary:** Lightweight open-source `version.dll` proxy patch for *Company of Heroes 2* (Steam x64) that fixes Windows keyboard layout unloading on non-English systems, sticky `Alt` after Alt-Tab, alt-tab/minimized lockstep pacing spikes, injects hidden GPU-saving render flags, and optionally unlocks the 8-thread engine cap — without modifying `RelicCoH2.exe` or `.sga` archives on disk.

---

## Что исправляет v1.1.1

### 1. Пропадает языковая панель и переключение раскладки Windows
* **Причина:** при инициализации клавиатуры (`RelicCoH2.exe`, RVA `0x00B00E10`) игра вызывает `LoadKeyboardLayoutA("00000409", KLF_NOTELLSHELL)` для перемаппинга хоткеев, а затем **безусловно** вызывает `UnloadKeyboardLayout(usLayout)`, не проверяя, была ли английская (US) раскладка установлена у пользователя заранее. Если основной язык системы не английский (например, русский), Windows позволяет выгрузить `00000409`, в системе остаётся одна раскладка, индикатор языка пропадает, а `Alt+Shift` / `Win+Space` перестают работать.
* **Решение:** IAT-хуки `USER32.dll!LoadKeyboardLayoutA` и `USER32.dll!UnloadKeyboardLayout` запоминают уже существующие раскладки (при старте DLL и перед вызовом `LoadKeyboardLayoutA`) и блокируют их выгрузку.

### 2. Ускорение / замедление («качели» скорости) в сети после Alt-Tab
* **Причина:**
  1. Когда окно свёрнуто (`bCanRender == 0`), главный цикл (`RVA 0x004BE411`) вызывает жёсткий `Sleep(50)` — игра обрабатывает тики и отправляет сетевые команды в фоне на ~15 Гц (или медленнее из-за троттлинга Windows 10/11).
  2. После разворачивания срабатывает адаптивный регулятор `NetPeriod::Update`: раздутая за время лага очередь (`PACKET_QUEUE_INCREASE_TIME = 2 с`) спадает только раз в **`10` секунд** (`PACKET_QUEUE_DECREASE_TIME`), вызывая длительные качели между `0.80x` (ускорение) и `1.25x` (замедление).
* **Решение:**
  * Уменьшение `Sleep(50)` в главном цикле до настраиваемого `MinimizedSleepMs` (по умолчанию **`5` мс**).
  * Уменьшение `PACKET_QUEUE_DECREASE_TIME` с `10` с до настраиваемого `NetQueueDecreaseTimeSec` (по умолчанию **`4` с**).
  * Отключение фонового троттлинга питания/таймеров Windows 10/11 (`SetProcessInformation` / `ProcessPowerThrottling`), `timeBeginPeriod(1)` и приоритет процесса `ABOVE_NORMAL`.
  * *Примечание:* если лагает/сворачивается другой игрок, lockstep-задержка на его стороне не лечится клиентским патчем.

### 3. «Залипание» клавиши Alt после Alt+Tab *(новое в v1.1.0)*
* **Причина:** функция `ResyncPressedKeys` (`RVA 0x00B02BD6`) опрашивает `GetAsyncKeyState` при возврате фокуса, когда пользователь ещё отпускает `Alt+Tab`, и защёлкивает левый `Alt` (вращение камеры) в состоянии «нажат».
* **Решение:** сабклассинг окна `Plat::Window` + хук `USER32.dll!GetAsyncKeyState`: при потере фокуса отправляется синтетический `WM_KEYUP` / `WM_SYSKEYUP` для `VK_MENU`, а во время обработки `WM_SETFOCUS` / `WM_ACTIVATE` состояние `Alt` не подхватывается как зажатое.

### 4. Скрытые параметры рендера из `[Graphics]` *(исправлено в v1.1.1)*
* Автоматически дописывает реальные движковые флаги в командную строку через IAT-хуки `api-ms-win-crt-runtime-l1-1-0.dll!_get_narrow_winmain_command_line` (основной путь `WinMainCRTStartup`, RVA `0x01B789D4`), а также `GetCommandLineW` / `GetCommandLineA` (если флаг не указан вручную в Steam):
  * `-noreflections` — отключает двойной рендер отражений в воде.
  * `-shadowSize 1024 -cubeShadowSize 256` — фиксирует разрешение shadow map.
  * `-nodisplacement` — отключает displacement-деформацию.
  * `-disableAlienFX` — отключает инициализацию RGB AlienFX.
  * (Опционально `-noshadows` и `-oldRainSplashes`.)

### 5. Опциональное снятие лимита 8 потоков *(новое в v1.1.0)*
* `GetMaxThreads` (`RVA 0x00AFB2F0`) в движке жёстко режет пул потоков на `8`. Параметр `MaxThreads` (`9..64`, по умолчанию `0` = стандартные `8`) снимает этот лимит для современных многопоточных CPU.

---

## Установка и удаление

### Установка (готовый релиз)
1. Скачайте `COH2-Fixing-v1.1.1.zip` со страницы [Releases](https://github.com/Shtirlitc69/COH2-Fixing/releases).
2. Распакуйте **`version.dll`** и **`coh2_fixing.ini`** в папку с `RelicCoH2.exe`, например:
   ```text
   ...\Steam\steamapps\common\Company of Heroes 2\
   ```
3. Запустите игру как обычно. После запуска рядом появится файл диагностики `coh2_fixing.log`.

### Удаление
Просто удалите `version.dll`, `coh2_fixing.ini` и `coh2_fixing.log` из папки игры.

---

## Настройка (`coh2_fixing.ini`)

| Секция | Параметр | По умолчанию | Описание |
| :--- | :--- | :--- | :--- |
| `[Fixes]` | `FixKeyboardLayout` | `1` | Блокирует удаление предустановленных раскладок Windows |
| `[Fixes]` | `FixMinimizedSleep` | `1` | Заменяет `Sleep(50)` в главном цикле при свёрнутом окне |
| `[Fixes]` | `MinimizedSleepMs` | `5` | Значение `Sleep` в фоне (`1..50` мс) |
| `[Fixes]` | `FixNetQueueRecovery` | `1` | Ускоряет спад раздутой сетевой очереди после лага |
| `[Fixes]` | `NetQueueDecreaseTimeSec` | `4` | Интервал `PACKET_QUEUE_DECREASE_TIME` (`2..30` с, ванилла `10`) |
| `[Fixes]` | `FixStickyAlt` | `1` | Сбрасывает «залипший» `Alt` при Alt+Tab |
| `[Graphics]` | `NoReflections` | `1` | Добавляет `-noreflections` |
| `[Graphics]` | `ShadowSize` | `1024` | Добавляет `-shadowSize N` (`0` = по умолчанию, `256..4096`) |
| `[Graphics]` | `CubeShadowSize` | `256` | Добавляет `-cubeShadowSize N` (`0` = по умолчанию, `64..1024`) |
| `[Graphics]` | `NoShadows` | `0` | Добавляет `-noshadows` |
| `[Graphics]` | `NoDisplacement` | `1` | Добавляет `-nodisplacement` |
| `[Graphics]` | `DisableAlienFX` | `1` | Добавляет `-disableAlienFX` |
| `[Graphics]` | `OldRainSplashes` | `0` | Добавляет `-oldRainSplashes` |
| `[Performance]` | `DisablePowerThrottling` | `1` | Отключает EcoQoS / троттлинг таймеров Windows 10/11 |
| `[Performance]` | `HighResTimer` | `1` | Включает `timeBeginPeriod(1)` |
| `[Performance]` | `ProcessPriority` | `above_normal` | Приоритет процесса: `normal` / `above_normal` / `high` |
| `[Performance]` | `MaxThreads` | `0` | Снимает лимит `8` потоков (`0` = ванилла, `9..64`) |
| `[General]` | `EnableLog` | `1` | Писать лог `coh2_fixing.log` |

---

## Рекомендуемые параметры запуска Steam

```text
-window -fullwindow -lockMouse -nomovies
```

* `-window -fullwindow` — режим окна без рамки: при Alt-Tab не срабатывают `SetFullscreenState(FALSE)` и `SW_MINIMIZE`, окно не уходит в `DXGI_STATUS_OCCLUDED`.
* `-lockMouse` — удерживает курсор внутри окна (актуально для 2+ мониторов).
* `-nomovies` — пропускает вступительные ролики.
* *(Флаг `-forceactive`, который часто советуют на форумах, в бинарнике CoH2 **не существует** — это остаток советов от первой части.)*
* *(Избегайте `-notriplebuffer` вместе с включённым VSync на 60 Гц — двойная буферизация роняет FPS с 58 сразу до 30.)*

---

## Заметки по производительности CoH2

* **DXVK (Vulkan) на NVIDIA Pascal / GPU-упоре:** по реальным замерам на ноутбуке *Ryzen 5 3550H + GTX 1050 3 GB* DXVK v3.2.1 оказался **медленнее нативного DX11** на ~4–5 FPS (уход в `Binding model: Legacy` и внутренняя подмена vendor ID в DXVK). DXVK имеет смысл тестировать прежде всего на CPU-ограниченных системах и AMD/Intel GPU, а при упоре в видеокарту лучше оставаться на нативном DX11.
* **Скрытые параметры в `configuration_system.lua`:** даже при пресете «Средне» меню может оставлять включёнными `ambocclquality = 1` (SSAO), `reflections = 1` и `raindetail = 1`.
* **Windows 11:** включите *Оптимизации для оконных игр* для лучшего frame pacing в `-window -fullwindow`.

---

## Безопасность для мультиплеера

* **`RelicCoH2.exe` и `.sga`-архивы на диске не изменяются** — Authenticode-подпись и проверка `CalculateFileCrc` (`RVA 0x004BD8B0`) по файлу `.exe` полностью сохраняются.
* Патч использует только уникальное сигнатурное сканирование `.text` (применяется, только если найдено ровно 1 совпадение).
* Логика симуляции и детерминизм (контрольные суммы кадров / Sync Error) **не затрагиваются**.
* `version.dll` — чистая x64-прокси-библиотека, статически слинкованная (`/MT`), пересылает все 17 экспортов `System32\version.dll` с точными ординалами.

---

## Сборка из исходников

Требуется **Visual Studio 2019/2022** с компонентом **C++ x64 build tools** (`cl.exe`, `ml64.exe`, `link.exe`).

```bat
build.bat
install.bat
```

## Техническая документация

Подробный разбор с RVA, дизассемблерными фрагментами и описанием механизмов находится в [docs/TECHNICAL_ANALYSIS.md](docs/TECHNICAL_ANALYSIS.md).

## Лицензия

[MIT](LICENSE)
