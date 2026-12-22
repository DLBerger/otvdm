# OTVDM Setup & Automation Manual (`otvdm-setup.exe`)

`otvdm-setup.exe` is the standalone installer, configuration manager, and application-deployment automation tool for **OTVDM** on **Windows 10 and Windows 11+**.

---

## 1. Requirements & Privileges

* **Operating System:** Windows 10 or Windows 11 (x64 or x86). No Visual C++ Redistributable is required — `otvdm-setup.exe` links the MSVC runtime statically (`/MT`).
* **Privileges:** Administrator privileges are required (the executable automatically prompts for UAC elevation) in order to:
  * Install files into `%SystemDrive%\otvdm` (for example, `C:\otvdm`).
  * Register 16-bit Windows integration (`HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\NtVdm64\0OTVDM`), the 64-bit `otvdm_overlay.dll` `ShellIconOverlayIdentifiers` handler (`   OTVDM16`) so 16-bit NE `.exe` files display a `16` corner badge in Explorer without modifying `exefile\DefaultIcon`, the `.otvdm` file association (`otvdm.playback`) so double-clicking a `.otvdm` file opens it directly in the **Install** page, and optional `.hlp` file registration for **OTVDM Help Viewer** (`otvdm.hlpfile` and `Applications\otvdmhlp.exe`).
  * Extract 16-bit NE executable icons to `.ico` files and update Start Menu, Desktop, and pinned Taskbar `.lnk` shortcuts.
  * Register **OTVDM (16-bit Windows Emulator)** in Windows **Settings → Apps → Installed apps**.
  * Mount ISO images when deploying applications.

---

## 2. Quick Start

* **Interactive Wizard:** Double-click `otvdm-setup.exe` (or `otvdm-setup-v<version>.exe`).
* **Unattended Playback:** Run:
  ```bat
  otvdm-setup.exe /play="C:\path\to\my-setup.otvdm" /silent
  ```
  *(Passing a `.otvdm` file directly as the first argument also loads it into the installer.)*

---

## 3. Interactive Wizard Guide

### Step 1: Welcome & Action Selection
On launch, `otvdm-setup.exe` detects whether OTVDM is already installed (including previous `install.inf` / `installw.inf` installations) and offers six actions in the following order:

1. **Install or upgrade OTVDM (with optional apps)** — Install OTVDM to a new system or upgrade an existing installation, customize `otvdm.ini`, and optionally install/record 16-bit applications.
2. **Modify existing `otvdm.ini` configuration** — Pre-loads the existing `otvdm.ini` from your OTVDM installation directory, opens the visual `otvdm.ini` editor, and saves changes back to the OTVDM installation directory (backing up `otvdm.ini.bak`).
3. **Uninstall OTVDM** — Remove OTVDM Windows integration, restore any OTVDM-managed `.hlp` association, remove Start Menu shortcuts, and optionally delete installed files.
4. **Install or modify an existing `.otvdm` file** — Prompts for an existing `.otvdm` file and opens it directly in the **Install** step list for execution or modification (double-clicking a `.otvdm` file in Explorer launches this same workflow).
5. **Install and record 16-bit applications** — Goes directly to the **Install** step list to add, record, load (`.otvdm`), or run 16-bit application installations (requiring OTVDM to already be installed or checked in Step 1).
6. **Uninstall 16-bit applications** — Opens **Uninstall 16-bit Applications**, asynchronously scans the Windows Uninstall registry for OTVDM-managed and 16-bit entries (plus **Browse `.exe`/`.otvdm`...** for unlisted apps), runs any pre-uninstall script and uninstaller elevated, streams output to the **Uninstall Log**, and optionally removes leftover application and copied ISO folders.

---

