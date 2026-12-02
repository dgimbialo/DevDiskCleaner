# DevDiskCleaner: план (версія 2)

Чистильник диска C для розробника на C++ (MFC + WinAPI) з MCP-сервером для агентів.
Видаляє лише те, що відтворюється, переносить великі речі на D або зовнішній SSD
і показує, якому проєкту потрібна кожна річ.

Дата: 2026-12-02. Диск C: зайнято 533 ГБ, вільно 51 ГБ. Диск D: вільно 96 ГБ.
Усі цифри нижче виміряні на цьому комп'ютері (лише читання, нічого не змінено).

---

## 1. Що займає місце на C (виміряно)

| Де | ГБ | Що всередині (найбільше) |
|---|---|---|
| `C:\Users\dgimbialo` | 238 | AppData 98, Documents 22.5, iCloudPhotos 18.4, STM32Cube 15.9, .mchp_packs 14.8, Downloads 14.3, .claude 9.8, .platformio 7.3, .stm32cubeide 6.2, .torizon 4.9 |
| `C:\Program Files` | 94 | Visual Studio 18 (2026) 15.4 + 2022 19.0, Microchip MPLABX/xc8/xc16 16.7, WindowsApps 16.5, KiCad 4.5, Office 4.4, dotnet 3.7, Docker 2.9 |
| `C:\Program Files (x86)` | 52 | Visual Studio 2019 16.9, BCGSoft 12.7, Windows Kits 3.2, National Instruments 2.7, VS 14.0 (тулсет v140) 2.2 |
| `C:\Windows` | 41 | WinSxS 10.5, System32 9.8, assembly 8.5, Installer 6.0 |
| `C:\ProgramData` | 39 | **Microsoft\VisualStudio\Packages 19.7** (кеш інсталятора VS), National Instruments 7.5, Package Cache 3.0 |
| `pagefile.sys` | 22 | файл підкачки |
| `hiberfil.sys` | 15.9 | гібернація / швидкий запуск |
| `C:\ST`, `C:\Qt`, `C:\vcpkg`, `C:\msys64` | 8.9 / 8.3 / 1.7 / 1.4 | STM32CubeIDE 1.14.1 + CubeCLT 1.18.0; Qt Tools 4.3, 6.4.3 2.2, 5.15.1 0.6 |

Найбільші "сюрпризи" в AppData:

| Шлях | ГБ | Що це |
|---|---|---|
| `AppData\Local\Microsoft\vscode-cpptools` | 11.5 | IntelliSense кеш VS Code C++ (ipch 4.9 + бази по робочих папках). Перебудовується сам |
| `AppData\Local\Claude-Data\...\vm_bundles` | 10.3 | Образ віртуальної машини Claude Desktop. Скачається знову, якщо знадобиться |
| `.claude\projects` | 9.6 | Історія розмов Claude Code (scanscore_for_vol 6.2). Видалення = втрата історії сесій |
| `AppData\Local\Arduino15` | 8.0 | packages 5.2 + **staging 2.7** (скачані архіви, вже розпаковані) |
| `AppData\Local\Microsoft\Edge`, `Google` | 4.1 / 2.4 | профілі браузерів, частина: кеш |
| `AppData\Roaming\Code` | 3.8 | кеші VS Code, workspaceStorage 1.6 |
| `AppData\Local\vcpkg` | 3.6 | бінарний кеш і скачані інструменти vcpkg |
| `AppData\Local\Temp` | 2.6 | тимчасові файли |
| `.stm32cubeide\.jxbrowser-*` | 6.2 | вбудований браузер; 7.35.1 і 7.37.2 (2 ГБ) старі версії |

## 2. Що потрібно проєктам (скановано D:\WORK_PROJECTS і D:\My_project)

Пріоритет: `D:\WORK_PROJECTS` (робота) вище за `D:\My_project`.
Активність визначається за датою останнього коміту і останньої зміни коду.

### Робочі проєкти

