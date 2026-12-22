#pragma once

namespace otvdm_const {

// Executables & File Names
inline constexpr wchar_t kExeConsole[]        = L"otvdm.exe";
inline constexpr wchar_t kExeNoConsole[]      = L"otvdmw.exe";
inline constexpr wchar_t kSetupExeName[]      = L"otvdm-setup.exe";
inline constexpr wchar_t kIniFileName[]       = L"otvdm.ini";
inline constexpr wchar_t kIniBackupName[]     = L"otvdm.ini.bak";
inline constexpr wchar_t kReadmeFileName[]    = L"README.txt";
inline constexpr wchar_t kAutorunInf[]        = L"AUTORUN.INF";
inline constexpr wchar_t kSetupFallbackExe[]  = L"SETUP.EXE";
inline constexpr wchar_t kInstallFallbackExe[]= L"INSTALL.EXE";
inline constexpr wchar_t kSubSetupExe[]       = L"setup\\SETUP.EXE";
inline constexpr wchar_t kPreUninstallBaseName[] = L"otvdm-pre-uninstall";
inline constexpr wchar_t kExeWinHlp[]         = L"otvdmhlp.exe";
inline constexpr wchar_t kExeLegacyWinHlp32[] = L"winhlp32.exe";

// File Extensions & Dialog Filters
inline constexpr wchar_t kExtOtvdm[]          = L".otvdm";
inline constexpr wchar_t kExtHlp[]            = L".hlp";
inline constexpr wchar_t kExtBat[]            = L".bat";
inline constexpr wchar_t kExtCmd[]            = L".cmd";
inline constexpr wchar_t kExtPs1[]            = L".ps1";
inline constexpr wchar_t kExtZip[]            = L".zip";
inline constexpr wchar_t kExtExe[]            = L".exe";
inline constexpr wchar_t kDefaultPlanName[]   = L"otvdm-setup.otvdm";
inline constexpr wchar_t kDefaultLogName[]    = L"otvdm-setup.log";
inline constexpr wchar_t kDefaultUninstallLogName[] = L"otvdm-uninstall.log";
inline constexpr wchar_t kPlanDefExt[]        = L"otvdm";
inline constexpr wchar_t kIniDefExt[]         = L"ini";
inline constexpr wchar_t kLogDefExt[]         = L"log";
inline constexpr wchar_t kPlanFilter[]        = L"OTVDM Playback (*.otvdm)\0*.otvdm\0All Files (*.*)\0*.*\0";
inline constexpr wchar_t kIniFilter[]         = L"INI Files (*.ini)\0*.ini\0All Files (*.*)\0*.*\0";
inline constexpr wchar_t kLogFilter[]         = L"Log Files (*.log)\0*.log\0Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
inline constexpr wchar_t kIsoFilter[]         = L"ISO Images (*.iso)\0*.iso\0All Files (*.*)\0*.*\0";
inline constexpr wchar_t kExeFilter[]         = L"Executables (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
inline constexpr wchar_t kScriptFilter[]      = L"Scripts (*.bat;*.cmd;*.ps1)\0*.bat;*.cmd;*.ps1\0Batch Files (*.bat;*.cmd)\0*.bat;*.cmd\0PowerShell Scripts (*.ps1)\0*.ps1\0All Files (*.*)\0*.*\0";
inline constexpr wchar_t kTest16WindowTitle[] = L"OTVDM Proof of Life";

// Directories & Prefixes
inline constexpr wchar_t kDefaultDirSuffix[]  = L"\\otvdm";
inline constexpr wchar_t kFallbackInstallDir[]= L"C:\\otvdm";
inline constexpr wchar_t kStartMenuSubdir[]   = L"\\OTVDM";
inline constexpr wchar_t kSourcesSubdir[]     = L"\\sources\\";
inline constexpr wchar_t kDefaultAppSrcName[] = L"AppSource";
inline constexpr wchar_t kTempPrefix[]        = L"otvdm-setup-";
inline constexpr wchar_t kPayloadZipName[]    = L"payload.zip";
inline constexpr wchar_t kStageDirName[]      = L"stage";
inline constexpr wchar_t kWindowsSubdir[]     = L"WINDOWS";
inline constexpr wchar_t kPreservedWinIni[]   = L"windows\\win.ini";
inline constexpr wchar_t kPreservedSysIni[]   = L"windows\\system.ini";
inline constexpr wchar_t kPreservedMidiCfg[]  = L"windows\\system\\midimap.cfg";
inline constexpr wchar_t kTest16RelPath[]     = L"TEST16.EXE";

// Registry Keys & Values
inline constexpr wchar_t kRegNtVdm64Base[]    = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\NtVdm64";
inline constexpr wchar_t kRegNtVdm64KeyNew[]  = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\NtVdm64\\0OTVDM";
inline constexpr wchar_t kRegNtVdm64KeyOld[]  = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\NtVdm64\\OTVDM";
inline constexpr wchar_t kRegUninstallParent[]= L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
inline constexpr wchar_t kRegUninstallKey[]   = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OTVDM";
inline constexpr wchar_t kRegDisplayName[]    = L"OTVDM (16-bit Windows Emulator)";
inline constexpr wchar_t kRegPublisher[]      = L"otvdm";
inline constexpr wchar_t kRegNtVdmCmdLine[]   = L" --ntvdm64: \"%m\" --ntvdm64-args: %c";
inline constexpr wchar_t kRegClassesRoot[]    = L"SOFTWARE\\Classes";
inline constexpr wchar_t kRegClassesHlp[]     = L"SOFTWARE\\Classes\\.hlp";
inline constexpr wchar_t kRegClassesHlpOpenWith[] = L"SOFTWARE\\Classes\\.hlp\\OpenWithProgids";
inline constexpr wchar_t kRegUserClassesHlp[] = L"Software\\Classes\\.hlp";
inline constexpr wchar_t kRegHlpProgId[]      = L"otvdm.hlpfile";
inline constexpr wchar_t kRegClassesHlpProgId[] = L"SOFTWARE\\Classes\\otvdm.hlpfile";
inline constexpr wchar_t kRegHlpAppSubkey[]   = L"Applications\\otvdmhlp.exe";
inline constexpr wchar_t kRegClassesHlpApp[]  = L"SOFTWARE\\Classes\\Applications\\otvdmhlp.exe";
inline constexpr wchar_t kRegHlpTypeName[]    = L"OTVDM Windows Help File";
inline constexpr wchar_t kRegHlpAppFriendly[] = L"OTVDM Help Viewer";
inline constexpr wchar_t kRegValHlpAssocManaged[] = L"HlpAssocManaged";
inline constexpr wchar_t kRegValHlpPrevExisted[]  = L"HlpPrevKeyExisted";
inline constexpr wchar_t kRegValHlpPrevProgId[]   = L"HlpPrevProgId";
inline constexpr wchar_t kRegValHlpPrevUserExisted[] = L"HlpPrevUserExisted";
inline constexpr wchar_t kRegValHlpPrevUserProgId[]  = L"HlpPrevUserProgId";
inline constexpr wchar_t kRegValPreUninstallScript[]      = L"OtvdmPreUninstallScript";
inline constexpr wchar_t kRegValPreUninstallShowConsole[] = L"OtvdmPreUninstallShowConsole";

// Script Environment Variables
inline constexpr wchar_t kEnvOtvdmDir[]       = L"OTVDM_DIR";
inline constexpr wchar_t kEnvOtvdmAppName[]   = L"OTVDM_APP_NAME";
inline constexpr wchar_t kEnvOtvdmAppDir[]    = L"OTVDM_APP_DIR";
inline constexpr wchar_t kEnvOtvdmSourceDir[] = L"OTVDM_SOURCE_DIR";
inline constexpr wchar_t kEnvOtvdmPlanDir[]   = L"OTVDM_PLAN_DIR";

// INI Sections
inline constexpr char kIniSectionOtvdm[]      = "otvdm";
inline constexpr char kIniSectionWinDirPrograms[] = "WinDirPrograms";
inline constexpr char kIniSectionEnumFonts[]  = "EnumFontLimitation";

// Plan Actions, Modes & Step Types
inline constexpr char kActionInstall[]        = "install";
inline constexpr char kActionUpgrade[]        = "upgrade";
inline constexpr char kActionSkip[]           = "skip";
inline constexpr char kSourceExe[]            = "exe";
inline constexpr char kSourceIso[]            = "iso";
inline constexpr char kSourceOtvdm[]          = "otvdm";
inline constexpr int  kMaxNestedOtvdmDepth    = 16;
inline constexpr int  kPostInstallWindowTimeoutMs = 15000;
inline constexpr int  kPostInstallSettleMs        = 1500;
inline constexpr int  kPostInstallCloseTimeoutMs  = 5000;
inline constexpr int  kPostInstallPollMs          = 150;
inline constexpr char kIsoModeMount[]         = "mount";
inline constexpr char kIsoModeCopy[]          = "copy";
inline constexpr wchar_t kIsoModeCopyW[]      = L"copy";

// CLI Flags & Prefixes
inline constexpr wchar_t kCliInstall[]        = L"/install";
inline constexpr wchar_t kCliUninstall[]      = L"/uninstall";
inline constexpr wchar_t kCliPlayPrefix[]     = L"/play=";
inline constexpr wchar_t kCliSilent[]         = L"/silent";
inline constexpr wchar_t kCliQuiet[]          = L"/quiet";
inline constexpr wchar_t kCliS[]              = L"/S";
inline constexpr wchar_t kCliConsole[]        = L"/console";
inline constexpr wchar_t kCliNoConsole[]      = L"/noconsole";
inline constexpr wchar_t kCliNoMerge[]        = L"/nomerge";
inline constexpr wchar_t kCliNoPreserveWin[]  = L"/nopreservewin";
inline constexpr wchar_t kCliNoShortcuts[]    = L"/noshortcuts";
inline constexpr wchar_t kCliNoHlpAssoc[]     = L"/no-hlp-assoc";
inline constexpr wchar_t kCliKeepFiles[]      = L"/keepfiles";
inline constexpr wchar_t kCliDirPrefix[]      = L"/dir=";
inline constexpr wchar_t kCliIniPrefix[]      = L"/ini=";
inline constexpr wchar_t kCliLangPrefix[]     = L"/lang=";
inline constexpr wchar_t kCliHelpQ[]          = L"/?";
inline constexpr wchar_t kCliHelp[]           = L"/help";

} // namespace otvdm_const