### Step 2: OTVDM Install / Upgrade Options
* **Install Folder:** Defaults to your existing OTVDM folder (if upgrading) or `%SystemDrive%\otvdm` (for example, `C:\otvdm`).
* **Hide console window (`otvdmw.exe`):** Recommended for normal desktop use. Uncheck to use `otvdm.exe` with a visible console window for diagnostic logs.
* **Smart-merge existing `otvdm.ini` settings:** Preserves your active settings, custom keys, and custom sections (such as `[EnumFontLimitation]`) while updating `otvdm.ini` with newly added options and comments. A backup is always saved to `otvdm.ini.bak`.
* **Preserve existing `WINDOWS` folder files:** Keeps existing `WINDOWS\WIN.INI`, `WINDOWS\SYSTEM.INI`, and `WINDOWS\SYSTEM\MIDIMAP.CFG` during upgrades.
* **Create Start Menu shortcuts:** Adds shortcuts under **Start Menu → OTVDM** for **OTVDM Setup**, **OTVDM Configuration (`otvdm.ini`)**, **OTVDM README**, and **Uninstall OTVDM**.
* **Register OTVDM Help Viewer (`otvdmhlp.exe`) for `.hlp` files:** Registers `otvdm.hlpfile` and `Applications\otvdmhlp.exe` (and backs up the previous association so it is restored on uninstall). Any stale legacy `winhlp32.exe` in the OTVDM folder is removed on upgrade.
  * *Note:* On Windows 10/11, Windows prevents installers from silently changing the default `.hlp` handler; you may still need to choose **OTVDM Help Viewer** once via **Open with** / **Default Apps** to make it the default for `.hlp` files.
* **Automatic 16-bit shortcut icon extraction:** After installing/upgrading OTVDM or completing an application install, `otvdm-setup.exe` extracts icons from 16-bit NE executables to `.ico` files and updates Start Menu, Desktop, and pinned Taskbar `.lnk` shortcuts so Windows 10/11 displays the real application icons.

---

### Step 3: Customizing `otvdm.ini`
The visual `otvdm.ini` editor organizes settings by category:
* **Display & Windowing:** `EnableVisualStyle`, `DisableAero`, `FixScreenSize`, `WindowMode`, `AdjustDPI`, `DWMDesktopDCFix`, `ForceFontQuality`, `EnableFontAntialias`, `DIBPalette`
* **VM & CPU:** `vm` (`vm86.dll`, `haxmvm.dll`, `gvm.dll`, `whpxvm.dll`), `ForceSingleProcessor`, `PeekMessageSleep`, `VDMDOSVER`, `WINVER`, `IAmNotNT`
* **Directories & Redirection:** `WINDIR`, `INIDir`, `EnableRegistryRedirection`, `SeparateTaskbar`, `SeparateWOWVDM`, `EnvironmentVariableLimitation`
* **Fonts & Compatibility:** `EnumFontLimitation`, `[EnumFontLimitation]` font rules, `ElevationShim`, `dosemu`
* **Debug & ISO:** `WineDebug`, `WINEDEBUG_LOG`, `ISO`, `UnmountISO`

Each option is displayed in a scrollable, wide-row panel (auto-sized to the widest option and resizable in the per-application modal) with its setting name, a clickable circled **`i`** info button, and an inline editor on the right:
* **Inline dropdown** for boolean/enum options: switch directly between `Default` and available choices.
* **Inline integer text box** for numeric options (e.g. `AdjustDPI`, `PeekMessageSleep`, `DWMDesktopDCFixBackgroundColorR/G/B`): type a number directly (press **Enter** or move focus to commit with min/max range clamping) or leave blank for `Default`.
* **Edit icon button** for complex or multi-value options (paths, strings, or `ISO` which supports multiple `ISO=` lines in order): opens the detail sub-panel (with **OK** focused by default, plus an ordered list editor and a **Drive Letter** dropdown defaulting to **Next available** and showing only drive letters not already allocated to other ISO entries). Use **Reset Current**, **Reset Category** (resets all visible options in the selected category, or all options when **All Categories** is chosen), **Load INI...**, and **Save INI...** to manage overrides while preserving all documentation comments in `otvdm.ini`.

---

### Step 4: Installing & Recording Applications (`0..N` Apps)
You can queue any number of 16-bit applications to be installed as part of your setup or saved into a playback file:

1. Click **Add Application**.
2. Choose the **Installer Source**:
   * **ISO Image (`.iso`):** Select an `.iso` file and choose how to handle it:
     * **Mount directly:** Mounts the ISO in Windows, checks `AUTORUN.INF` for the launch command (falling back to `SETUP.EXE` / `INSTALL.EXE` or letting you pick an `.exe`), and unmounts it when finished.
     * **Non-2048-Byte Sector ISOs:** `otvdm-setup.exe` automatically analyzes ISO sector geometry (`2048`, `1024`, `512`, `2352`, `2336`, `2448`-byte layouts). If Windows cannot mount the ISO directly, a dialog offers to:
       1. **Create a temporary 2048-byte ISO** for the install (auto-deleted when done or aborted),
       2. **Convert & save a permanent 2048-byte ISO** now (preserving the original CD volume label and current timestamps) and mount/use it, or
       3. **Switch to Copy / Extract mode**.
     * **Copy / Extract to local folder:** Extracts/copies the ISO contents using the built-in ISO9660/Joliet extractor (with a live progress bar modal) and runs `AUTORUN.INF` / `SETUP.EXE` from that folder. Leave **Temporary** checked (default) to delete the copied folder after installation finishes, or uncheck it to keep the files on disk.
   * **Executable (`.exe`):** Select a `SETUP.EXE` or installer `.exe` directly on disk.
3. *(Optional)* **32-bit application with 16-bit installer:**
   * Check **32-bit application with 16-bit installer** when a 16-bit installer installs a 32-bit main application.
   * Automatically sets `WINDIR=%SystemRoot%`, `INIDir=%SystemRoot%` (both expanded at launch), and `EnableRegistryRedirection=0` for the installer; requires OTVDM to already be installed or included in the installation plan.
4. *(Optional)* **Per-Application `otvdm.ini`:**
   * Enabled when **32-bit application with 16-bit installer** is unchecked **and** **App Folder** is specified (relative paths such as `WINDIR=.\WINDOWS` and `INIDir=.` resolve relative to the `otvdm.ini` file in that folder, and `WINDIR` subfolders inside the app folder are automatically marked hidden).
   * Click **Edit App `otvdm.ini`...** to set app-specific overrides or load/save an `.ini` file (for example, `AdjustDPI=120`, `ForceSingleProcessor=1`, or `EnableRegistryRedirection=1`), or click **Clear App `otvdm.ini`** to remove all per-app overrides.
   * Overrides are written to `<App Folder>\otvdm.ini` **before** launching the 16-bit installer (and activated via `-ini=<file>` and `OTVDM_INI`) so relative paths resolve directly to the application's folder during installation.
5. *(Optional)* **Post-install script, Post-install elevated run, and Pre-uninstall script...** (centered button opening the Scripts & Post-Install dialog):
   * **Post-Install Script (`.bat`, `.cmd`, `.ps1`):** Runs elevated after the installer exits (and after `otvdm.ini` / Uninstall entry wrapping / shortcut icon extraction), with working directory set to the application folder. Supports relative paths resolved from the `.otvdm` directory.
     * Check **Show console window (output is also captured to Setup log)** to open a live console window while simultaneously streaming stdout/stderr (with carriage-return progress updates collapsed cleanly) into the Setup log. Uncheck to run hidden and capture output to the Setup log only.
     * Non-zero exit codes log a warning and allow installation to continue.
   * **Post-Install Elevated Program (`.exe`):** Runs elevated **after** the post-install script finishes (useful for 32-bit apps whose 16-bit installer left admin-owned registry keys requiring one elevated launch). Path may be absolute or relative to the application folder. Supports optional command-line arguments and **Auto-close window after startup initialization** (tracks the launched process handle directly so WOW64 background helpers do not cause waits to hang).
   * **Pre-Uninstall Script (`.bat`, `.cmd`, `.ps1`):** Copied to `<App Folder>\otvdm-pre-uninstall.<ext>` during installation and recorded in the app's Uninstall registry entry (`OtvdmPreUninstallScript`, `OtvdmPreUninstallShowConsole`). Runs elevated **before** the uninstaller both from the **Uninstall 16-bit Applications** wizard page and when uninstalling from Windows **Settings → Apps** / **Control Panel**.
   * **Environment Variables passed to scripts:**
     * `OTVDM_DIR` — OTVDM installation folder.
     * `OTVDM_APP_NAME` — Application display name.
     * `OTVDM_APP_DIR` — Application installation folder.
     * `OTVDM_SOURCE_DIR` — Installer source folder / mounted ISO root *(post-install only)*.
     * `OTVDM_PLAN_DIR` — Directory containing the `.otvdm` playback file *(post-install only)*.
   * **Execution order:** 16-bit installer → copy pre-uninstall script → wrap Uninstall entry & fix shortcut icons → write per-app `otvdm.ini` → post-install script → post-install elevated program. A built-in scrollable **How Scripts Run** reference summarizes these rules directly inside the dialog.
