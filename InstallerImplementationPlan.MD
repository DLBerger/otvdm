# OTVDM Installer Upgrade — Implementation Plan

## 1. Goal & Scope

Upgrade `otvdm-setup.exe` from a single-screen installer into a **native Win32 Aero Wizard (`PSH_AEROWIZARD`)** and **application-installation automation suite** that runs as a single self-contained executable on **Windows 10 and Windows 11+** with zero external runtime dependencies.

The upgraded `otvdm-setup.exe` will support:
1. **Uninstalling** an existing `otvdm` installation (including legacy `install.inf` / `installw.inf` setups).
2. **Installing / Upgrading** `otvdm` from scratch or over an existing installation with smart `otvdm.ini` merging.
3. **Customizing `otvdm.ini`** visually (both the global `otvdm.ini` and optional per-application `otvdm.ini` files).
4. **Installing & Recording 0..N Applications** in real time:
   * Mounting ISO images and auto-detecting `AUTORUN.INF` / `SETUP.EXE` (or launching a direct `.exe`).
   * Watching the entire 16-bit installer process tree (including spawned child processes such as InstallShield stubs).
   * Capturing user inputs and UI interactions in real time, plus detecting installed application directories.
   * Configuring an optional per-application `otvdm.ini` in each app's installed directory.
5. **Saving & Replaying a Playback File (`.otvdm`)** so the entire pipeline (`otvdm` install + global `otvdm.ini` + `N` app installs + per-app `otvdm.ini` files) can be automated on any machine.

---

## 2. UI Technology Choice (Option A)

**Native Win32 Aero Wizard (`PSH_AEROWIZARD`) + Common Controls v6 + Per-Monitor DPI v2 + DWM Styling**

* **Why:**
  * Zero external runtimes (no Windows App SDK, .NET, or WebView2 runtime required)—works on fresh Windows 10/11 VMs and future Windows releases.
  * Single-file self-contained executable with static CRT (`/MT`, enabled via `cmake_policy(SET CMP0091 NEW)` in root `CMakeLists.txt` so `otvdm-setup.exe` has zero `VCRUNTIME140.dll` / `MSVCP140.dll` dependency on clean Windows 10/11 systems) and UAC `requireAdministrator` manifest.
  * Native C++ Win32 integration with `SetWinEventHook`, Win32 Job Objects, `virtdisk.dll`, and `HWND` inspection.
  * Modern Windows 10/11 look via `PSH_AEROWIZARD`, `Segoe UI`, Per-Monitor v2 DPI awareness (`DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2`), and `DwmSetWindowAttribute` (rounded corners / dark titlebar support where applicable).

---

## 3. Existing Baseline (`installer/`)

