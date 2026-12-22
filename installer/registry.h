#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <set>
#include <string>
#include <vector>

struct ScriptEnvContext {
    std::wstring otvdmDir;
    std::wstring appName;
    std::wstring appDir;
    std::wstring sourceDir;
    std::wstring planDir;
};

// Runs a .bat, .cmd, or .ps1 script elevated (inheriting current process token),
// optionally showing a console window or capturing stdout/stderr into |onLog|.
// Returns true if the script launched and exited (check |exitCodeOut|); false on
// missing file, unsupported extension, launch error, or cancellation.
bool RunElevatedScript(const std::wstring& scriptPath,
                       const std::wstring& workingDir,
                       bool showConsole,
                       const ScriptEnvContext& envCtx,
                       const std::atomic<bool>* cancelFlag,
                       DWORD& exitCodeOut,
                       std::wstring& errorOut,
                       std::function<void(const std::wstring&)> onLog = nullptr);

// Resolves a pre-uninstall script from registry path or fallback standard names
// (otvdm-pre-uninstall.{ps1,cmd,bat}) inside |appDir|.
std::wstring FindPreUninstallScript(const std::wstring& regScriptPath, const std::wstring& appDir);

struct UninstallSnapshot {
    std::set<std::wstring> keys32;
    std::set<std::wstring> keys64;
};

struct ExistingInstallInfo {
    bool isInstalled = false;
    std::wstring installDir;
    std::wstring mappedExePath;
    std::wstring version;
    bool hideConsole = true;
    bool hasIni = false;
};

// Detects an existing OTVDM installation from Uninstall\OTVDM and NtVdm64 keys
// across both 32-bit and 64-bit registry views.
ExistingInstallInfo DetectExistingInstallation();

// Registers OTVDM in NtVdm64\0OTVDM (32-bit and 64-bit views) and
// Uninstall\OTVDM. Removes legacy NtVdm64\OTVDM keys if present.
bool InstallRegistryIntegration(const std::wstring& installDir,
                                bool hideConsole,
                                const std::wstring& version,
                                const std::wstring& uninstallerPath,
                                bool associateHlp,
                                std::wstring& errorOut);

// Removes all OTVDM registry entries (NtVdm64\OTVDM, NtVdm64\0OTVDM, and
// Uninstall\OTVDM) from both 32-bit and 64-bit registry views.
bool UninstallRegistryIntegration(std::wstring& errorOut);

// Snapshots HKLM\...\Uninstall subkey names across 32-bit and 64-bit views.
UninstallSnapshot CaptureUninstallSnapshot();

// Wraps UninstallString on any newly added HKLM\...\Uninstall entries (compared
// against |before|) with an elevated PowerShell Start-Process -Verb RunAs
// launcher so legacy 16-bit/32-bit uninstallers prompt for Admin rights and
// clean up any leftover application install directory (excluding |otvdmDir| and
// system roots).
int WrapNewUninstallStringsElevated(const UninstallSnapshot& before,
                                    const std::wstring& otvdmDir = L"",
                                    std::vector<std::wstring>* wrappedNamesOut = nullptr,
                                    const std::wstring& isoCopyDir = L"",
                                    const std::wstring& preUninstallScript = L"",
                                    bool preUninstallShowConsole = false);

// Helpers exposed for unit testing command splitting and elevation wrapping.
void SplitUninstallCommand(const std::wstring& cmd, std::wstring& outExe, std::wstring& outArgs);
bool IsSafeAppInstallDir(const std::wstring& dir, const std::wstring& otvdmDir = L"");
bool Is16BitNeExecutable(const std::wstring& path);
bool ExtractNeIconToIco(const std::wstring& exePath, int iconIndex, const std::wstring& icoOutPath);
int Fix16BitShortcutIcons(const std::wstring& appDir);
std::wstring BuildElevatedUninstallCommand(const std::wstring& rawCmd,
                                           const std::wstring& cleanupDir = L"");

// Executes an elevated app uninstall recorded by WrapNewUninstallStringsElevated
// (argument format: "32:<subkey>" or "64:<subkey>").
int RunWrappedAppUninstall(const std::wstring& spec);

// Represents an uninstallable 16-bit or OTVDM-managed application discovered
// from the Windows Uninstall registry or browsed manually by the user.
struct InstalledAppEntry {
    std::wstring displayName;
    std::wstring displayVersion;
    std::wstring installDir;
    std::wstring isoCopyDir;
    std::wstring uninstallCmd;
    std::wstring regSubkey; // e.g. "32:<subkey>" or "64:<subkey>", empty if browsed
    bool isOtvdmManaged = false;
    bool is16BitUninstaller = false;
    bool requiresConfirm = false;
    std::wstring preUninstallScript;
    bool preUninstallShowConsole = false;
};

// Scans HKLM\...\Uninstall (32-bit and 64-bit views) for OTVDM-managed entries
// and entries whose UninstallString targets a 16-bit NE executable.
std::vector<InstalledAppEntry> DiscoverUninstallableApps(const std::wstring& otvdmDir = L"");

// Runs the application's uninstaller (directly or via OTVDM) and optionally
// cleans up leftover installDir / isoCopyDir and stale Uninstall registry key.
bool PerformAppUninstall(const InstalledAppEntry& entry,
                         const std::wstring& otvdmDir,
                         bool deleteLeftoverDirs,
                         std::wstring& summaryOut,
                         std::wstring& errorOut,
                         std::function<void(const std::wstring&)> onLog = nullptr);