| Проєкт | Остання зміна | Збірка | Компілятор (тулсет) | Windows SDK | Інше |
|---|---|---|---|---|---|
| scanscore_for_vol, ScanScore Copy, _ss4_before_port, scanscore | 2026-12 | CMake, генератор **"Visual Studio 16 2019"** | MSVC 14.29.30133 (v142) | 10.0.26100 | Qt 5.15.1 msvc2019_64, vcpkg, MFC |
| drumscriobhpro, piobmasterpro | 2026-12 | .sln VS 2022 | **v140 (VS 2015)** | 10.0.19041 | MFC |
| LiveTranslator, ScanScoreTrialTool, DragDropHtmlEditor | 2026-06...11 | CMake / .sln VS 2022 | v143 (MSVC 14.44) | 10.0.26100 | Qt 6.4.3 (DragDrop) |
| ModbusEmulator | 2026-07 | CMake + Ninja | MSVC 14.29 (v142) | | Qt 6.4.3 |
| HMIDeployment | 2024-07 | CMake + Ninja | MSVC 14.29 (v142) | | Qt 6.4.3. Ти кажеш, що вже не використовується |
| onyx | 2026-06 (git 2022) | .sln | v100...v143 | 8.1, 26100 | MFC |
| forte | 2026-01 (git 2021) | .sln VS 2015 | v110_xp, v140 | 8.1 | MFC, **BCGControlBar Pro** (12.7 ГБ, більше ніхто не використовує) |
| bandora, bandora_old | 2024-07 | .sln | v141, v143 | 8.1, 17134, 19041 | MFC |

