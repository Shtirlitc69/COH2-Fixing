# COH2-Fixing

Лёгкий open-source прокси-патч (`version.dll`) для **Company of Heroes 2** (Steam, x64, `RelicCoH2.exe` v4.0.24336.0), который исправляет старые движковые баги Relic без модификации файлов игры на диске.

> **English summary:** Lightweight open-source `version.dll` proxy patch for *Company of Heroes 2* (Steam x64) that fixes Windows keyboard layout unloading on non-English systems and reduces alt-tab/minimized lockstep pacing spikes — without modifying `RelicCoH2.exe` or `.sga` archives on disk.

---

## Что исправляет v1.0.0

### 1. Пропадает языковая панель и переключение раскладки Windows
* **Причина:** при инициализации клавиатуры (`RelicCoH2.exe`, RVA `0x00B00E10`) игра вызывает `LoadKeyboardLayoutA("00000409", KLF_NOTELLSHELL)` для перемаппинга хоткеев, а затем **безусловно** вызывает `UnloadKeyboardLayout(usLayout)`, не проверяя, была ли английская (US) раскладка установлена у пользователя заранее. Если основной язык системы не английский (например, русский), Windows позволяет выгрузить `00000409`, в системе остаётся одна раскладка, индикатор языка пропадает, а `Alt+Shift` / `Win+Space` перестают работать.
* **Решение:** IAT-хуки `USER32.dll!LoadKeyboardLayoutA` и `USER32.dll!UnloadKeyboardLayout` запоминают уже существующие раскладки (при старте DLL и перед вызовом `LoadKeyboardLayoutA`) и блокируют их выгрузку. Временная раскладка (если US-английской действительно не было) по-прежнему корректно выгружается.

### 2. Ускорение / замедление («качели» скорости) в сети после Alt-Tab
* **Причина:**
  1. Когда окно свёрнуто (`bCanRender == 0`), главный цикл (`RVA 0x004BE411`) вызывает жёсткий `Sleep(50)` — игра обрабатывает тики и отправляет сетевые команды в фоне на ~15 Гц (или медленнее из-за троттлинга Windows 10/11).
  2. После разворачивания срабатывает адаптивный регулятор `NetPeriod::Update`: раздутая за время лага очередь (`PACKET_QUEUE_INCREASE_TIME = 2 с`) спадает только раз в **`10` секунд** (`PACKET_QUEUE_DECREASE_TIME`), вызывая длительные качели между `0.80x` (ускорение) и `1.25x` (замедление).
* **Решение:**
  * Уменьшение `Sleep(50)` в главном цикле до настраиваемого `MinimizedSleepMs` (по умолчанию **`5` мс**).
  * Уменьшение `PACKET_QUEUE_DECREASE_TIME` с `10` с до настраиваемого `NetQueueDecreaseTimeSec` (по умолчанию **`4` с**).
  * Отключение фонового троттлинга питания/таймеров Windows 10/11 (`SetProcessInformation` / `ProcessPowerThrottling`), `timeBeginPeriod(1)` и приоритет процесса `ABOVE_NORMAL`.
  * *Примечание:* если лагает/сворачивается другой игрок, lockstep-задержка на его стороне не лечится клиентским патчем.

---

## Установка и удаление

### Установка (готовый релиз)
1. Скачайте `COH2-Fixing-v1.0.0.zip` со страницы [Releases](https://github.com/Shtirlitc69/COH2-Fixing/releases).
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
| `[Performance]` | `DisablePowerThrottling` | `1` | Отключает EcoQoS / троттлинг таймеров Windows 10/11 |
| `[Performance]` | `HighResTimer` | `1` | Включает `timeBeginPeriod(1)` |
| `[Performance]` | `ProcessPriority` | `above_normal` | Приоритет процесса: `normal` / `above_normal` / `high` |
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

---

## Советы по производительности CoH2 на современных ПК (Windows 10/11)

1. **DXVK (Vulkan-транслятор для DX11):** движок CoH2 сильно упирается в один поток при отрисовке DX11 draw-call'ов. Установка `d3d11.dll` + `dxgi.dll` из [DXVK](https://github.com/doitsujin/dxvk/releases) (x64) нередко заметно улучшает стабильность FPS и микрофризы на современных GPU. *(В отличие от `version.dll`, тестируйте DXVK на своей видеокарте.)*
2. **Оптимизации для оконных игр (Windows 11):** *Параметры → Система → Дисплей → Графика → Изменить стандартные параметры графики → Оптимизации для оконных игр* (снижает задержку и улучшает frame pacing в `-window -fullwindow`).
3. **Самые «тяжёлые» настройки графики:**
   * `Shadows` (Medium вместо High/Ultra) — один из главных потребителей CPU/GPU.
   * `SnowDetail` (1–2 вместо 3) — сильно просаживает FPS на зимних картах.
   * `Physics` (Medium вместо High) — экономит время основного потока во время артиллерийских обстрелов.
   * `AntiAliasing` (выкл. или драйверный пресет) — встроенный AA дорогой и мылит картинку.
4. **Ограничение FPS:** в драйвере GPU можно выставить лимит чуть ниже частоты монитора для ровного времени кадра без скачков нагрузки на одно ядро.
5. **Очистка «залипшего» Alt:** если после Alt-Tab камера крутится как при зажатом Alt, просто нажмите `Alt` один раз.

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

Или с нестандартным путём к игре:

```bat
install.bat "D:\Games\Steam\steamapps\common\Company of Heroes 2"
```

---

## Техническая документация

Подробный разбор с RVA, дизассемблерными фрагментами и описанием механизмов находится в [docs/TECHNICAL_ANALYSIS.md](docs/TECHNICAL_ANALYSIS.md).

## Лицензия

[MIT](LICENSE)
