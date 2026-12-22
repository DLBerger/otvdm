# OTVDM Configuration Options

OTVDM options can be set in `.ini` files, via environment variables, or directly on the command line before the target 16-bit executable.

## Ways to Set Options & Precedence Order

When the same option is specified in multiple places, OTVDM resolves it in the following order from **highest priority** to **lowest priority**:

1. **Command-line options** (highest priority)
   - Place single-dash options **before** the target `.exe` path (arguments after the `.exe` are passed untouched to the 16-bit program):
     - Value options: `-<option>=<value>` (for example, `-WindowMode=maximized`, `-WineDebug=+all`)
     - Boolean options: `-<option>` or `-<option>=1` / `true` / `yes` to enable, and `-no<option>` or `-<option>=0` / `false` / `no` to disable
     - Option names are case-insensitive (`-winedebug=+all` and `-WineDebug=+all` are equivalent).
     - Double-dash options (other than `--app-name`) and slash (`/`) options are not used for OTVDM flags so Unix and Windows paths work cleanly.
2. **Environment variables**
   - Every INI option has a corresponding environment variable named `OTVDM_<OPTION_IN_UPPERCASE>` (for example, `OTVDM_WINDOWMODE`, `OTVDM_WINEDEBUG`, `OTVDM_DISABLEAERO`).
   - Compatibility environment variables `WINEDEBUG`, `VDMDOSVER`, and `WINVER` are also honored when their `OTVDM_*` counterparts are not set.
3. **Explicit INI file (`-ini=<file>` or `OTVDM_INI=<file>`)**
   - `-ini=<file>` on the command line takes precedence over `OTVDM_INI=<file>` in the environment.
   - If explicitly specified, the file must exist or OTVDM will fail to start.
4. **Program-directory `otvdm.ini`**
   - An `otvdm.ini` placed in the same directory as the 16-bit executable being launched provides application-specific overrides.
5. **Global `otvdm.ini`**
   - The `otvdm.ini` located in the same directory as `otvdm.exe` / `otvdmw.exe`.
6. **Built-in defaults** (lowest priority)

### Validation & Contradictions

OTVDM validates all options before launching the 16-bit VM and exits with an error explaining the problem if:
- An unknown `-option` is passed before the target executable.
- `-no<option>` is used on a non-boolean option.
- Conflicting command-line flags are passed (such as both `-EnableVisualStyle` and `-noEnableVisualStyle`).
- `EnableFontAntialias=1` is combined with an explicit `ForceFontQuality` value other than `-1` or `3`.
- A numeric, boolean, version, or `WindowMode` value is invalid or out of range.
- A file specified via `-ini=<file>` or `OTVDM_INI=<file>` does not exist.

---

## Alphabetical Reference

### `AdjustDPI`
- **Type:** Integer (`>= 0`) | **Default:** `0` (disabled)
- **CLI:** `-AdjustDPI=<dpi>` | **Env:** `OTVDM_ADJUSTDPI`
- Overrides the DPI reported to 16-bit applications (commonly set to `120` or `96`). Useful for programs—especially Visual Basic apps—that calculate font and window sizes from DPI and overflow on high-DPI displays.

### `DIBPalette`
- **Type:** Boolean (`0`/`1`) | **Default:** `0`
- **CLI:** `-DIBPalette`, `-noDIBPalette` | **Env:** `OTVDM_DIBPALETTE`
- Emulates 8-bpp (256-color) palette mode using DIBs when the `256color` compatibility mode is active.

### `DisableAero`
- **Type:** Boolean (`0`/`1`) | **Default:** `1`
- **CLI:** `-DisableAero`, `-noDisableAero` | **Env:** `OTVDM_DISABLEAERO`
- Disables DWM/Aero non-client window frame rendering (`DWMNCRP_DISABLED`) for 16-bit windows. Disabling Aero improves visual compatibility with classic Win16 window borders; set to `0` (`-noDisableAero`) to allow modern DWM frames.

### `dosemu`
- **Type:** String | **Default:** `otvdm.exe`
- **CLI:** `-dosemu=<path>` | **Env:** `OTVDM_DOSEMU`
- External emulator executable used to launch MS-DOS programs (for example, `msdos.exe` for MS-DOS Player or `dosbox.exe`).