Старі `.vcxproj` усередині ScanScore з v100 / Windows7.1SDK / SDK 17134 / 17763 не збираються
(ці тулсети й SDK на комп'ютері відсутні), тобто їм нічого не треба.

### Особисті проєкти (коротко)

- v143 / VS 2022: war_monitor, youtube_chat, free_lan_comunicator (Qt 6.4.3 + vcpkg), MidiViewer, FastAcqWinApp, TDS_520A_GPIB (NI-VISA), FastAcq, MidiTest, QtLicenseScanner.
- v145 / VS 2026: _learn_C++, Learn_cpp, interactive_learn_C++.
- v141 / v141_xp / SDK 8.1 (старі MFC, Windows XP/7): pixel_editor, web_service, web_service_2, DevicesManagerApp, Radar_MFC, test_ai, test_1.
- Мікроконтролери: STM32 FW_H7 V1.11.1 / V1.12.1, FW_WL V1.2.0 (+ V1.1.0, якої немає), CubeCLT 1.18.0; Microchip xc16 v2.10; PlatformIO atmelavr + espressif32.

## 3. Visual Studio: що реально треба

### Що встановлено (зі state.json інсталятора)

| Тулсет | VS 2019 | VS 2022 | VS 2026 (18) | Кому потрібен |
|---|---|---|---|---|
| v140 (VS 2015) | так | так | **неможливо** | drumscriobhpro, piobmasterpro (активні!), forte, Radar_MFC, test_ai |
| v141 14.16 | так | так | так | старі MFC проєкти, bandora |
| v141_xp | так | так | **неможливо** | pixel_editor (збірка під XP/Win7) |
| v142 14.29.30133 | так | так | так | ScanScore, ModbusEmulator, HMIDeployment |
| v142 14.20 / 14.28 / 14.29.30037 | так | | | нікому |
| v143 14.44 | | так | немає (у 2026 офіційно доступні лише 14.30...14.43, перевірити) | більшість проєктів |
| v143 14.36 / 14.37 | | так | | лише test_1 (2023 рік, 14.37) |
| v145 14.52 | | | так | навчальні проєкти |
| Windows SDK 8.1 | окремий Windows Kit, **не належить жодній VS** | | | старі MFC |
| Windows SDK 10.0.19041 / 22621 / 26100 | 19041 | 19041, 22621, 26100 | 22621, 26100 | різні |

Розміри окремих версій MSVC: 14.29 = 4.7 ГБ (є тричі, у кожній VS!), 14.16 = 2.2 ГБ (теж тричі),
14.36 = 2.6, 14.37 = 1.6, 14.20 + 14.28 + 14.29.30037 = 3.2.

### Висновок

- **VS 2019 можна прибрати (~17 ГБ разом з її пакетами).** Унікально вона потрібна лише як
  CMake генератор "Visual Studio 16 2019" для ScanScore. Той самий компілятор 14.29 вже є у VS 2022 і VS 2026,
  тож ScanScore можна генерувати так: `cmake -G "Visual Studio 17 2022" -A x64 -T v142 ...`.
  Бінарники будуть зібрані тим самим MSVC 14.29.30133. Windows SDK 8.1 при цьому залишиться,
  бо він встановлений окремо. Це рішення стосується робочого проєкту: варто погодити з командою
  і оновити `Doc\compiling.md`.
- **VS 2022 поки що прибрати не можна.** Тільки вона дає v140 (drumscriobhpro, piobmasterpro зараз
  в активній роботі), v141_xp і MSVC 14.44 (v143), а це більшість проєктів.
- **VS 2026 залишити як основну на майбутнє**, але з неї можна прибрати дублікати 14.16 і 14.29
  (~7 ГБ), якщо проєкти на v141/v142 відкривати у VS 2022.
- **Портування, щоб у майбутньому залишити одну VS 2026:** drumscriobhpro і piobmasterpro з v140
  на v143/v145 (бінарна сумісність v140...v145 гарантована Microsoft, але MFC-код треба перезібрати й перевірити),
  pixel_editor без XP-збірки, старі v141 проєкти на v143. Після цього можна видаляти VS 2022 (~19 ГБ).
- **Кеш інсталятора VS: 19.7 ГБ** у `ProgramData\Microsoft\VisualStudio\Packages`. Прибирається
  через Visual Studio Installer: "Змінити" > вкладка "Розташування встановлення" > зняти галочку
  "Зберігати кеш завантаження після встановлення". Папку `_Instances` чіпати не можна.

### Етапи для VS (від безпечного до складного)

| Етап | Що | Звільнить | Зміни в проєктах |
|---|---|---|---|
| 1 | Вимкнути кеш інсталятора VS | ~19.7 ГБ | немає |
| 1 | Видалити MSVC 14.36 і 14.37 з VS 2022 | ~4.2 ГБ | test_1 перегенерувати |
| 2 | ScanScore на генератор VS 2022 + `-T v142`, потім видалити VS 2019 | ~17 ГБ | генератор CMake, документація |
| 2 | Прибрати дублікати 14.16 / 14.29 з VS 2026 | ~7 ГБ | відкривати v141/v142 у VS 2022 |
| 3 | Портувати v140, v141_xp, v141 проєкти, видалити VS 2022 | ~19 ГБ | так, по кожному проєкту |

## 4. Скільки можна звільнити (оцінка)

| Група | ГБ | Рівень |
|---|---|---|
| Кеш інсталятора VS | 19.7 | 🟢 через інсталятор |
| vscode-cpptools кеш | 11.5 | 🟢 (ще й перенести шлях кешу на D) |
| Temp, Arduino15 staging, STM32 zip-архіви, старі jxbrowser, кеші VS Code / браузерів | ~12 | 🟢 |
| npm, pip, vcpkg бінарний кеш | ~6.5 | 🟡 скачається знову |
| Невикористані STM32 FW (H7 V1.11.2, WL V1.3.0) | 4.2 | 🟠 жоден проєкт не використовує |
| MSVC 14.36 / 14.37 / VS 2019 / дублікати у VS 2026 | 4.2 / 17 / 7 | 🟠 див. розділ 3 |
| Claude vm_bundles | 10.3 | 🟠 якщо не користуєшся VM режимом Claude Desktop |
| Гібернація `hiberfil.sys` | 15.9 | 🟠 `powercfg -h off` (зникне гібернація і швидкий запуск) |
| **Разом видаленням** | **~100+** | |

Перенести на D або зовнішній SSD (звільнить C, нічого не втрачаючи):

| Що | ГБ | Як |
|---|---|---|
| iCloudPhotos | 18.4 | налаштування iCloud (папка або "оптимізувати сховище") |
| STM32Cube\Repository | 15.9 | налаштування CubeMX/CubeIDE (Repository folder) |
| .mchp_packs | 14.8 | налаштування MPLAB X (Packs) або junction |
| Downloads | 14.3 | архів на зовнішній SSD (ISO, інсталятори) |
| BCGSoft | 12.7 | junction на D (потрібен лише forte) |
| Documents\ViberDownloads, Recordings | 9.4 | налаштування Viber / ручне перенесення |
| .platformio | 7.3 | `PLATFORMIO_CORE_DIR` |
| Arduino15 packages | 5.2 | `directories.data` у arduino-cli.yaml / налаштуваннях IDE |
| pagefile.sys | 22 | частину або весь на D (системне налаштування) |

## 5. Як програма вирішує, що робити

Рівні (кожна знахідка показується, нічого не ховається):

| Рівень | Що це | За замовчуванням |
|---|---|---|
| 🟢 Безпечно | Відтворюється автоматично, нічого не качається | вибрано |
| 🟡 Кеш пакетів | Відтвориться, але треба скачати | не вибрано |
| 🟠 Не використовується | Версія SDK / тулсета / FW, на яку немає посилань у проєктах | не вибрано, з поясненням |
| 🔴 Використовується | Є посилання з проєкту | видно в списку з написом "може зламати <проєкт> (<файл>: <ключ>), остання зміна <дата>"; вибрати можна лише після окремого підтвердження |
| ⛔ Заборонено | Системне й особисте: `Windows\Installer`, `WinSxS` (лише DISM), `_Instances` VS, `.ssh`, налаштування і пам'ять Claude, D:\WORK_PROJECTS, D:\My_project | вибрати неможливо |

Індекс проєктів (головна відмінність від усіх аналогів):

- Корені проєктів з пріоритетом: `D:\WORK_PROJECTS` (робота), `D:\My_project` (особисте). Можна додати інші.
- Читає: `CMakeCache.txt` (генератор, `Qt*_DIR`, `VCPKG_ROOT`, `CMAKE_TOOLCHAIN_FILE`, шляхи до `cl.exe`),
  `CMakePresets.json`, `*.vcxproj` (`PlatformToolset`, `WindowsTargetPlatformVersion`, `UseOfMfc`, `QtInstall`, `AdditionalIncludeDirectories`),
  `*.props`, `*.sln` (версія VS), `*.pro`, `vcpkg.json`, `platformio.ini`, `*.ioc` (FW пакет), MPLAB `nbproject`, `sdkconfig`, `global.json`.
- Порівнює версії, а не лише шляхи (MSVC 14.29.30133, Qt 5.15.1, FW_H7 V1.11.1, SDK 10.0.19041).
- Активність проєкту: дата останнього коміту і зміни коду. Проєкт можна позначити "архівний"
  (наприклад HMIDeployment): тоді його залежності показуються як "потрібно лише архівному проєкту".
- Інвентар VS: `vswhere`, `state.json` кожної інсталяції, реєстр Windows Kits.
  Показує матрицю "тулсет / SDK: яка VS дає, яким проєктам треба" (як у розділі 3) і план етапів.
- Невідомі великі папки: усе, що більше N ГБ і не покрито правилами, показується як "невідомо, перевір".

Дії:

- Видалення: у Корзину (`IFileOperation`) або назавжди; журнал кожного шляху і розміру.
- Рідні команди, де вони є: `dotnet nuget locals all --clear`, `pip cache purge`, `npm cache clean --force`,
  `docker builder prune`, `DISM /Online /Cleanup-Image /StartComponentCleanup`, `vs_installer modify --remove ...`,
  очищення `SoftwareDistribution\Download` з зупинкою `wuauserv`, `cleanmgr /sagerun`.
- Перенесення (див. розділ 6).
- Перед діями: перевірка запущених процесів (devenv, Code, MPLAB, STM32CubeIDE, Docker, Claude), пропуск заблокованих файлів,
  не заходити в junction/symlink.
- Перший запуск: лише показ (dry run).

## 6. Перенесення на D або зовнішній SSD

Три способи, програма вибирає найбезпечніший доступний:

1. **Налаштування самого інструмента / змінна середовища** (найкраще): `NUGET_PACKAGES`, `PIP_CACHE_DIR`, `npm_config_cache`,
   `VCPKG_DEFAULT_BINARY_CACHE`, `PLATFORMIO_CORE_DIR`, `IDF_TOOLS_PATH`, `CARGO_HOME` / `RUSTUP_HOME`, `ANDROID_AVD_HOME`,
   `C_Cpp.intelliSenseCachePath` (VS Code), Repository folder (STM32), Packs (MPLAB), Disk image location (Docker).
   Точні назви перевіряти в документації кожного інструмента.
2. **Перенести + NTFS junction** (`CreateDirectory` + `FSCTL_SET_REPARSE_POINT`): для того, що не вміє змінювати шлях
   (BCGSoft, частина Microchip). Лише на внутрішній диск (D), бо якщо зовнішній SSD відключено, інструмент зламається.
3. **Архів на зовнішній SSD**: для холодних даних (старі ISO, інсталятори, старі FW zip, записи). Без junction,
   з маніфестом `archive.json`, щоб можна було повернути одною кнопкою.

Кожне перенесення: копіювання з перевіркою (розмір + хеш вибірково), лише потім видалення оригіналу,
запис у журнал, кнопка "Повернути назад".

## 7. Архітектура програми (C++, MFC + WinAPI)

```
DevDiskCleaner/
  core/            статична бібліотека C++20 без MFC: правила, сканер, індекс проєктів,
                   інвентар VS/SDK, дії (видалення, перенесення, рідні команди), журнал
  gui/             DevDiskCleaner.exe: MFC (діалогове вікно), WinAPI де простіше
  mcp/             DevDiskCleanerMcp.exe: консольний MCP-сервер (stdio, JSON-RPC 2.0)
  rules/rules.json правила (дані, а не код; доповнюються без перекомпіляції)
  tests/           тести core на тимчасових папках
```

- C++20, VS 2026 (v145) або VS 2022 (v143), CMake з `CMAKE_MFC_FLAG 2` або .sln: на твій вибір.
- Один спільний core для GUI і MCP, тож результати однакові.
- Результати сканування зберігаються в `%LOCALAPPDATA%\DevDiskCleaner\scans\<id>.json`,
  тому GUI бачить сканування, яке запустив агент, і навпаки.
- Сторонні бібліотеки: лише JSON (наприклад nlohmann/json, один заголовок). За твоїм правилом з CLAUDE.md:
  папка "Third Party Library for the DevDiskCleaner" поруч з проєктом і prepare-скрипт, без глобального vcpkg.
- Сканер: `FindFirstFileExW` з `FIND_FIRST_EX_LARGE_FETCH` і `FindExInfoBasic`, пул потоків, прогрес, скасування.
  Розмір рахувати як "allocated size" (`GetCompressedFileSizeW`), щоб стиснені файли й hardlinks у WinSxS не обманювали.
  (Пізніше можна читати MFT напряму, як WizTree, але для старту не потрібно.)
- Адмін-дії: GUI працює як звичайний користувач; для системних дій запускає себе з `runas` з конкретною командою.

### Збірка, іконка, інсталятор

- `.\build.ps1`: Release у `build\gui\Release` (DevDiskCleaner.exe, DevDiskCleanerCli.exe, rules.json).
- `.\installer\build_installer.ps1`: збирає Release і робить `dist\DevDiskCleaner-<версія>-setup.exe`
  (Inno Setup 6.3+, скрипт `installer\DevDiskCleaner.iss`; `-NoBuild` лише пакує). Версія береться з
  `project(... VERSION ...)` у CMakeLists.txt. Інсталятор пропонує "лише для мене" (`%LOCALAPPDATA%\Programs`,
  без прав адміністратора) або "для всіх" (Program Files); ярлик у меню Пуск, за бажанням на робочому столі.
  Під час видалення питає, чи прибрати також `%LOCALAPPDATA%\DevDiskCleaner` (за замовчуванням "Ні").
- Іконка: `tools\make_icon.ps1` малює `gui\res\DevDiskCleaner.ico` (16...256 px) і прев'ю PNG.

### Інтерфейс (простий MFC діалог)

```
+------------------------------------------------------------------------------------+
| C: вільно 51 ГБ / 585 ГБ    D: вільно 96 ГБ        [ Scan ]  [Stop]  ☑ Лише показати |
| Вкладки: [Очищення] [Visual Studio / SDK] [Перенести] [Що займає місце] [Проєкти] [Журнал] |
+------------------------------------------------------------------------------------+
| ☑ | Рівень | Категорія          | Шлях                              | ГБ   | Кому потрібно     |
| ☑ | 🟢     | VS installer cache | ProgramData\Microsoft\VS\Packages | 19.7 | нікому            |
| ☐ | 🟠     | STM32 FW_H7 1.11.2 | STM32Cube\Repository\...          | 3.75 | нікому            |
| ☐ | 🔴     | Qt 5.15.1          | C:\Qt\5.15.1                      | 0.6  | scanscore_for_vol |
+------------------------------------------------------------------------------------+
| Опис: що це, хто створює, що буде після видалення, які файли проєктів посилаються  |
+------------------------------------------------------------------------------------+
| Вибрано: 31.4 ГБ     [У Корзину]  [Видалити назавжди]  [Перенести...]  [Журнал]    |
+------------------------------------------------------------------------------------+
```

`CListCtrl` (report, checkboxes, сортування за колонками), `CTabCtrl`, `CProgressCtrl`, `CEdit` для опису.

## 8. MCP-сервер для агентів

`DevDiskCleanerMcp.exe`, транспорт stdio, підключається в Claude Code через `.mcp.json` / `claude mcp add`.

| Інструмент MCP | Що робить | Змінює диск? |
|---|---|---|
| `disk_status` | вільне/зайняте місце на всіх дисках | ні |
| `scan` (roots?, categories?, min_size_mb?) | повне сканування, повертає scan_id і підсумок | ні |
| `list_findings` (scan_id, risk?, min_size_mb?, category?) | список знахідок з рівнем і "кому потрібно" | ні |
| `explain` (finding_id) | що це, хто створює, які файли проєктів посилаються | ні |
| `project_dependencies` (project?) | що з диска C потрібно проєкту | ні |
| `vs_report` | матриця VS / тулсети / SDK / проєкти і план етапів | ні |
| `disk_usage` (path, depth) | топ папок за розміром | ні |
| `plan_clean` (finding_ids, mode) | dry run: що буде видалено, скільки, попередження; повертає plan_token | ні |
| `execute_plan` (plan_token) | виконати раніше показаний план | так |
| `plan_relocate` (finding_id, target, method) | dry run перенесення | ні |
| `execute_relocate` (plan_token) | виконати перенесення | так |
| `undo_relocate` (operation_id) | повернути перенесене | так |
| `get_log` (since?) | журнал дій | ні |

Захист від агентів:

- Змінювати диск можна лише через пару `plan_*` → `execute_*` з токеном (план не старший 10 хвилин).
- ⛔ відхиляються на сервері завжди; 🔴 вимагають `confirm_used=true` і в плані перелічено, які проєкти постраждають.
- У налаштуваннях: "MCP може лише читати" (за замовчуванням увімкнено), "MCP може видаляти 🟢", "MCP може переносити".
- Адмін-дії через MCP не виконуються, лише пропонуються (агент пише користувачу, що натиснути в GUI).

## 9. Етапи розробки

1. v0.1: core + GUI, кнопка Scan, таблиця знахідок з розмірами й рівнями, правила для розділу 1. Нічого не видаляє.
2. v0.2: індекс проєктів і колонка "Кому потрібно"; вкладка "Проєкти".
3. v0.3: вкладка Visual Studio / SDK (vswhere, state.json, Windows Kits, матриця, етапи).
4. v0.4: видалення 🟢 / 🟡 у Корзину з журналом, рідні команди.
5. v0.5: MCP-сервер (спочатку лише читання), потім plan/execute.
6. v0.6: перенесення (змінні, junction, архів на SSD) з "Повернути назад".
7. v0.7 (опційно): запуск за розкладом лише для 🟢, сповіщення, коли на C менше N ГБ.

---

## 10. Промпт для Claude Code (старт розробки)

```
Створи Windows програму DevDiskCleaner на C++20: GUI на MFC (діалогове вікно, WinAPI де простіше)
і окремий консольний MCP-сервер DevDiskCleanerMcp.exe (stdio, JSON-RPC 2.0, протокол MCP).
Обидва exe використовують одну статичну бібліотеку core без MFC.

Мета: звільнити диск C на машині розробника. Видаляти лише те, що відтворюється, переносити
великі речі на D або зовнішній SSD і для кожної знахідки показувати, яким проєктам вона потрібна.
Нічого не ховати: речі, потрібні проєктам, показувати з попередженням "може зламати <проєкт>".

core:
- rules.json: id, category, displayName, paths (змінні середовища, glob), risk
  (safe | packageCache | unused | used | forbidden), description, minAgeDays, processesToCheck,
  nativeCleanCommand, relocate (envVar | toolSetting | junction | archive).
- Scanner: FindFirstFileExW (FindExInfoBasic, FIND_FIRST_EX_LARGE_FETCH), пул потоків, прогрес,
  скасування, розмір через GetCompressedFileSizeW, не заходити в reparse points, пропускати
  заблоковані файли. Також "невідомі великі папки" поза правилами.
- ProjectIndex: корені D:\WORK_PROJECTS (пріоритет робота) і D:\My_project (налаштовується).
  Парсити CMakeCache.txt, CMakePresets.json, *.vcxproj, *.props, *.sln, *.pro, vcpkg.json,
  platformio.ini, *.ioc, MPLAB nbproject, sdkconfig, global.json. Збирати шляхи і версії
  (MSVC, PlatformToolset, Windows SDK, Qt, vcpkg, STM32 FW, xc16, PlatformIO платформи),
  дату останнього коміту і зміни коду. Проєкт можна позначити "архівний".
- VsInventory: vswhere + C:\ProgramData\Microsoft\VisualStudio\Packages\_Instances\*\state.json
  + реєстр Windows Kits. Матриця: тулсет/SDK -> яка VS дає -> яким проєктам потрібно.
- Actions: видалення у Корзину (IFileOperation) або назавжди, рідні команди інструментів,
  перенесення (змінна середовища / налаштування / move + NTFS junction лише на внутрішній диск /
  архів на зовнішній SSD з маніфестом), undo, журнал. Dry run за замовчуванням.
- Результати сканування в %LOCALAPPDATA%\DevDiskCleaner\scans\<id>.json (спільні для GUI і MCP).

GUI (MFC): кнопки Scan / Stop, чекбокс "Лише показати", вкладки Очищення / Visual Studio і SDK /
Перенести / Що займає місце / Проєкти / Журнал. CListCtrl з чекбоксами, колонки: рівень,
категорія, шлях, ГБ, кому потрібно. Панель опису. Кнопки У Корзину / Видалити назавжди / Перенести.
Адмін-дії через перезапуск з runas.

MCP tools: disk_status, scan, list_findings, explain, project_dependencies, vs_report, disk_usage,
plan_clean, execute_plan, plan_relocate, execute_relocate, undo_relocate, get_log.
Зміни диска лише через plan_* -> execute_* з токеном; forbidden відхиляти завжди; used лише з
confirm_used=true; за замовчуванням MCP лише читає.

Третя сторона: лише JSON бібліотека, у папці "Third Party Library for the DevDiskCleaner" поруч
з репозиторієм, заповнюється prepare-скриптом (див. мій CLAUDE.md), без глобального vcpkg.

Почни з v0.1: core + GUI, лише сканування й показ, без видалення.
Не використовуй символ em-dash (U+2014) ніде: ні в коді, ні в коментарях, ні в текстах.
```

---

Джерела: BleachBit CleanerML (docs.bleachbit.org), kondo (github.com/tbillington/kondo), SlimWin (nuget.org),
Microsoft Dev Drive (learn.microsoft.com/windows/dev-drive), Visual Studio 2026 release notes
(learn.microsoft.com/visualstudio/releases/2026/release-notes), C++ binary compatibility
(learn.microsoft.com/cpp/porting/binary-compat-2015-2017), VS 2022 platform compatibility
(learn.microsoft.com/visualstudio/releases/2022/compatibility), Microsoft C++ build tools lifecycle FAQ.