6. **Save to `.otvdm` file...:** Exports just the application being configured as a standalone `.otvdm` file, pre-populated with the edited `.otvdm` filename (or a sanitized version of the application name if empty).
7. **Live Capture ("Launch & Record"):**
   * Click **Launch & Record** to run the 16-bit installer under OTVDM while `otvdm-setup.exe` watches the full process tree (including InstallShield child processes).
   * Complete the application's setup normally—enter destination paths, names, serial keys, checkboxes, and button clicks (or click **Finish & Save** if the installer stays open after finishing).
   * Captured steps record `controlId`, `caption`, deterministic `childIndex`, and UI Automation (`IUIAutomation`) identifiers so playback does not rely on screen resolution.
   * When the installer exits, `otvdm-setup.exe` displays the captured steps and any newly created application directory (where the optional per-app `otvdm.ini` is written).
   * During plan execution, `otvdm-setup.exe` also detects any newly registered `HKLM\...\Uninstall` entries (such as legacy `UNWISE.EXE` or 16-bit uninstallers without a UAC manifest), sets `DisplayIcon` to the app's 32/64-bit PE executable (if present) or `otvdm-setup.exe,0` when missing or pointing to a 16-bit `.exe`, records `OtvdmPreUninstallScript` / `OtvdmPreUninstallShowConsole`, and wraps their `UninstallString` via `otvdm-setup.exe /uninstall-app=<view>:<subkey>` (with a PowerShell `Start-Process -Verb RunAs -Wait` fallback if `otvdm-setup.exe` is unavailable) so Windows 11 Installed Apps and Control Panel both run the pre-uninstall script, prompt for Administrator rights, and remove any leftover application install folder (including copied ISO files) once the uninstaller exits.

---

### Step 5: Install (Steps, Nested `.otvdm` Files, Save/Load, & Execute)
The **Install** page replaces the old Applications and Save/Execute pages with a single scrolling, borderless step checklist:
* **Step 1 (`Install OTVDM` / `Upgrade OTVDM`):** Checked by default when installing/upgrading OTVDM; uncheck to skip OTVDM installation. Click **Edit...** to return to OTVDM Install Options and `otvdm.ini`.
* **Step 2 (`Test 16-bit App`):** Unchecked by default; check to launch `TEST16.EXE` on top of other windows during execution.
* **Steps 3+ (`Install <application name>` / nested `.otvdm`):** One row per queued application or nested `.otvdm` file with **Edit...**, **`-`** (delete), **`↑`**, and **`↓`** (reorder within application steps).
* **Toolbar:**
  * **Add 16-bit Application...** — add a new application entry at any time.
  * **Add `.otvdm` file...** — appends a referenced `.otvdm` file (nested plan, `sourceType: "otvdm"`, up to depth 16) to the end of the list without replacing existing entries. The file picker includes a **Use relative paths** checkbox; relative paths are stored without a leading drive letter or `\\` and resolved recursively by stripping leading directories and prepending the containing `.otvdm`'s directory.
  * **Save to `.otvdm` file...** — exports the plan (pre-populated with the currently loaded `.otvdm` filename, or the application name when only one app is queued, or blank when multiple unsaved apps are queued).
* **Log & Save Log...:** Live execution output (including captured script stdout/stderr) appears in the scrolling log box. Click **Save Log...** next to the progress bar to save it to a file (defaulting to `otvdm-setup.log`).
* **Install / Finished & Cancel:** The wizard's primary button reads **Install** whenever any step is checked, unchecking each step as it completes and switching to **Finished** once all steps are unchecked. The wizard **Cancel** button is always active—normally exiting the installer, or aborting and unwinding the active step (terminating the installer process tree and cleaning up partial folders/ISOs) if clicked while running.

---