### `DWMDesktopDCFix`
- **Type:** Boolean (`0`/`1`) | **Default:** `0`
- **CLI:** `-DWMDesktopDCFix`, `-noDWMDesktopDCFix` | **Env:** `OTVDM_DWMDESKTOPDCFIX`
- Enables a workaround for DWM desktop DC XOR composition issues.

### `DWMDesktopDCFixBackgroundColorB`
- **Type:** Integer (`0`–`255`) | **Default:** `254`
- **CLI:** `-DWMDesktopDCFixBackgroundColorB=<0-255>` | **Env:** `OTVDM_DWMDESKTOPDCFIXBACKGROUNDCOLORB`
- Blue channel (`0`–`255`) used by `DWMDesktopDCFix`.

### `DWMDesktopDCFixBackgroundColorG`
- **Type:** Integer (`0`–`255`) | **Default:** `254`
- **CLI:** `-DWMDesktopDCFixBackgroundColorG=<0-255>` | **Env:** `OTVDM_DWMDESKTOPDCFIXBACKGROUNDCOLORG`
- Green channel (`0`–`255`) used by `DWMDesktopDCFix`.

### `DWMDesktopDCFixBackgroundColorR`
- **Type:** Integer (`0`–`255`) | **Default:** `254`
- **CLI:** `-DWMDesktopDCFixBackgroundColorR=<0-255>` | **Env:** `OTVDM_DWMDESKTOPDCFIXBACKGROUNDCOLORR`
- Red channel (`0`–`255`) used by `DWMDesktopDCFix`.

### `ElevationShim`
- **Type:** String | **Default:** *(empty)*
- **CLI:** `-ElevationShim=<path>` | **Env:** `OTVDM_ELEVATIONSHIM`
- Runs a compatibility shim executable for elevated child processes (full path required if not in `%PATH%`). For example, `isfixload.exe` helps prevent InstallShield installers from hanging on `SendMessageA(HWND_BROADCAST)`.

### `EnableFontAntialias`
- **Type:** Boolean (`0`/`1`) | **Default:** `0`
- **CLI:** `-EnableFontAntialias`, `-noEnableFontAntialias` | **Env:** `OTVDM_ENABLEFONTANTIALIAS`
- Forces font quality to `3` (non-antialiased) when set to `1`. Conflicts with setting `ForceFontQuality` to any value other than `-1` or `3`.

### `EnableRegistryRedirection`
- **Type:** Boolean (`0`/`1`) | **Default:** `0`
- **CLI:** `-EnableRegistryRedirection`, `-noEnableRegistryRedirection` | **Env:** `OTVDM_ENABLEREGISTRYREDIRECTION`
- Redirects Win16 registry operations to `HKEY_CURRENT_USER\Software\otvdm\HKEY_CLASSES_ROOT`, `HKEY_CURRENT_USER`, and `HKEY_LOCAL_MACHINE` instead of modifying the host Windows registry.

> [!WARNING]
> **No fallback to the real system registry:** When `EnableRegistryRedirection=1`, all Win16 `Reg*` calls on `HKCR`, `HKCU`, and `HKLM` are unconditionally redirected to `HKCU\Software\otvdm\...`. Existing keys in the real Windows registry will **not** be visible to 16-bit applications, which can break programs that expect standard Windows/COM/file-association entries unless you import them into the redirected hive (for example, `SETUP.REG` using 16-bit `REGEDIT`).

### `EnableVisualStyle`
- **Type:** Boolean (`0`/`1`) | **Default:** `0`
- **CLI:** `-EnableVisualStyle`, `-noEnableVisualStyle` | **Env:** `OTVDM_ENABLEVISUALSTYLE`
- Activates the Windows Visual Styles (`comctl32` v6) manifest for controls. May reduce compatibility with some older Win16 applications.

