#include "registry.h"

#include <windows.h>
#include <shlwapi.h>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shlwapi.lib")

namespace {

constexpr const wchar_t* kNtVdm64Base = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\NtVdm64";
constexpr const wchar_t* kNtVdm64New = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\NtVdm64\\0OTVDM";
constexpr const wchar_t* kNtVdm64Old = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\NtVdm64\\OTVDM";
constexpr const wchar_t* kUninstallKey = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OTVDM";

bool IsWow64Or64BitOS() {
    BOOL isWow64 = FALSE;
    if (IsWow64Process(GetCurrentProcess(), &isWow64) && isWow64) {
        return true;
    }
#ifdef _WIN64
    return true;
#else
    return false;
#endif
}

std::wstring ReadRegString(HKEY root, const wchar_t* subkey, const wchar_t* valueName, REGSAM wowFlag) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ | wowFlag, &hKey) != ERROR_SUCCESS) {
        return L"";
    }
    DWORD type = 0;
    DWORD size = 0;
    std::wstring result;
    if (RegQueryValueExW(hKey, valueName, nullptr, &type, nullptr, &size) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && size >= sizeof(wchar_t)) {
        result.resize(size / sizeof(wchar_t));
        if (RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(&result[0]), &size) == ERROR_SUCCESS) {
            while (!result.empty() && result.back() == L'\0') {
                result.pop_back();
            }
        } else {
            result.clear();
        }
    }
    RegCloseKey(hKey);
    return result;
}

bool WriteRegString(HKEY hKey, const wchar_t* name, const std::wstring& value) {
    DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    return RegSetValueExW(hKey, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes) == ERROR_SUCCESS;
}

bool WriteRegDword(HKEY hKey, const wchar_t* name, DWORD value) {
    return RegSetValueExW(hKey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS;
}

std::wstring DirFromPath(const std::wstring& path) {
    if (path.empty()) return L"";
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    return path.substr(0, pos);
}

bool EndsWithInsensitive(const std::wstring& s, const std::wstring& suffix) {
    if (s.size() < suffix.size()) return false;
    return _wcsicmp(s.c_str() + (s.size() - suffix.size()), suffix.c_str()) == 0;
}

std::wstring FormatWin32Error(LONG err) {
    wchar_t buf[512] = {};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, static_cast<DWORD>(err), 0, buf, 512, nullptr);
    std::wstring msg(buf);
    while (!msg.empty() && (msg.back() == L'\r' || msg.back() == L'\n')) {
        msg.pop_back();
    }
    return msg;
}

} // namespace