### Step 6: Uninstalling OTVDM
* Uses a single **Uninstall** wizard button.
* Removes `NtVdm64\0OTVDM`, legacy `NtVdm64\OTVDM`, the `otvdm_overlay.dll` `ShellIconOverlayIdentifiers\   OTVDM16` shell overlay registration, and the `.otvdm` (`otvdm.playback`) file association, and restores any previous `.hlp` association if OTVDM managed it.
* Removes **OTVDM (16-bit Windows Emulator)** from **Installed apps** and cleans up Start Menu shortcuts.
* If **Delete installed program files from disk** is checked, removes all files in the OTVDM folder (scheduling self-deletion of `otvdm-setup.exe` on exit if run from inside that folder). Any locked files (such as `otvdm_overlay.dll`) are moved to a temp folder on the same drive and scheduled for deletion on next reboot via `MoveFileExW(..., MOVEFILE_DELAY_UNTIL_REBOOT)` so the OTVDM folder disappears without restarting Explorer.

---

### Step 7: Uninstalling 16-bit Applications
* Opens **Uninstall 16-bit Applications** and displays a progress dialog while asynchronously scanning `HKLM\...\Uninstall` (both 32-bit and 64-bit views) for OTVDM-managed and 16-bit NE uninstallers.
* Click the centered **Browse `.exe`/`.otvdm`...** button to manually add an unlisted app executable, uninstaller (`UNWISE.EXE` / `uninst*.exe`), or `.otvdm` file (duplicates are focused instead of added twice).
* Protected system folders and the OTVDM directory are blocked from removal. Adding or uninstalling a non-16-bit executable with no uninstaller triggers a pair of confirmation prompts (both defaulting to **No**) before proceeding.
* When **Uninstall** is clicked, each selected item runs its elevated pre-uninstall script (if present), launches its uninstaller, optionally removes leftover application and copied ISO folders, and deletes its Uninstall registry key.
* All progress—including live pre-uninstall script output, uninstaller exit codes, folder removals, and errors—is displayed in the scrolling **Uninstall Log** and can be exported with **Save Log...** (defaulting to `otvdm-uninstall.log`).

---

## 4. Command-Line Reference

```text
otvdm-setup.exe [options]
```

| Flag | Description |
|------|-------------|
| `/play=<file>` | Load and run a `.otvdm` playback file (or pass `<file.otvdm>` directly). |
| `/install` | Install or upgrade OTVDM using CLI options (no wizard). |
| `/uninstall` | Uninstall existing OTVDM installation. |
| `/silent` (or `/quiet`, `/S`) | Run unattended with no message boxes or UI prompts. |
| `/dir=<path>` | Target OTVDM installation directory. |
| `/noconsole` | Register `otvdmw.exe` (hide console window, default). |
| `/console` | Register `otvdm.exe` (show console window). |
| `/nomerge` | Overwrite `otvdm.ini` instead of smart-merging (still creates `otvdm.ini.bak`). |
| `/ini=<path>` | Explicit existing `otvdm.ini` path to merge from. |
| `/nopreservewin` | Overwrite `WINDOWS\WIN.INI`, `SYSTEM.INI`, and `MIDIMAP.CFG`. |
| `/noshortcuts` | Skip creating Start Menu shortcuts. |
| `/no-hlp-assoc` | Skip registering `otvdmhlp.exe` for `.hlp` files. |
| `/keepfiles` | Keep installed files on disk during `/uninstall`. |
| `/uninstall-app=<32\|64>:<subkey>` | Internal wrapper used by Windows Uninstall entries to run an app's pre-uninstall script, execute its uninstaller elevated, and clean up leftover folders. |
| `/lang=<tag>` | Override the installer UI language (e.g., `en-US`, `fr-CA`, `ja-JP`, `de-DE`, `he-IL`, `ar-SA`, `th-TH`). |
| `/?` (or `/help`) | Show command-line usage help. |

### Examples

* **Silent OTVDM install to `C:\otvdm` merging an existing INI:**
  ```bat
  otvdm-setup.exe /install /silent /dir="C:\otvdm" /ini="D:\backup\otvdm.ini"
  ```
* **Silent full replay of OTVDM + custom INI + multiple apps:**
  ```bat
  otvdm-setup.exe /play="D:\Deploy\win16-suite.otvdm" /silent
  ```
* **Silent uninstall keeping files on disk:**
  ```bat
  otvdm-setup.exe /uninstall /silent /keepfiles
  ```

---

## 5. Playback File Format (`.otvdm`)

