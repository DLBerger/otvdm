#pragma once

#include <set>
#include <string>
#include <vector>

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
                                    std::vector<std::wstring>* wrappedNamesOut = nullptr);

// Helpers exposed for unit testing command splitting and elevation wrapping.
void SplitUninstallCommand(const std::wstring& cmd, std::wstring& outExe, std::wstring& outArgs);
bool IsSafeAppInstallDir(const std::wstring& dir, const std::wstring& otvdmDir = L"");
std::wstring BuildElevatedUninstallCommand(const std::wstring& rawCmd,
                                           const std::wstring& cleanupDir = L"");

// Executes an elevated app uninstall recorded by WrapNewUninstallStringsElevated
// (argument format: "32:<subkey>" or "64:<subkey>").
int RunWrappedAppUninstall(const std::wstring& spec);