### `EnumFontLimitation`
- **Type:** Boolean (`0`/`1`) | **Default:** `0`
- **CLI:** `-EnumFontLimitation`, `-noEnumFontLimitation` | **Env:** `OTVDM_ENUMFONTLIMITATION`
- Limits the number of fonts enumerated to 16-bit programs that crash or misbehave when too many fonts are installed. When enabled, individual fonts can be allowed or excluded under the `[EnumFontLimitation]` INI section (`<font name>=1` or `0`).

### `EnvironmentVariableLimitation`
- **Type:** Boolean (`0`/`1`) | **Default:** `1`
- **CLI:** `-EnvironmentVariableLimitation`, `-noEnvironmentVariableLimitation` | **Env:** `OTVDM_ENVIRONMENTVARIABLELIMITATION`
- Limits the size/length of environment variable strings exposed to 16-bit tasks to avoid buffer overflows in old applications.

### `FixScreenSize`
- **Type:** Boolean (`0`/`1`) | **Default:** `0`
- **CLI:** `-FixScreenSize`, `-noFixScreenSize` | **Env:** `OTVDM_FIXSCREENSIZE`
- Adjusts the reported screen size to account for the Windows taskbar.

### `ForceFontQuality`
- **Type:** Integer (`-1`–`5`) | **Default:** `-1`
- **CLI:** `-ForceFontQuality=<-1..5>` | **Env:** `OTVDM_FORCEFONTQUALITY`
- Overrides TrueType font rendering quality:
  - `-1`: No forced quality
  - `0`: Default
  - `1`: Draft
  - `2`: Proof
  - `3`: Non-antialiased
  - `4`: Antialiased
  - `5`: ClearType

### `ForceSingleProcessor`
- **Type:** Boolean (`0`/`1`) | **Default:** `0`
- **CLI:** `-ForceSingleProcessor`, `-noForceSingleProcessor` | **Env:** `OTVDM_FORCESINGLEPROCESSOR`
- Pins OTVDM to a single CPU core (`SetProcessAffinityMask`), improving reliability for programs that rely on tight timing or multi-process synchronization.

### `IAmNotNT`
- **Type:** Boolean (`0`/`1`) | **Default:** `0`
- **CLI:** `-IAmNotNT`, `-noIAmNotNT` | **Env:** `OTVDM_IAMNOTNT`
- When `1`, hides the Windows NT flag (`WF_WINNT`) from 16-bit applications so programs that refuse to run on Windows NT behave as if running on Windows 9x/3.x.

### `INIDir`
- **Type:** String (directory path) | **Default:** `.\WINDOWS`
- **CLI:** `-INIDir=<path>` | **Env:** `OTVDM_INIDIR`
- Directory where Win16 `.ini` file accesses (`win.ini`, `system.ini`, and relative application `.ini` files) are redirected, separated from `WINDIR`. Supports `%VAR%` environment variable expansion (via `ExpandEnvironmentStringsA`). For per-application `otvdm.ini` files, `INIDir=.` is recommended so `.ini` files stay directly in the application folder for easy access while `WINDIR=.\WINDOWS` stays hidden. When `INIDir` is a relative path set inside an `.ini` file (including a per-program `otvdm.ini` or `-ini=<file>`), it is resolved relative to **that `.ini` file's directory**; when set via `-INIDir` or `OTVDM_INIDIR`, relative paths are resolved against the current working directory. Missing `INIDir` directories and `WIN.INI` / `SYSTEM.INI` files are created automatically.

### `ini` *(CLI / Environment only)*
- **Type:** File path | **Default:** *(none)*
- **CLI:** `-ini=<file>` | **Env:** `OTVDM_INI`
- Specifies an explicit `.ini` configuration file to use with higher priority than both the program-directory `otvdm.ini` and the global `otvdm.ini`. The specified file must exist.

