#pragma once

#include <string>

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