ExistingInstallInfo DetectExistingInstallation() {
    ExistingInstallInfo info;
    const REGSAM views[] = {KEY_WOW64_64KEY, KEY_WOW64_32KEY};

    // 1. Check NtVdm64\0OTVDM and legacy NtVdm64\OTVDM
    const wchar_t* ntvdmKeys[] = {kNtVdm64New, kNtVdm64Old};
    for (const wchar_t* subkey : ntvdmKeys) {
        for (REGSAM view : views) {
            std::wstring mapped = ReadRegString(HKEY_LOCAL_MACHINE, subkey, L"MappedExeName", view);
            if (!mapped.empty()) {
                info.isInstalled = true;
                info.mappedExePath = mapped;
                info.installDir = DirFromPath(mapped);
                info.hideConsole = !EndsWithInsensitive(mapped, L"\\otvdm.exe");
                break;
            }
        }
        if (info.isInstalled) break;
    }

    // 2. Check Uninstall\OTVDM for version and fallback install location
    for (REGSAM view : views) {
        std::wstring ver = ReadRegString(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayVersion", view);
        std::wstring loc = ReadRegString(HKEY_LOCAL_MACHINE, kUninstallKey, L"InstallLocation", view);
        std::wstring icon = ReadRegString(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayIcon", view);
        if (!ver.empty() || !loc.empty() || !icon.empty()) {
            info.isInstalled = true;
            if (info.version.empty()) info.version = ver;
            if (info.installDir.empty()) {
                if (!loc.empty()) {
                    info.installDir = loc;
                } else if (!icon.empty()) {
                    size_t comma = icon.find(L',');
                    std::wstring exe = (comma == std::wstring::npos) ? icon : icon.substr(0, comma);
                    info.installDir = DirFromPath(exe);
                }
            }
            break;
        }
    }

    if (!info.installDir.empty()) {
        std::wstring iniPath = info.installDir + L"\\otvdm.ini";
        info.hasIni = (GetFileAttributesW(iniPath.c_str()) != INVALID_FILE_ATTRIBUTES);
    }

    return info;
}

bool InstallRegistryIntegration(const std::wstring& installDir,
                                bool hideConsole,
                                const std::wstring& version,
                                const std::wstring& uninstallerPath,
                                std::wstring& errorOut) {
    const std::wstring exeName = hideConsole ? L"otvdmw.exe" : L"otvdm.exe";
    const std::wstring mappedExe = installDir + L"\\" + exeName;
    const std::wstring cmdLine = L" --ntvdm64: \"%m\" --ntvdm64-args: %c";

    const bool has64 = IsWow64Or64BitOS();
    const REGSAM views[] = {KEY_WOW64_32KEY, KEY_WOW64_64KEY};
    const int viewCount = has64 ? 2 : 1;

    // Remove legacy NtVdm64\OTVDM key and write NtVdm64\0OTVDM in both views
    for (int i = 0; i < viewCount; ++i) {
        REGSAM view = has64 ? views[i] : 0;
        RegDeleteTreeW(HKEY_LOCAL_MACHINE, kNtVdm64Old);
        HKEY hBase = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kNtVdm64Base, 0, KEY_WRITE | view, &hBase) == ERROR_SUCCESS) {
            RegDeleteTreeW(hBase, L"OTVDM");
            RegCloseKey(hBase);
        }

        HKEY hKey = nullptr;
        LONG res = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kNtVdm64New, 0, nullptr,
                                   REG_OPTION_NON_VOLATILE, KEY_WRITE | view, nullptr, &hKey, nullptr);
        if (res != ERROR_SUCCESS) {
            errorOut = L"Failed to write NtVdm64 registry key: " + FormatWin32Error(res);
            return false;
        }
        bool ok = WriteRegString(hKey, L"CommandLine", cmdLine) &&
                  WriteRegString(hKey, L"InternalName", L"*") &&
                  WriteRegString(hKey, L"ProductName", L"*") &&
                  WriteRegString(hKey, L"ProductVersion", L"*") &&
                  WriteRegString(hKey, L"MappedExeName", mappedExe);
        RegCloseKey(hKey);
        if (!ok) {
            errorOut = L"Failed to set NtVdm64 registry values.";
            return false;
        }
    }

    // Write Uninstall\OTVDM in native view (64-bit on 64-bit OS, 32-bit on 32-bit OS)
    // and clean up any stale entry in the other view so Apps & Features shows one entry.
    if (has64) {
        HKEY hUninstallParent = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
                          0, KEY_WRITE | KEY_WOW64_32KEY, &hUninstallParent) == ERROR_SUCCESS) {
            RegDeleteTreeW(hUninstallParent, L"OTVDM");
            RegCloseKey(hUninstallParent);
        }
    }

    REGSAM nativeView = has64 ? KEY_WOW64_64KEY : 0;
    HKEY hUninst = nullptr;
    LONG res = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kUninstallKey, 0, nullptr,
                               REG_OPTION_NON_VOLATILE, KEY_WRITE | nativeView, nullptr, &hUninst, nullptr);
    if (res != ERROR_SUCCESS) {
        errorOut = L"Failed to write Uninstall registry key: " + FormatWin32Error(res);
        return false;
    }

    const std::wstring uninstallCmd = L"\"" + uninstallerPath + L"\" /uninstall";
    const std::wstring quietUninstallCmd = L"\"" + uninstallerPath + L"\" /uninstall /silent";
    bool ok = WriteRegString(hUninst, L"DisplayName", L"OTVDM (16-bit Windows Emulator)") &&
              WriteRegString(hUninst, L"DisplayVersion", version) &&
              WriteRegString(hUninst, L"DisplayIcon", mappedExe + L",0") &&
              WriteRegString(hUninst, L"Publisher", L"otvdm") &&
              WriteRegString(hUninst, L"InstallLocation", installDir) &&
              WriteRegString(hUninst, L"UninstallString", uninstallCmd) &&
              WriteRegString(hUninst, L"QuietUninstallString", quietUninstallCmd) &&
              WriteRegDword(hUninst, L"NoModify", 1) &&
              WriteRegDword(hUninst, L"NoRepair", 1);
    RegCloseKey(hUninst);

    if (!ok) {
        errorOut = L"Failed to set Uninstall registry values.";
        return false;
    }
    return true;
}

bool UninstallRegistryIntegration(std::wstring& errorOut) {
    const bool has64 = IsWow64Or64BitOS();
    const REGSAM views[] = {KEY_WOW64_32KEY, KEY_WOW64_64KEY};
    const int viewCount = has64 ? 2 : 1;

    for (int i = 0; i < viewCount; ++i) {
        REGSAM view = has64 ? views[i] : 0;
        HKEY hBase = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kNtVdm64Base, 0, KEY_WRITE | view, &hBase) == ERROR_SUCCESS) {
            RegDeleteTreeW(hBase, L"OTVDM");
            RegDeleteTreeW(hBase, L"0OTVDM");
            RegCloseKey(hBase);
        }

        HKEY hUninst = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
                          0, KEY_WRITE | view, &hUninst) == ERROR_SUCCESS) {
            RegDeleteTreeW(hUninst, L"OTVDM");
            RegCloseKey(hUninst);
        }
    }

    // Verify neither NtVdm64 key remains
    for (int i = 0; i < viewCount; ++i) {
        REGSAM view = has64 ? views[i] : 0;
        HKEY hCheck = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kNtVdm64New, 0, KEY_READ | view, &hCheck) == ERROR_SUCCESS) {
            RegCloseKey(hCheck);
            errorOut = L"Failed to remove NtVdm64\\0OTVDM registry key. Ensure you are running as Administrator.";
            return false;
        }
    }

    return true;
}
