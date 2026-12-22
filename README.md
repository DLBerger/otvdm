# winevdm / otvdm on 64-bit Windows

[Download latest release](https://github.com/DLBerger/otvdm/releases)

16-bit Windows (Windows 1.x, 2.x, 3.0, 3.1, etc.) on 64-bit Windows

An altered version of [winevdm](https://github.com/otya128/winevdm) (a 16-bit Windows emulator), ported to 64-bit Windows.

# How to run

+ Drag and drop a Win16 executable file onto `otvdm.exe` (with console) or `otvdmw.exe` (no console), or run it directly from Explorer once OTVDM is installed.

# How to install

## Option 1: Standalone Installer (`otvdm-setup`, recommended)

+ Download and run `otvdm-setup-v<version>.exe` (or `otvdm-setup.exe` from the build output).
+ The Aero Wizard supports six workflows:
  + **Install or upgrade OTVDM (with optional apps)** (defaulting to `%SystemDrive%\otvdm`, e.g. `C:\otvdm`, or your existing installation folder). `otvdm-setup.exe` links the MSVC runtime statically (`/MT`), so it has no `VCRUNTIME140.dll` dependency on clean Windows 10/11 systems. Includes optional registration of **OTVDM Help Viewer (`otvdmhlp.exe`)** for `.hlp` files (with a Windows 10/11 Open With / Default Apps note; restores the previous association on uninstall), Start Menu shortcuts (`OTVDM Setup`, `OTVDM Configuration (otvdm.ini)`, `OTVDM README`, `Uninstall OTVDM`), and automatic extraction of 16-bit NE executable icons to `.ico` for Start Menu, Desktop, and pinned Taskbar `.lnk` shortcuts.
  + **Modify existing `otvdm.ini` configuration**: loads your active `otvdm.ini`, displays categorized options with descriptions and value editors, and saves changes back to the installation directory (with `otvdm.ini.bak` backup).
  + **Uninstall OTVDM**: removes `NtVdm64`, `otvdm_overlay.dll`, `.otvdm` file association, restores any OTVDM-managed `.hlp` association, removes shortcuts, and optionally deletes installed files (including previous `install.inf` / `installw.inf` setups) using a single **Uninstall** wizard button. Locked files (such as `otvdm_overlay.dll`) are moved to a temp folder and scheduled for deletion on reboot via `MoveFileExW(..., MOVEFILE_DELAY_UNTIL_REBOOT)` so the install folder is cleared without restarting Explorer.
  + **Install or modify an existing `.otvdm` file**: opens a saved unattended installation plan for review, editing, or execution (positioned after **Uninstall OTVDM**; double-clicking a `.otvdm` file enters this flow directly). Supports nested `.otvdm` files (`sourceType: "otvdm"`, up to depth 16) and relative paths (via the **Use relative paths** checkbox and recursive suffix-stripping resolution).
  + **Install and record 16-bit applications**:
    + Supports `.exe` installers and `.iso` disc images (mount directly or copy/extract with a live progress bar).
    + Automatically analyzes `.iso` sector geometry (`2048`, `1024`, `512`, `2352`, `2336`, `2448`-byte layouts). For non-2048-byte ISOs that Windows cannot mount directly, offers to create a temporary auto-deleted 2048-byte ISO, convert and save a permanent 2048-byte ISO (preserving original volume label and timestamps), or switch to Copy/Extract mode.
    + Records UI automation steps (`WaitWindow`, `SetText`, `SetCheck`, `SelectItem`, `ClickButton`, `SendKeys`) using `controlId`, `caption`, deterministic `childIndex`, and UI Automation (`IUIAutomation`) rather than screen-resolution pixel coordinates.
    + Supports per-application `otvdm.ini` overrides (when **App Folder** is set and **32-bit application with 16-bit installer** is unchecked): written to `<App Folder>\otvdm.ini` **before** launching the 16-bit installer and activated via `-ini=<file>` / `OTVDM_INI` so relative paths (`WINDIR=.\WINDOWS`, `INIDir=.`) resolve directly to the app folder, with redirected `WINDIR` subfolders (`.\WINDOWS`) automatically marked hidden.
    + **32-bit application with 16-bit installer** option: sets `WINDIR=%SystemRoot%`, `INIDir=%SystemRoot%`, and `EnableRegistryRedirection=0` for the 16-bit installer (requires OTVDM to already be installed or included in the plan).
    + **Post-install script, Post-install elevated run, and Pre-uninstall script**: supports optional elevated `.bat`/`.cmd`/`.ps1` scripts (with `OTVDM_DIR`, `OTVDM_APP_NAME`, `OTVDM_APP_DIR`, `OTVDM_SOURCE_DIR`, `OTVDM_PLAN_DIR`, relative paths, optional live console window that simultaneously captures output to the Setup/Uninstall log, and non-zero exit warning & continue), an optional elevated post-install executable (with arguments and auto-close), and a pre-uninstall script copied to `<App Folder>\otvdm-pre-uninstall.<ext>` (run elevated before uninstall both in-wizard and from Windows Settings / Control Panel).
    + Supports **Add `.otvdm` file...**, **Save to `.otvdm` file...** (on both the Install page and Configure 16-bit Application dialog), and **Save Log...** (`otvdm-setup.log`).
  + **Uninstall 16-bit applications**: asynchronously scans for OTVDM-managed and 16-bit Uninstall entries with a progress dialog, provides a centered **Browse `.exe`/`.otvdm`...** button, enforces protected-directory checks and double confirmation prompts (default **No**) for non-16-bit/uninstallerless executables, runs any pre-uninstall script elevated, streams progress to a live **Uninstall Log**, cleans up leftover application folders, and provides **Save Log...** (`otvdm-uninstall.log`).
+ Additional features:
  + **Smart-merge `otvdm.ini`**: preserves active settings, custom keys, and custom sections (such as `[EnumFontLimitation]`) while adding newly introduced options and comments.
  + **Preserve `WINDOWS` user files**: keeps existing `WINDOWS\WIN.INI`, `WINDOWS\SYSTEM.INI`, and `WINDOWS\SYSTEM\MIDIMAP.CFG` when upgrading.
  + **Test 16-bit App**: launches `TEST16.EXE` on top of other windows to verify `NtVdm64` integration.
  + **`[WinDirPrograms]` & native Windows fallback**: when a 16-bit app launches a missing executable from the redirected `WINDIR` (such as `NOTEPAD.EXE`), `krnl386` checks `[WinDirPrograms]` in `otvdm.ini`, `<otvdmDir>\WINDOWS\`, `<otvdmDir>\`, and native `%SystemRoot%` / `%SystemRoot%\System32` (with `Sysnative` and `ShellExecuteExA` fallback for Windows 11 Store aliases).
+ Unattended/CLI flags are also supported (`/install`, `/uninstall`, `/silent`, `/dir=<path>`, `/noconsole`, `/console`, `/nomerge`, `/ini=<path>`, `/nopreservewin`, `/noshortcuts`, `/no-hlp-assoc`, `/keepfiles`, `/play=<file.otvdm>`, `/lang=<tag>`, `/?`).

## Option 2: Portable ZIP / Manual INF

+ Download the latest release (`otvdm-v<version>.zip`) and extract it, or compile from source.
+ To integrate with Windows so Win16 binaries run directly:
  + **Without console window (recommended):** run the `"install (no console)"` shortcut, or right-click `installw.inf` and select **Install**
  + **With console window (for logs/debugging):** run the `"install"` shortcut, or right-click `install.inf` and select **Install**
+ You can now execute Win16 binaries directly!

If the registry is reset by a Windows Update, run the installer or INF install step again.

To uninstall, remove **OTVDM (16-bit Windows Emulator)** from Windows **Settings → Apps → Installed apps** (or run `otvdm-setup.exe /uninstall`, or `uninstall.reg` for manual INF installs).

# Configuration

See [otvdm.ini](otvdm.ini).

+ Option resolution precedence (`krnl386/conf.c`): CLI option → `OTVDM_<OPTION>` environment variable → `-ini=<file>` / `OTVDM_INI=<file>` → program directory `otvdm.ini` → global `otvdm.ini`.
+ Directory paths (`WINDIR`, `INIDir`) support `%VAR%` environment variable expansion (e.g. `WINDIR=%SystemRoot%`), and missing `WINDOWS` (`SYSTEM`, `SYSTEM32`, `dummydll`) and `INIDir` (`WIN.INI`, `SYSTEM.INI`) structures are created automatically; per-application `WINDIR` subfolders (such as `.\WINDOWS`) are marked hidden while `INIDir=.` keeps `.ini` files visible in the app folder.
+ `[WinDirPrograms]` maps missing executables requested from a redirected `WINDIR` (e.g. `NOTEPAD.EXE=%SystemRoot%\notepad.exe`, `WRITE.EXE=%SystemRoot%\notepad.exe`, `PBRUSH.EXE=%SystemRoot%\System32\mspaint.exe`, `WINHELP.EXE=otvdmhlp.exe`, `WINHLP32.EXE=otvdmhlp.exe`). Standard INI comments (`;`) are allowed; the section ends at the next `[Section]` header or end of file.

# How to compile (Visual Studio + CMake)

+ Install Visual Studio 2022 or Visual Studio 2026 with C++ desktop development tools
+ Install [MSYS2](https://www.msys2.org/) (`winget install msys2.msys2`), open the MSYS2 shell, and install `binutils` (`as.exe`, `objcopy.exe`), `bison`, and `flex`:
  ```sh
  pacman -Syu
  pacman -S --needed mingw-w64-ucrt-x86_64-binutils bison flex
  ```
+ Add `C:\msys64\ucrt64\bin` (or `C:\msys64\mingw32\bin`) and `C:\msys64\usr\bin` to your `PATH`
+ Clone and build (`Win32` / 32-bit target):
  ```sh
  git clone https://github.com/DLBerger/otvdm.git
  cd otvdm
  cmake -S . -B build -G "Visual Studio 18 2026" -A Win32
  cmake --build build --config Release --parallel
  ```
  (Use `"Visual Studio 17 2022"` if building with VS 2022.) The `Release` build also packages `build/otvdm-v<version>.zip` (via `portable_layout`) and `build/otvdm-setup-v<version>.exe` (via `otvdm-setup`), plus the installer unit test executables (`otvdm-ini-merge-test`, `otvdm-phase1-test`, `otvdm-phase2-test`, `otvdm-phase3-test`, `otvdm-phase5-test`).

## Optional VM backend CMake options

The optional hypervisor backends (HAXM, GVM, WHPX) are **enabled by default** to
match the original build behaviour. You can disable any of them individually if
you don't have the required drivers/headers (e.g. on MSYS2/MinGW):

| Option               | Default | Description                                                  |
|----------------------|---------|--------------------------------------------------------------|
| `-DENABLE_HAXMVM=ON` | enabled | HAXM (Intel Hardware Accelerated Execution Manager) backend  |
| `-DENABLE_GVM=ON`    | enabled | GVM (Google Virtual Machine) backend                         |
| `-DENABLE_WHPXVM=ON` | enabled | Windows Hypervisor Platform (WHPX) backend                   |

Other build configurations:
```sh
# Debug
cmake -S . -B build-debug -G "Visual Studio 18 2026" -A Win32
cmake --build build-debug --config Debug --parallel

# RelWithDebInfo
cmake -S . -B build-relwithdebinfo -G "Visual Studio 18 2026" -A Win32
cmake --build build-relwithdebinfo --config RelWithDebInfo --parallel
```

# How does it work?

This program contains the following items

+ CPU Emulator
  + 64-bit Windows cannot modify LDT(NtSetInformationProcess(,ProcessLdtInformation,,) always returns error)
+ wine based Win16->Win32 conversion codes:
  ```c
  BOOL16 WINAPI DestroyWindow16( HWND16 hwnd )
  {
      return DestroyWindow( WIN_Handle32(hwnd) );
  }
  ```
  Relay routines from 16-bit to 32-bit are autogenerated by convspec
  ```spec
  53  pascal -ret16 DestroyWindow(word) DestroyWindow16
  ```
+ DOS emulation for Win16
+ 16-bit <=> native HANDLE conversion
+ Fix compatibility problems, fix compatibility problems

## install.inf

When 64-bit Windows detects a 16-bit executable or installer, it uses the `NtVdm64` registry mechanism to launch an alternative 32/64-bit host instead.
`install.inf` registers `otvdm.exe` under `NtVdm64` (so 16-bit programs run with a console window attached for diagnostic output) and adds an **OTVDM (16-bit Windows Emulator)** entry to Windows **Installed apps** for uninstallation.

## installw.inf

`installw.inf` performs the same `NtVdm64` and Windows **Installed apps** registration as `install.inf`, except it maps 16-bit programs to `otvdmw.exe` instead of `otvdm.exe`. This runs Win16 applications and installers **without** opening a console window, which is recommended for normal desktop use (matching the `"install (no console)"` shortcut).

Uninstalling either `install.inf` or `installw.inf` (via **Settings → Apps → Installed apps** or `DefaultUninstall`) removes the `NtVdm64` and `Uninstall` registry keys and prompts you if you want to manually delete the extracted folder.

## WINDOWS & Desktop directory redirection

Some Win16 programs try to save their settings in `%WINDIR%\<filename>.ini` or create shortcuts/files in `<WINDIR>\Desktop`.

+ In recent Windows, writing directly to `%WINDIR%` is restricted, so `krnl386` redirects `WINDOWS` / `INIDir` as configured in `otvdm.ini` (and automatically creates `SYSTEM`, `SYSTEM32`, `dummydll`, `WIN.INI`, and `SYSTEM.INI` if missing).
+ References to `C:\WINDOWS\Desktop` or `<WINDIR>\Desktop` are redirected to the real Windows user Desktop (`CSIDL_DESKTOPDIRECTORY`).

# winevdm
```bat
winevdm.exe [--app-name app.exe] command line
winevdm.exe CALC.EXE
```
It can also run DOS executables (DOS emulator-like).
You can set the DOS version with the VDMDOSVER environment variable.

DOS emulation is incomplete and it is recommended to use DOSBox or [MS-DOS Player](http://takeda-toshiya.my.coocan.jp/msdos/).

# Documentation Maintenance

Keep `README.md`, `READMEJP.md`, `InstallerReadme.MD`, `InstallerImplementationPlan.MD`, and `OTVDM INI Options.MD` synchronized with code, installer UI, `.otvdm` schema, and `otvdm.ini` changes as part of every feature or bug-fix cycle.