### `ISO`
- **Type:** `<file>[,<drive>]` (repeatable on CLI or as multiple `ISO=` lines in `otvdm.ini`, up to 25 ISOs) | **Default:** *(none)*
- **CLI:** `-ISO=<file>[,<drive>]` | **Env:** `OTVDM_ISO`
- Mounts up to 25 standard `.iso` images in order via Windows' Virtual Disk API (`virtdisk.dll`) before resolving and launching the target 16-bit executable (also searching the mounted ISO roots if the target filename is not found in `.` or `%PATH%`). In `otvdm.ini`, you can specify multiple `ISO=` lines in order (or `;`-separated values).
- If `,<drive>` (e.g. `E` or `E:`) is specified, OTVDM mounts that ISO on that exact drive letter and **fails with an explanation** if the drive letter is already in use, duplicated across ISOs, or cannot be assigned.
  - When running as Administrator, OTVDM moves the Mount Manager volume directly to `<drive>:`.
  - When running **without** Administrator privileges (`Access denied` from Mount Manager), OTVDM automatically falls back to `DefineDosDevice` to alias `<drive>:` to the mounted CD-ROM device in your user session so Administrator rights are not required. In fallback mode, both the Windows-assigned drive letter and `<drive>:` remain occupied (and are tracked as taken across multiple ISOs); when `UnmountISO=1`, the alias is removed automatically on exit.
- Relative ISO paths inside an `.ini` file are resolved relative to that `.ini` file's directory.
- When `otvdmw.exe` is launched with `-ISO=<file>` (or `ISO` in config) and no target `.exe` on the command line, it mounts the ISO first and opens the File Open dialog directly inside the mounted ISO root.

### `MapLowWordUserHandle`
- **Type:** Boolean (`0`/`1`) | **Default:** `0`
- **CLI:** `-MapLowWordUserHandle`, `-noMapLowWordUserHandle` | **Env:** `OTVDM_MAPLOWWORDUSERHANDLE`
- Enables low-word USER handle mapping compatibility behavior for 16-bit handles.

### `PeekMessageSleep`
- **Type:** Integer (`>= 0`) | **Default:** `0` (disabled)
- **CLI:** `-PeekMessageSleep=<ms>` | **Env:** `OTVDM_PEEKMESSAGESLEEP`
- Sleeps for the specified number of milliseconds in `PeekMessage` to reduce 100% CPU usage in programs that poll the message queue in a tight loop.

### `SeparateTaskbar`
- **Type:** Integer (`0`–`2`) | **Default:** `2`
- **CLI:** `-SeparateTaskbar=<0|1|2>` | **Env:** `OTVDM_SEPARATETASKBAR`
- Controls how Win16 application windows are grouped on the Windows taskbar:
  - `0`: Do not separate
  - `1`: Separate per `otvdm.exe` process
  - `2`: Separate per application

### `SeparateWOWVDM`
- **Type:** Boolean (`0`/`1`) | **Default:** `1`
- **CLI:** `-SeparateWOWVDM`, `-noSeparateWOWVDM` | **Env:** `OTVDM_SEPARATEWOWVDM`
- Runs each 16-bit application in its own separate VDM process (`1`) rather than sharing a single WOW VDM server (`0`).

### `UnmountISO`
- **Type:** Boolean (`0`/`1`) | **Default:** `1`
- **CLI:** `-UnmountISO`, `-noUnmountISO` | **Env:** `OTVDM_UNMOUNTISO`
- When `1` (the default), an ISO mounted by OTVDM via `ISO` is automatically detached when the 16-bit process exits. When `0`, it remains mounted after exit. (ISOs that were already mounted before OTVDM started are never unmounted.)

### `VDMDOSVER`
- **Type:** Version (`major.minor`) | **Default:** *(empty, reports `8.0`)*
- **CLI:** `-VDMDOSVER=<major.minor>` | **Env:** `OTVDM_VDMDOSVER` (fallback: `VDMDOSVER`)
- Overrides the MS-DOS version reported to 16-bit programs (for example, `6.22`).

### `vm`
- **Type:** String | **Default:** `vm86.dll`
- **CLI:** `-vm=<dll>` | **Env:** `OTVDM_VM`
- Selects the CPU virtualization/emulation backend DLL:
  - `vm86.dll`: Software x86 emulator (slowest, most compatible and stable)
  - `haxmvm.dll`: Intel HAXM hypervisor backend
  - `gvm.dll`: GVM (KVM for Windows) hypervisor backend
  - `whpxvm.dll`: Windows Hypervisor Platform (WHPX) backend