Currently implemented in `d:\GitHub\otvdm\installer\`:
* `CMakeLists.txt` — builds `otvdm-setup.exe` (statically linked CRT, UAC `requireAdministrator`, embedded `otvdm-v<ver>.zip` `RCDATA` payload) and `otvdm-ini-merge-test.exe`.
* `ini_merge.h` / `ini_merge.cpp` — comment-preserving smart merger for `otvdm.ini`.
* `registry.h` / `registry.cpp` — detects existing `otvdm` installs across 32-bit/64-bit views, manages `NtVdm64\0OTVDM`, legacy `NtVdm64\OTVDM`, `Uninstall\OTVDM`, the 64-bit `otvdm_overlay.dll` `16`-badge `IShellIconOverlayIdentifier`, `.otvdm` (`otvdm.playback`) file association, `.hlp` (`otvdm.hlpfile` / `Applications\otvdmhlp.exe`) registration with backup/restore, `Fix16BitShortcutIcons` (NE icon extraction to `.ico` + `.lnk` updates), `RunElevatedScript` (`AllocConsole()` + pipe tee with `\r` collapsing), `DisplayIcon` repair (`otvdm-setup.exe,0` fallback), and 16-bit app uninstall discovery/execution with live `onLog` callback and pre-uninstall script support.
* `main.cpp` / `installer.rc` / `resource.h` / `installer.manifest` — current single-dialog GUI + CLI (`/install`, `/uninstall`, `/silent`, `/dir=`, etc.).

---

## 4. Target Architecture & New Modules

Keep all core logic decoupled from the Win32 wizard pages so every subsystem is testable and reusable in both GUI and unattended `/play=` CLI modes:

```text
installer/
├── CMakeLists.txt
├── installer.manifest          # Per-Monitor v2 DPI + CommonControls v6 + requireAdministrator
├── installer.rc / resource.h   # Wizard/modal templates + otvdm_setup.ico + embedded payload zip
├── otvdm_setup.ico             # Transparent multi-resolution installer icon
├── constants.h                 # Shared string/path/UI constants
├── main.cpp                    # Entry point, CLI / playback dispatch, wizard launch
├── installer_engine.h / .cpp   # Install, uninstall (TEMP reboot move for locked files), ScopedAppIniLaunch, WritePerAppOtvdmIni, RunPostInstallElevated, ExecuteOtvdmPlan
├── ui_wizard.h / .cpp          # PSH_AEROWIZARD host, 6 wizard pages, INI/ISO/Record/Scripts modals, shared SaveEditLogToFile
├── lang.h / .cpp & lang/       # Per-language UTF-8 STRINGTABLE .rc files
├── ini_merge.h / .cpp          # Comment-preserving smart INI merger
├── ini_model.h / .cpp          # Typed schema for otvdm.ini options + visual editor binding
├── registry.h / .cpp           # NtVdm64 + Uninstall registry manager
├── iso_mount.h / .cpp          # virtdisk.dll mount/unmount, ISO9660/Joliet extractor, 1024/512/2352->2048 converter
├── process_watch.h / .cpp      # Win32 Job Object process-tree tracker + FS change monitor
├── ui_recorder.h / .cpp        # SetWinEventHook + input hooks + childIndex + IUIAutomation
├── ui_replayer.h / .cpp        # Deterministic step playback (ID, caption, childIndex, IUIAutomation)
├── playback_file.h / .cpp      # Self-contained JSON serializer/parser for .otvdm
├── json_lite.h / .cpp          # Minimal zero-dependency C++17 JSON reader/writer
└── ini_merge_test.cpp, phase1_test.cpp, phase2_test.cpp, phase3_test.cpp, phase5_test.cpp, lang_layout_test.cpp
```

---

## 5. Detailed Design by Subsystem

### 5.1 Wizard Flow (`ui_wizard.h / .cpp`)

Use `PropertySheetW` with `PSH_AEROWIZARD | PSH_RESIZABLE` (or fixed clean layout with `DwmSetWindowAttribute` styling):

1. **Page 1 — Welcome & Action Picker (`IDD_PAGE_WELCOME`)**
   * Displays detected `otvdm` installation status (version, path, console mode, `otvdm.ini` presence).
   * Radio choices in order:
     * **Install or upgrade OTVDM (with optional apps)**
     * **Modify existing `otvdm.ini` configuration**
     * **Uninstall OTVDM** (`IDD_PAGE_UNINSTALL`)
     * **Install or modify an existing `.otvdm` file** (file picker -> jumps to `IDD_PAGE_EXECUTE`; matches double-clicking a `.otvdm` file)
     * **Install and record 16-bit applications** (jumps to `IDD_PAGE_EXECUTE`)
     * **Uninstall 16-bit applications** (`IDD_PAGE_UNINSTALL_APP`)

2. **Page 2 — OTVDM Install / Upgrade Options (`IDD_PAGE_INSTALL_OPTS`)**
   * Target directory + Browse button (defaults to `%SystemDrive%\otvdm` or existing install dir).
   * Hide console window (`otvdmw.exe`) vs. Show console (`otvdm.exe`).
   * Smart-merge existing `otvdm.ini` (with `.bak` backup).
   * Preserve `WINDOWS\WIN.INI`, `WINDOWS\SYSTEM.INI`, `WINDOWS\SYSTEM\MIDIMAP.CFG`.
   * Create Start Menu shortcuts (`OTVDM Setup`, `OTVDM Configuration (otvdm.ini)`, `OTVDM README`, `Uninstall OTVDM`).
   * Register **OTVDM Help Viewer (`otvdmhlp.exe`)** for `.hlp` files (with Windows 10/11 Open With / Default Apps note; removes stale `winhlp32.exe` on upgrade and restores previous association on uninstall).

3. **Page 3 — Main `otvdm.ini` Customizer (`IDD_PAGE_INI_EDITOR`)**
   * Reusable `IniEditorDialog` / embedded panel grouped by category:
     * **Display & Windowing:** `EnableVisualStyle`, `DisableAero`, `FixScreenSize`, `WindowMode`, `AdjustDPI`, `DWMDesktopDCFix`, `ForceFontQuality`, `EnableFontAntialias`, `DIBPalette`
     * **VM & CPU:** `vm` (`vm86.dll`, `haxmvm.dll`, `gvm.dll`, `whpxvm.dll`), `ForceSingleProcessor`, `PeekMessageSleep`, `VDMDOSVER`, `WINVER`, `IAmNotNT`
     * **Directories & Redirection:** `WINDIR`, `INIDir`, `EnableRegistryRedirection`, `SeparateTaskbar`, `SeparateWOWVDM`, `EnvironmentVariableLimitation`
     * **Fonts & Compatibility:** `EnumFontLimitation`, `[EnumFontLimitation]` font list, `ElevationShim`, `dosemu`
     * **Debug & ISO:** `WineDebug`, `WINEDEBUG_LOG`, `ISO`, `UnmountISO`
   * Supports "Use Default (commented)" vs. explicit override per key, with each row showing `Setting`, a clickable circled `(i)` info icon, `Current Value`, and an inline dropdown chevron (`TrackPopupMenu`) for bool/enum options or an edit-box indicator opening `IDD_INI_FIELD_EDIT` for complex values.
   * Applies edits through `MergeOtvdmIniContent` so all documentation comments in `otvdm.ini` are preserved.

4. **Page 4 — Install (`IDD_PAGE_EXECUTE`) & App Configuration (`IDD_APP_EDIT`, `IDD_APP_SCRIPTS`)**
   * Unified scrolling step checklist (`Install/Upgrade OTVDM`, `Test 16-bit App`, and `0..N` application or nested `.otvdm` steps with **Edit...**, delete, and reorder buttons).
   * Toolbar: **Add 16-bit Application...**, **Add `.otvdm` file...** (appends nested `.otvdm` with **Use relative paths** checkbox), and **Save to `.otvdm` file...** (smart default filename).
   * **Configure 16-bit Application (`IDD_APP_EDIT`):** ISO/EXE source, ISO handling mode (mount / copy / non-2048-byte conversion), **32-bit application with 16-bit installer**, per-app `otvdm.ini` (`WINDIR=.\WINDOWS` hidden, `INIDir=.`), **Launch & Record**, **Save to `.otvdm` file...**, and centered **"Post-install script, Post-install elevated run, and Pre-uninstall script..."** button.
   * **Scripts & Post-Install Modal (`IDD_APP_SCRIPTS`):** Configures post-install `.bat`/`.cmd`/`.ps1` script (elevated, `OTVDM_*` env vars, live console window + simultaneous log capture), post-install elevated `.exe` (args + auto-close), pre-uninstall `.bat`/`.cmd`/`.ps1` script (copied to `<App Folder>\otvdm-pre-uninstall.<ext>`), and includes a scrollable **How Scripts Run** reference.
   * Live progress bar, scrollable log box, and **Save Log...** (`IDC_BTN_SAVE_LOG`, defaulting to `otvdm-setup.log`).

5. **Page 5 — Uninstall OTVDM (`IDD_PAGE_UNINSTALL`)**
   * Shows detected installation details and single **Uninstall** wizard button.
   * Restores OTVDM-managed `.hlp` association, removes shortcuts and registry keys, and optionally deletes installed files (staging locked files like `otvdm_overlay.dll` to a temp folder with `MoveFileExW(..., MOVEFILE_DELAY_UNTIL_REBOOT)` and scheduling self-delete if run from inside the install folder).

6. **Page 6 — Uninstall 16-bit Applications (`IDD_PAGE_UNINSTALL_APP`)**
   * Shows `IDD_SCAN_PROGRESS` marquee dialog while asynchronously discovering OTVDM-managed and 16-bit NE Uninstall entries.
   * Centered **Browse `.exe`/`.otvdm`...** button (with duplicate focusing, protected-directory checks, and double confirmation prompts defaulting to **No** for non-16-bit/uninstallerless executables).
   * Runs elevated pre-uninstall scripts before the uninstaller, streams live progress to `IDC_EDIT_UNINST_LOG`, and provides **Save Log...** (`IDC_BTN_UNINST_SAVE_LOG`, defaulting to `otvdm-uninstall.log`).

---

### 5.2 ISO Mounting, Extraction/Copy & `AUTORUN.INF` (`iso_mount.h / .cpp`)

* **Mount Mode (Native Win32, Windows 8/10/11+):**
  * Link `virtdisk.lib` (`OpenVirtualDisk` with `VIRTUAL_STORAGE_TYPE_DEV_TYPE_ISO`, `AttachVirtualDisk` with `ATTACH_VIRTUAL_DISK_FLAG_READ_ONLY`, `GetVirtualDiskPhysicalPath`).
  * Map physical device path (`\\.\CDROMx`) to its assigned drive letter (`X:\`) via `GetLogicalDriveStringsW` + `QueryDosDeviceW` / `DeviceIoControl(IOCTL_STORAGE_GET_DEVICE_NUMBER)`.
  * Fallback: `powershell.exe -NoProfile -Command "Mount-DiskImage ..."` / `Dismount-DiskImage`.
  * Unmount cleanly via `DetachVirtualDisk` on completion or error.
* **Copy / Extract Mode (for unmountable or legacy ISOs):**
  * Some older/non-standard Win16 disc ISOs cannot be mounted directly by Windows' virtual disc driver.
  * Supports extracting ISO9660/Joliet contents directly (via built-in ISO9660 reader / Windows `tar.exe`, or copying from a mounted drive if mountable) into a **user-modifiable destination folder** suggested by the installer (e.g., `<install_dir>\sources\<AppName>`).
  * Launches `AUTORUN.INF` / `SETUP.EXE` from that local copy, and deletes the copied folder afterward when **Temporary** (`cleanupIsoCopy: true`, default) is enabled.
* **`AUTORUN.INF` Parser:**
  * Reads `[autorun]` section (`open=`, `shellexecute=`), resolves relative paths against the mounted drive root, and splits command-line arguments if present.
  * Falls back to `SETUP.EXE` -> `INSTALL.EXE` at the ISO root if `AUTORUN.INF` is absent.

---

### 5.3 Process Tree & Filesystem Watcher (`process_watch.h / .cpp`)

* **Job Object Tracking:**
  * Create a Win32 Job Object (`CreateJobObjectW`) paired with an I/O Completion Port (`CreateIoCompletionPort` + `SetInformationJobObject(JobObjectAssociateCompletionPortInformation)`).
  * Launch `otvdm` with `CREATE_SUSPENDED`, call `AssignProcessToJobObject`, then `ResumeThread`.
  * Wait for `JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO` so the watcher stays active across all spawned child/grandchild processes (critical for InstallShield `_INS*.EXE` / `_MP` stubs).
* **PID Membership Tracking:**
  * Maintain the live set of PIDs in the Job Object (`QueryInformationJobObject(JobObjectBasicProcessIdList)` + `JOB_OBJECT_MSG_NEW_PROCESS` / `EXIT_PROCESS`) so the UI recorder knows which windows belong to the watched installation.
* **Target Directory Detection:**
  * Before launch, snapshot top-level directories on target drives (e.g., `C:\`, `C:\Program Files (x86)\`, `<otvdm>\WINDOWS\`) and/or monitor via `ReadDirectoryChangesW`.
  * After the job exits, identify newly created application directories containing `.exe` files so the user can auto-select where to place the per-app `otvdm.ini`.

---

### 5.4 Real-Time UI Recorder (`ui_recorder.h / .cpp`)

* **WinEvent Hook (`SetWinEventHook`):**
  * `WINEVENT_OUTOFCONTEXT` listening for `EVENT_SYSTEM_DIALOGSTART`, `EVENT_OBJECT_SHOW`, `EVENT_OBJECT_FOCUS`, `EVENT_OBJECT_VALUECHANGE`.
  * Filter events to `HWND`s whose `GetWindowThreadProcessId` belongs to the tracked Job Object PIDs (or `otvdm` host windows).
* **Scoped Input Hooks (`WH_KEYBOARD_LL` / `WH_MOUSE_LL`):**
  * Only record when the foreground window belongs to a tracked PID.
  * Coalesce consecutive keystrokes into a single `SetText` step for `Edit` controls (reading `GetWindowTextW` on focus-loss or button-click when possible, with raw keystroke fallback for custom controls).
  * Capture `Button` clicks (`BM_GETCHECK` for checkboxes/radios, button caption `GetWindowTextW` + `GetDlgCtrlID` for pushbuttons), `ComboBox` / `ListBox` selections, and relative `(xPct, yPct)` clicks as a fallback for custom-drawn surfaces.
* **Recorded Step Model:**
  * `WaitWindow`: `{ title, className, timeoutMs }`
  * `SetText`: `{ controlId, className, text, isMasked }`
  * `SetCheck`: `{ controlId, className, caption, checked }`
  * `SelectItem`: `{ controlId, className, itemText, index }`
  * `ClickButton`: `{ controlId, className, caption }`
  * `ClickRelative`: `{ xPercent, yPercent, button }`
  * `SendKeys`: `{ keys }`

---

### 5.5 Deterministic UI Replayer (`ui_replayer.h / .cpp`)

* Launches each app's installer in a Job Object (after mounting its ISO if configured).
* Executes each recorded step sequentially:
  1. `WaitWindow`: polls top-level windows belonging to the Job Object PIDs matching `title` (exact or substring) and `className`.
  2. Locates target child `HWND` by `controlId` (+ `childIndex` tie-breaker) → `caption` → `childIndex` → `className` → `IUIAutomation` (`AutomationId`/`Name` with `InvokePattern` or bounding rect click).
  3. Performs action:
     * `SetText`: focuses control and sets text (`WM_SETTEXT` + `EN_CHANGE` notification, or `SendInput` if the control rejects `WM_SETTEXT`).
     * `SetCheck`: sends `BM_SETCHECK` / `BM_CLICK` if current state differs.
     * `ClickButton`: brings window to foreground and sends `BM_CLICK` (with `SendInput` click at control center for non-`Button` controls, or `IUIAutomation` fallback).
     * `ClickRelative` / `SendKeys`: translates percentage coordinates against current window rect and dispatches via `SendInput` (only used when neither child `HWND` nor UIA element exists).
* Uses `ScopedAppIniLaunch` (`-ini=` + `OTVDM_INI`) before launching each installer when `perAppIniOverrides` (or `is32BitWith16BitInstaller` → `WINDIR=%SystemRoot%`, `INIDir=%SystemRoot%`, `EnableRegistryRedirection=0`) is configured, polls `WaitForAllExit` for cancellation (terminating and unwinding partial folders/ISOs on Cancel), unmounts/cleans up any mounted or temporary 2048-byte ISO, copies any `preUninstallScript` to `<App Folder>\otvdm-pre-uninstall.<ext>`, repairs missing/16-bit `DisplayIcon` and wraps any new `HKLM\...\Uninstall` entries via `otvdm-setup.exe /uninstall-app=<view>:<subkey>` (recording `OtvdmPreUninstallScript`/`OtvdmPreUninstallShowConsole`, with PowerShell fallback) for Windows 11 Installed Apps & Control Panel elevation + install/ISO-folder cleanup, writes per-app `otvdm.ini` via `WritePerAppOtvdmIni()`, calls `Fix16BitShortcutIcons()`, runs any `postInstallScript` via `RunElevatedScript()` (using `CREATE_NO_WINDOW` + pipe capture, optionally allocating a console with `SC_CLOSE` disabled to tee raw output live while collapsing `\r` progress lines in the Setup log), and then runs any `postInstallExe` via `RunPostInstallElevated()` (direct `CreateProcessW` + `WaitForSingleObject(pi.hProcess, ...)` so WOW64 background helpers cannot hang exit detection).

---

### 5.6 Playback File Format (`.otvdm`) (`playback_file.h / .cpp`)

* Human-readable UTF-8 JSON file (versioned with `"schemaVersion": 1`).
* Contains:
  * `otvdm`: `{ action ("install"|"upgrade"|"skip"), installDir, hideConsole, mergeIni, preserveWindows, createShortcuts, associateHlp }`
  * `mainIniOverrides`: `{ "otvdm": { ... }, "EnumFontLimitation": { ... }, "WinDirPrograms": { ... } }`
  * `applications`: array of `{ name, sourceType ("iso"|"exe"|"otvdm"), otvdmPath, isoPath, isoMode ("mount"|"copy"), isoCopyDir, cleanupIsoCopy, exePath, exeArgs, useAutorun, targetDir, is32BitWith16BitInstaller, postInstallExe, postInstallArgs, postInstallAutoClose, postInstallScript, postInstallScriptShowConsole, preUninstallScript, preUninstallScriptShowConsole, perAppIniOverrides, steps: [...] }` (entries with `sourceType: "otvdm"` omit `exePath`, `postInstall*`, `preUninstall*`, and `steps`)
* Supports recursive nested `.otvdm` files (up to depth 16) and relative paths (stored without `<drive>:` or `\\`, resolved by stripping leading path segments relative to the containing `.otvdm` file's directory) for portable deployment across machines.

### 5.7 Multi-Lingual Resources (`lang/*.rc`)

* `otvdm-setup.exe` will use a **single dialog layout + per-language `STRINGTABLE`** architecture:
  * Keep one set of `DIALOGEX` templates in `installer.rc` (populated at `WM_INITDIALOG` via `LoadStringW`) so dialog coordinates never drift across languages.
  * Store all UI labels, status messages, prompts, and `otvdm.ini` descriptions in per-language UTF-8 (`#pragma code_page(65001)`) `.rc` files under `installer/lang/`, each tagged with `LANGUAGE LANG_..., SUBLANG_...`.
  * **Target Language Set (40 languages):**
    * **English & EFIGS + Regional Variants:** `en-US`, `en-GB`, `fr-FR`, `fr-CA`, `it-IT`, `de-DE`, `es-ES`, `es-MX`
    * **CJK:** `ja-JP`, `zh-CN`, `zh-TW`, `ko-KR`
    * **Common & Global Additions:** `pt-BR`, `ru-RU`, `nl-NL`, `pl-PL`, `tr-TR`, `nb-NO`, `uk-UA`, `vi-VN`, `id-ID`, `hi-IN`
    * **Primary EU Languages:** `pt-PT`, `sv-SE`, `da-DK`, `fi-FI`, `el-GR`, `cs-CZ`, `hu-HU`, `ro-RO`, `bg-BG`, `hr-HR`, `sk-SK`, `sl-SI`, `lt-LT`, `lv-LV`, `et-EE`
    * **Thai & RTL Languages:** `th-TH`, `he-IL`, `ar-SA`
  * **RTL Layout:** When `he-IL` or `ar-SA` is active, apply `SetProcessDefaultLayout(LAYOUT_RTL)` / `WS_EX_LAYOUTRTL` so wizard pages and controls mirror cleanly.
  * **Language Selection:** Automatically matches the user's Windows UI language (`GetUserDefaultUILanguage()` / `SetThreadUILanguage()`), with `/lang=<tag>` CLI override and `en-US` fallback.

---

## 6. Phased Implementation Plan

| Phase | Deliverable | Verification |
|-------|-------------|--------------|
| **Phase 1** | `json_lite`, `playback_file`, `ini_model` (schema + comment-preserving update) | Unit tests for JSON round-trip and `ini_model` + `ini_merge` integration |
| **Phase 2** | `iso_mount` (`virtdisk.dll` + `AUTORUN.INF` parser) & `process_watch` (Job Object + FS diff) | Unit test `AUTORUN.INF` parser; manual test mounting sample ISO & tracking child processes |
| **Phase 3** | `ui_recorder` & `ui_replayer` | Record & replay a multi-step Win16 installer (e.g., InstallShield / standard Win16 setup) |
| **Phase 4** | `ui_wizard` (`PSH_AEROWIZARD` 6 pages + Per-Monitor DPI v2 + `IniEditorDialog`) | Build `otvdm-setup.exe`, verify all wizard paths & DPI scaling on Win10/11 |
| **Phase 5** | CLI playback (`otvdm-setup.exe <file.otvdm>` / `/play=`) & end-to-end testing | Full unattended replay from clean state: `otvdm` + custom `otvdm.ini` + 2+ apps |