Playback files use UTF-8 JSON. Relative paths (stored without a leading `<drive>:` or `\\`) are resolved recursively against the containing `.otvdm` file's directory by stripping leading path segments until a match is found, making it easy to distribute a root `.otvdm` suite alongside nested `.otvdm` files, ISO images, scripts, or installers on a USB drive or network share. Entries with `"sourceType": "otvdm"` reference another `.otvdm` file via `"otvdmPath"` (and omit `"exePath"` and `"steps"`).

```json
{
  "schemaVersion": 1,
  "otvdm": {
    "action": "install",
    "installDir": "C:\\otvdm",
    "hideConsole": true,
    "mergeIni": true,
    "preserveWindows": true,
    "createShortcuts": true,
    "associateHlp": true
  },
  "mainIniOverrides": {
    "otvdm": {
      "FixScreenSize": "1",
      "WindowMode": "normal"
    }
  },
  "applications": [
    {
      "name": "Example Suite Child",
      "sourceType": "otvdm",
      "otvdmPath": "apps\\child_app.otvdm"
    },
    {
      "name": "Example Win16 App",
      "sourceType": "iso",
      "isoPath": "isos\\example_app.iso",
      "isoMode": "copy",
      "isoCopyDir": "C:\\otvdm\\sources\\ExampleApp",
      "cleanupIsoCopy": false,
      "useAutorun": true,
      "exePath": "SETUP.EXE",
      "exeArgs": "",
      "targetDir": "C:\\EXAMPLE",
      "is32BitWith16BitInstaller": false,
      "postInstallExe": "EXAMPLE32.EXE",
      "postInstallArgs": "/RegServer",
      "postInstallAutoClose": false,
      "postInstallScript": "scripts\\Post-Install.ps1",
      "postInstallScriptShowConsole": true,
      "preUninstallScript": "scripts\\Pre-Uninstall.ps1",
      "preUninstallScriptShowConsole": true,
      "perAppIniOverrides": {
        "otvdm": {
          "AdjustDPI": "120",
          "ForceSingleProcessor": "1"
        }
      },
      "steps": [
        { "type": "WaitWindow", "title": "Example Setup", "timeoutMs": 30000 },
        { "type": "ClickButton", "controlId": 1, "childIndex": 2, "caption": "&Next >" },
        { "type": "SetText", "controlId": 1001, "childIndex": 0, "text": "C:\\EXAMPLE" },
        { "type": "ClickButton", "controlId": 1, "childIndex": 3, "caption": "&Finish" }
      ]
    }
  ]
}
```

---

## 6. Troubleshooting & Tips

* **`otvdm.ini` Precedence:** OTVDM resolves settings in this order (highest to lowest): CLI flags → `OTVDM_*` environment variables → `-ini=<file>` / `OTVDM_INI` → `<app_dir>\otvdm.ini` → `<otvdm_dir>\otvdm.ini`.
* **Custom-Drawn 16-bit Installers:** `otvdm-setup.exe` identifies controls by `controlId`, `caption`, deterministic `childIndex` (including nested panels/groupboxes), and UI Automation (`IUIAutomation`) before falling back to `ClickRelative` (`xPercent`, `yPercent`) and keystrokes (`SendKeys`).
* **`[WinDirPrograms]` & `NOTEPAD.EXE` on Windows 11:** When a 16-bit app or installer invokes a missing executable inside a redirected `WINDIR` (such as `NOTEPAD.EXE`), `krnl386` resolves it through `[WinDirPrograms]` in `otvdm.ini`, `<otvdmDir>\WINDOWS\`, `<otvdmDir>\`, and native `%SystemRoot%` / `%SystemRoot%\System32` (with `Sysnative` and `ShellExecuteExA` fallback for Windows 11 Store aliases). Both global and per-app `otvdm.ini` editors include a **WinDir Programs** category with a multi-item `WinDirPrograms` list (`Add...`, `Remove`, `Move Up`, `Move Down`), pre-populated with the 4 defaults.
* **Antivirus / UAC:** Always run playback scripts from a trusted local or network location; UAC elevation is required once at launch for `otvdm-setup.exe`.
* **Stuck ISO Mount:** If a playback run is aborted mid-install, any mounted ISO can be ejected from File Explorer or via PowerShell (`Dismount-DiskImage`).