### `WINDIR`
- **Type:** String | **Default:** `.\WINDOWS`
- **CLI:** `-WINDIR=<path>` | **Env:** `OTVDM_WINDIR`
- Path to the redirected 16-bit `WINDOWS` directory (relative to the `.ini` / OTVDM directory or an absolute path), used for `GetWindowsDirectory`, `SYSTEM` files, and system DLLs. Supports `%VAR%` environment variable expansion (e.g. `WINDIR=%SystemRoot%` via `ExpandEnvironmentStringsA`), automatically creates missing `WINDOWS`, `SYSTEM`, `SYSTEM32`, and `dummydll` directories, and redirects `C:\WINDOWS\Desktop` / `<WINDIR>\Desktop` to the real user Desktop (`CSIDL_DESKTOPDIRECTORY`). In per-application `otvdm.ini` files created by `otvdm-setup.exe`, a relative subfolder inside the app folder (such as the recommended `.\WINDOWS`) is automatically marked hidden. Redirected `.ini` files are configured separately via `INIDir` (use `INIDir=.` in per-app configs to keep `.ini` files visible).

### `WindowMode`
- **Type:** String enum | **Default:** `default`
- **CLI:** `-WindowMode=<mode>` | **Env:** `OTVDM_WINDOWMODE`
- Controls how application main windows are opened:
  - `default`: Use host/application preferred method
  - `normal`: Open in a normal window
  - `minimized`: Open minimized
  - `maximized`: Open maximized
  - `fullscreen`: Open borderless full-screen
  - `minnoactive`: Open minimized without activating
  - `noactive`: Open normal window without activating

### `WineDebug`
- **Type:** String | **Default:** *(empty)*
- **CLI:** `-WineDebug=<spec>` | **Env:** `OTVDM_WINEDEBUG` (fallback: `WINEDEBUG`)
- Configures Wine debug channels using standard `WINEDEBUG` syntax (for example, `+all,warn-heap` or `-all`).

### `WINEDEBUG_LOG`
- **Type:** File path | **Default:** *(empty — uses standard `stderr`)*
- **CLI:** `-WINEDEBUG_LOG=<file>` | **Env:** `OTVDM_WINEDEBUG_LOG`
- Redirects Wine and OTVDM debug output (`stderr`) to the specified log file (unbuffered). Useful with `otvdmw.exe` (which has no console window) or PowerShell. Relative paths inside an `.ini` file are resolved relative to that `.ini` file's directory.

### `WINVER`
- **Type:** Version (`major.minor`) | **Default:** *(empty, reports `3.95`)*
- **CLI:** `-WINVER=<major.minor>` | **Env:** `OTVDM_WINVER` (fallback: `WINVER`)
- Overrides the Windows version reported to 16-bit programs (for example, `3.1` or `3.11`).

---

## Additional INI Sections

### `[WinDirPrograms]`
Maps missing executables requested from a redirected `WINDIR` to native Windows or OTVDM programs. Relative paths resolve relative to the OTVDM installation directory; standard INI comments (`;`) are allowed, and the section ends at the next `[Section]` header or end of file.

Default entries in `otvdm.ini`:
```ini
[WinDirPrograms]
NOTEPAD.EXE=%SystemRoot%\notepad.exe
WRITE.EXE=%SystemRoot%\notepad.exe
PBRUSH.EXE=%SystemRoot%\System32\mspaint.exe
WINHELP.EXE=otvdmhlp.exe
WINHLP32.EXE=otvdmhlp.exe
```

If an executable requested from the redirected `WINDIR` is not mapped here, `krnl386` also checks `<otvdmDir>\WINDOWS\`, `<otvdmDir>\`, and native `%SystemRoot%` / `%SystemRoot%\System32` (with `Sysnative` and `ShellExecuteExA` fallback for Windows 11 Store aliases).

### `[EnumFontLimitation]`
When `EnumFontLimitation=1`, lists individual font names to include (`=1`) or exclude (`=0`) when enumerating fonts to 16-bit applications (for example, `MS Serif=1`, `Webdings=0`).
