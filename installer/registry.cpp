#include "registry.h"
#include "constants.h"
#include "lang.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <filesystem>
#include <fstream>
#include <map>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

namespace {

constexpr const wchar_t* kNtVdm64Base = otvdm_const::kRegNtVdm64Base;
constexpr const wchar_t* kNtVdm64New = otvdm_const::kRegNtVdm64KeyNew;
constexpr const wchar_t* kNtVdm64Old = otvdm_const::kRegNtVdm64KeyOld;
constexpr const wchar_t* kUninstallKey = otvdm_const::kRegUninstallKey;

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

bool IsPeExecutable(const std::wstring& path) {
    if (path.empty()) return false;
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) return false;
    IMAGE_DOS_HEADER dos = {};
    if (!f.read(reinterpret_cast<char*>(&dos), sizeof(dos))) return false;
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0) return false;
    f.seekg(dos.e_lfanew, std::ios::beg);
    DWORD sig = 0;
    if (!f.read(reinterpret_cast<char*>(&sig), sizeof(sig))) return false;
    return sig == IMAGE_NT_SIGNATURE;
}

std::wstring StripIconPath(const std::wstring& raw) {
    std::wstring s = raw;
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t')) s.pop_back();
    if (!s.empty() && s.front() == L'"') {
        size_t endQ = s.find(L'"', 1);
        if (endQ != std::wstring::npos) return s.substr(1, endQ - 1);
    }
    size_t comma = s.rfind(L',');
    if (comma != std::wstring::npos) {
        std::wstring tail = s.substr(comma + 1);
        bool allDigits = !tail.empty();
        for (wchar_t ch : tail) {
            if (ch != L'-' && (ch < L'0' || ch > L'9')) { allDigits = false; break; }
        }
        if (allDigits) s = s.substr(0, comma);
    }
    return s;
}

bool HasValidPeIcon(const std::wstring& exePath) {
    if (!IsPeExecutable(exePath)) return false;
    return ExtractIconExW(exePath.c_str(), -1, nullptr, nullptr, 0) > 0;
}

bool IsLikelyUninstallerExe(const std::wstring& filenameLower) {
    return filenameLower.rfind(L"unwise", 0) == 0 ||
           filenameLower.rfind(L"uninst", 0) == 0 ||
           filenameLower.rfind(L"setup", 0) == 0;
}

std::wstring FindAppPeIconExe(const std::wstring& dir) {
    if (dir.empty()) return L"";
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return L"";
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::wstring ext = entry.path().extension().wstring();
        for (wchar_t& c : ext) c = static_cast<wchar_t>(towlower(c));
        if (ext != L".exe") continue;
        std::wstring fname = entry.path().filename().wstring();
        for (wchar_t& c : fname) c = static_cast<wchar_t>(towlower(c));
        if (IsLikelyUninstallerExe(fname)) continue;
        std::wstring full = entry.path().wstring();
        if (HasValidPeIcon(full)) return full;
    }
    return L"";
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
        std::wstring iniPath = info.installDir + L"\\" + otvdm_const::kIniFileName;
        info.hasIni = (GetFileAttributesW(iniPath.c_str()) != INVALID_FILE_ATTRIBUTES);
    }

    return info;
}

constexpr const wchar_t* kHlpProgId = otvdm_const::kRegHlpProgId;

DWORD ReadRegDwordKey(HKEY root, const wchar_t* subkey, const wchar_t* valueName, REGSAM wowFlag, DWORD defVal) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ | wowFlag, &hKey) != ERROR_SUCCESS) {
        return defVal;
    }
    DWORD type = 0, val = defVal, size = sizeof(val);
    if (RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(&val), &size) != ERROR_SUCCESS ||
        type != REG_DWORD) {
        val = defVal;
    }
    RegCloseKey(hKey);
    return val;
}

void RestoreHlpFileAssociation(bool has64, bool clearUninstallValues) {
    const REGSAM nativeView = has64 ? KEY_WOW64_64KEY : 0;
    const REGSAM clsView = has64 ? KEY_WOW64_64KEY : 0;
    const DWORD managed = ReadRegDwordKey(HKEY_LOCAL_MACHINE, kUninstallKey, otvdm_const::kRegValHlpAssocManaged, nativeView, 0);

    if (managed == 1) {
        const DWORD prevKeyExisted = ReadRegDwordKey(HKEY_LOCAL_MACHINE, kUninstallKey, otvdm_const::kRegValHlpPrevExisted, nativeView, 0);
        const std::wstring prevProgId = ReadRegString(HKEY_LOCAL_MACHINE, kUninstallKey, otvdm_const::kRegValHlpPrevProgId, nativeView);
        const DWORD prevUserExisted = ReadRegDwordKey(HKEY_LOCAL_MACHINE, kUninstallKey, otvdm_const::kRegValHlpPrevUserExisted, nativeView, 0);
        const std::wstring prevUserProgId = ReadRegString(HKEY_LOCAL_MACHINE, kUninstallKey, otvdm_const::kRegValHlpPrevUserProgId, nativeView);

        HKEY hOpenWith = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegClassesHlpOpenWith, 0,
                          KEY_WRITE | clsView, &hOpenWith) == ERROR_SUCCESS) {
            RegDeleteValueW(hOpenWith, kHlpProgId);
            RegCloseKey(hOpenWith);
        }

        if (prevKeyExisted == 1) {
            HKEY hExt = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegClassesHlp, 0,
                              KEY_WRITE | clsView, &hExt) == ERROR_SUCCESS) {
                if (!prevProgId.empty()) {
                    WriteRegString(hExt, nullptr, prevProgId);
                } else {
                    RegDeleteValueW(hExt, nullptr);
                }
                RegCloseKey(hExt);
            }
        } else {
            HKEY hClasses = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegClassesRoot, 0,
                              KEY_WRITE | clsView, &hClasses) == ERROR_SUCCESS) {
                RegDeleteTreeW(hClasses, otvdm_const::kExtHlp);
                RegCloseKey(hClasses);
            }
        }

        if (prevUserExisted == 1 && !prevUserProgId.empty()) {
            HKEY hUserExt = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, otvdm_const::kRegUserClassesHlp, 0,
                              KEY_WRITE, &hUserExt) == ERROR_SUCCESS) {
                WriteRegString(hUserExt, nullptr, prevUserProgId);
                RegCloseKey(hUserExt);
            }
        }
    }

    HKEY hClasses = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegClassesRoot, 0,
                      KEY_WRITE | clsView, &hClasses) == ERROR_SUCCESS) {
        RegDeleteTreeW(hClasses, kHlpProgId);
        RegDeleteTreeW(hClasses, otvdm_const::kRegHlpAppSubkey);
        RegCloseKey(hClasses);
    }

    if (clearUninstallValues) {
        HKEY hUninst = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kUninstallKey, 0,
                          KEY_WRITE | nativeView, &hUninst) == ERROR_SUCCESS) {
            RegDeleteValueW(hUninst, otvdm_const::kRegValHlpAssocManaged);
            RegDeleteValueW(hUninst, otvdm_const::kRegValHlpPrevExisted);
            RegDeleteValueW(hUninst, otvdm_const::kRegValHlpPrevProgId);
            RegDeleteValueW(hUninst, otvdm_const::kRegValHlpPrevUserExisted);
            RegDeleteValueW(hUninst, otvdm_const::kRegValHlpPrevUserProgId);
            RegCloseKey(hUninst);
        }
    }

    if (managed == 1) {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
}

void InstallHlpFileAssociation(const std::wstring& installDir, bool has64, bool associateHlp) {
    if (!associateHlp) {
        RestoreHlpFileAssociation(has64, true);
        return;
    }

    const REGSAM nativeView = has64 ? KEY_WOW64_64KEY : 0;
    const REGSAM clsView = has64 ? KEY_WOW64_64KEY : 0;
    const DWORD alreadyManaged = ReadRegDwordKey(HKEY_LOCAL_MACHINE, kUninstallKey, otvdm_const::kRegValHlpAssocManaged, nativeView, 0);

    if (alreadyManaged != 1) {
        DWORD prevKeyExisted = 0;
        std::wstring prevProgId;
        HKEY hCheck = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegClassesHlp, 0, KEY_READ | clsView, &hCheck) == ERROR_SUCCESS) {
            prevKeyExisted = 1;
            RegCloseKey(hCheck);
            prevProgId = ReadRegString(HKEY_LOCAL_MACHINE, otvdm_const::kRegClassesHlp, nullptr, clsView);
            if (_wcsicmp(prevProgId.c_str(), kHlpProgId) == 0) {
                prevProgId.clear();
            }
        }

        std::wstring prevUserProgId = ReadRegString(HKEY_CURRENT_USER, otvdm_const::kRegUserClassesHlp, nullptr, 0);
        DWORD prevUserExisted = 0;
        if (!prevUserProgId.empty() && _wcsicmp(prevUserProgId.c_str(), kHlpProgId) != 0) {
            prevUserExisted = 1;
        } else {
            prevUserProgId.clear();
        }

        HKEY hUninst = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kUninstallKey, 0, KEY_WRITE | nativeView, &hUninst) == ERROR_SUCCESS) {
            WriteRegDword(hUninst, otvdm_const::kRegValHlpAssocManaged, 1);
            WriteRegDword(hUninst, otvdm_const::kRegValHlpPrevExisted, prevKeyExisted);
            WriteRegString(hUninst, otvdm_const::kRegValHlpPrevProgId, prevProgId);
            WriteRegDword(hUninst, otvdm_const::kRegValHlpPrevUserExisted, prevUserExisted);
            WriteRegString(hUninst, otvdm_const::kRegValHlpPrevUserProgId, prevUserProgId);
            RegCloseKey(hUninst);
        }
    }

    const std::wstring winhlpExe = (std::filesystem::path(installDir) / otvdm_const::kExeWinHlp).wstring();

    HKEY hProg = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegClassesHlpProgId, 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hProg, nullptr) == ERROR_SUCCESS) {
        WriteRegString(hProg, nullptr, otvdm_const::kRegHlpTypeName);
        WriteRegString(hProg, L"FriendlyTypeName", otvdm_const::kRegHlpTypeName);
        HKEY hDefIcon = nullptr;
        if (RegCreateKeyExW(hProg, L"DefaultIcon", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hDefIcon, nullptr) == ERROR_SUCCESS) {
            WriteRegString(hDefIcon, nullptr, L"\"" + winhlpExe + L"\",0");
            RegCloseKey(hDefIcon);
        }
        HKEY hOpen = nullptr;
        if (RegCreateKeyExW(hProg, L"shell\\open", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hOpen, nullptr) == ERROR_SUCCESS) {
            WriteRegString(hOpen, L"FriendlyAppName", otvdm_const::kRegHlpAppFriendly);
            RegCloseKey(hOpen);
        }
        HKEY hCmd = nullptr;
        if (RegCreateKeyExW(hProg, L"shell\\open\\command", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hCmd, nullptr) == ERROR_SUCCESS) {
            WriteRegString(hCmd, nullptr, L"\"" + winhlpExe + L"\" \"%1\"");
            RegCloseKey(hCmd);
        }
        RegCloseKey(hProg);
    }

    HKEY hApp = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegClassesHlpApp, 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hApp, nullptr) == ERROR_SUCCESS) {
        WriteRegString(hApp, L"FriendlyAppName", otvdm_const::kRegHlpAppFriendly);
        HKEY hSupp = nullptr;
        if (RegCreateKeyExW(hApp, L"SupportedTypes", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hSupp, nullptr) == ERROR_SUCCESS) {
            WriteRegString(hSupp, otvdm_const::kExtHlp, L"");
            RegCloseKey(hSupp);
        }
        HKEY hAppCmd = nullptr;
        if (RegCreateKeyExW(hApp, L"shell\\open\\command", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hAppCmd, nullptr) == ERROR_SUCCESS) {
            WriteRegString(hAppCmd, nullptr, L"\"" + winhlpExe + L"\" \"%1\"");
            RegCloseKey(hAppCmd);
        }
        RegCloseKey(hApp);
    }

    HKEY hExt = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegClassesHlp, 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hExt, nullptr) == ERROR_SUCCESS) {
        WriteRegString(hExt, nullptr, kHlpProgId);
        HKEY hOpenWith = nullptr;
        if (RegCreateKeyExW(hExt, L"OpenWithProgids", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hOpenWith, nullptr) == ERROR_SUCCESS) {
            WriteRegString(hOpenWith, kHlpProgId, L"");
            RegCloseKey(hOpenWith);
        }
        RegCloseKey(hExt);
    }

    std::wstring curUserProgId = ReadRegString(HKEY_CURRENT_USER, otvdm_const::kRegUserClassesHlp, nullptr, 0);
    if (!curUserProgId.empty() && _wcsicmp(curUserProgId.c_str(), kHlpProgId) != 0) {
        HKEY hUserExt = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, otvdm_const::kRegUserClassesHlp, 0, KEY_WRITE, &hUserExt) == ERROR_SUCCESS) {
            WriteRegString(hUserExt, nullptr, kHlpProgId);
            RegCloseKey(hUserExt);
        }
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

bool InstallRegistryIntegration(const std::wstring& installDir,
                                bool hideConsole,
                                const std::wstring& version,
                                const std::wstring& uninstallerPath,
                                bool associateHlp,
                                std::wstring& errorOut) {
    const std::wstring exeName = hideConsole ? otvdm_const::kExeNoConsole : otvdm_const::kExeConsole;
    const std::wstring mappedExe = installDir + L"\\" + exeName;
    const std::wstring cmdLine = otvdm_const::kRegNtVdmCmdLine;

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
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegUninstallParent,
                          0, KEY_WRITE | KEY_WOW64_32KEY, &hUninstallParent) == ERROR_SUCCESS) {
            RegDeleteTreeW(hUninstallParent, otvdm_const::kRegPublisher);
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

    const std::wstring uninstallCmd = L"\"" + uninstallerPath + L"\" " + otvdm_const::kCliUninstall;
    const std::wstring quietUninstallCmd = uninstallCmd + L" " + otvdm_const::kCliSilent;
    bool ok = WriteRegString(hUninst, L"DisplayName", otvdm_const::kRegDisplayName) &&
              WriteRegString(hUninst, L"DisplayVersion", version) &&
              WriteRegString(hUninst, L"DisplayIcon", mappedExe + L",0") &&
              WriteRegString(hUninst, L"Publisher", otvdm_const::kRegPublisher) &&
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

    if (has64) {
        std::filesystem::path overlayDll = std::filesystem::path(installDir) / L"otvdm_overlay.dll";
        std::error_code ec;
        if (std::filesystem::exists(overlayDll, ec)) {
            const wchar_t* kClsid = L"{7E5A9B21-4C3D-4F8A-9B12-16B1707D0002}";
            const wchar_t* kDesc = L"OTVDM 16-bit Executable Icon Overlay";
            const std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + kClsid;
            const std::wstring inprocKey = clsidKey + L"\\InprocServer32";

            HKEY hClsid = nullptr;
            if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, clsidKey.c_str(), 0, nullptr,
                                REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hClsid, nullptr) == ERROR_SUCCESS) {
                WriteRegString(hClsid, nullptr, kDesc);
                RegCloseKey(hClsid);
            }
            HKEY hInproc = nullptr;
            if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, inprocKey.c_str(), 0, nullptr,
                                REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hInproc, nullptr) == ERROR_SUCCESS) {
                WriteRegString(hInproc, nullptr, overlayDll.wstring());
                WriteRegString(hInproc, L"ThreadingModel", L"Apartment");
                RegCloseKey(hInproc);
            }
            HKEY hApproved = nullptr;
            if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,
                                L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved",
                                0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY,
                                nullptr, &hApproved, nullptr) == ERROR_SUCCESS) {
                WriteRegString(hApproved, kClsid, kDesc);
                RegCloseKey(hApproved);
            }
            HKEY hOverlay = nullptr;
            if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,
                                L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\ShellIconOverlayIdentifiers\\   OTVDM16",
                                0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY,
                                nullptr, &hOverlay, nullptr) == ERROR_SUCCESS) {
                WriteRegString(hOverlay, nullptr, kClsid);
                RegCloseKey(hOverlay);
            }
            SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        }
    }

    // Associate .otvdm playback files with otvdm-setup.exe
    {
        std::wstring setupCmdExe = uninstallerPath.empty()
                                       ? (std::filesystem::path(installDir) / otvdm_const::kSetupExeName).wstring()
                                       : uninstallerPath;
        REGSAM clsView = has64 ? KEY_WOW64_64KEY : 0;
        HKEY hExt = nullptr;
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes\\.otvdm", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hExt, nullptr) == ERROR_SUCCESS) {
            WriteRegString(hExt, nullptr, L"otvdm.playback");
            RegCloseKey(hExt);
        }
        HKEY hProg = nullptr;
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes\\otvdm.playback", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hProg, nullptr) == ERROR_SUCCESS) {
            WriteRegString(hProg, nullptr, L"OTVDM Application Installation Plan");
            HKEY hDefIcon = nullptr;
            if (RegCreateKeyExW(hProg, L"DefaultIcon", 0, nullptr,
                                REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hDefIcon, nullptr) == ERROR_SUCCESS) {
                WriteRegString(hDefIcon, nullptr, L"\"" + setupCmdExe + L"\",0");
                RegCloseKey(hDefIcon);
            }
            HKEY hCmd = nullptr;
            if (RegCreateKeyExW(hProg, L"shell\\open\\command", 0, nullptr,
                                REG_OPTION_NON_VOLATILE, KEY_WRITE | clsView, nullptr, &hCmd, nullptr) == ERROR_SUCCESS) {
                WriteRegString(hCmd, nullptr, L"\"" + setupCmdExe + L"\" \"%1\"");
                RegCloseKey(hCmd);
            }
            RegCloseKey(hProg);
        }
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }

    InstallHlpFileAssociation(installDir, has64, associateHlp);
    return true;
}

bool UninstallRegistryIntegration(std::wstring& errorOut) {
    const bool has64 = IsWow64Or64BitOS();
    RestoreHlpFileAssociation(has64, false);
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

    if (has64) {
        const wchar_t* kClsid = L"{7E5A9B21-4C3D-4F8A-9B12-16B1707D0002}";
        HKEY hOverlayParent = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                          L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\ShellIconOverlayIdentifiers",
                          0, KEY_WRITE | KEY_WOW64_64KEY, &hOverlayParent) == ERROR_SUCCESS) {
            RegDeleteTreeW(hOverlayParent, L"   OTVDM16");
            RegCloseKey(hOverlayParent);
        }
        HKEY hClsidParent = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes\\CLSID",
                          0, KEY_WRITE | KEY_WOW64_64KEY, &hClsidParent) == ERROR_SUCCESS) {
            RegDeleteTreeW(hClsidParent, kClsid);
            RegCloseKey(hClsidParent);
        }
        HKEY hApproved = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                          L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved",
                          0, KEY_WRITE | KEY_WOW64_64KEY, &hApproved) == ERROR_SUCCESS) {
            RegDeleteValueW(hApproved, kClsid);
            RegCloseKey(hApproved);
        }
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }

    {
        REGSAM clsView = has64 ? KEY_WOW64_64KEY : 0;
        HKEY hClasses = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes", 0, KEY_WRITE | clsView, &hClasses) == ERROR_SUCCESS) {
            RegDeleteTreeW(hClasses, L".otvdm");
            RegDeleteTreeW(hClasses, L"otvdm.playback");
            RegCloseKey(hClasses);
        }
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }

    return true;
}

namespace {

std::wstring ToLowerWide(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

std::wstring TrimWide(const std::wstring& s) {
    size_t a = 0;
    while (a < s.size() && iswspace(s[a])) ++a;
    size_t b = s.size();
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

bool EndsWithNoCase(const std::wstring& s, const wchar_t* suffix) {
    size_t slen = wcslen(suffix);
    return s.size() >= slen && _wcsicmp(s.c_str() + s.size() - slen, suffix) == 0;
}

bool ContainsNoCase(const std::wstring& haystack, const wchar_t* needle) {
    return !ToLowerWide(haystack).empty() &&
           ToLowerWide(haystack).find(ToLowerWide(needle)) != std::wstring::npos;
}

std::wstring PsSingleQuote(const std::wstring& s) {
    std::wstring out = L"'";
    for (wchar_t c : s) {
        if (c == L'\'') out += L"''";
        else out += c;
    }
    out += L"'";
    return out;
}

std::wstring Base64EncodeUtf16Le(const std::wstring& text) {
    static const wchar_t kB64[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
    size_t len = text.size() * sizeof(wchar_t);
    std::wstring out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        unsigned int b0 = bytes[i];
        unsigned int b1 = (i + 1 < len) ? bytes[i + 1] : 0;
        unsigned int b2 = (i + 2 < len) ? bytes[i + 2] : 0;
        unsigned int triple = (b0 << 16) | (b1 << 8) | b2;
        out += kB64[(triple >> 18) & 0x3F];
        out += kB64[(triple >> 12) & 0x3F];
        out += (i + 1 < len) ? kB64[(triple >> 6) & 0x3F] : L'=';
        out += (i + 2 < len) ? kB64[triple & 0x3F] : L'=';
    }
    return out;
}

std::set<std::wstring> EnumerateUninstallKeys(REGSAM wowFlag) {
    std::set<std::wstring> keys;
    HKEY hParent = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegUninstallParent,
                      0, KEY_READ | wowFlag, &hParent) != ERROR_SUCCESS) {
        return keys;
    }
    wchar_t name[256] = {};
    for (DWORD idx = 0;; ++idx) {
        DWORD nameLen = _countof(name);
        if (RegEnumKeyExW(hParent, idx, name, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        keys.insert(ToLowerWide(name));
    }
    RegCloseKey(hParent);
    return keys;
}

DWORD ReadRegDword(HKEY hKey, const wchar_t* valueName, DWORD defVal) {
    DWORD type = 0;
    DWORD val = defVal;
    DWORD size = sizeof(val);
    if (RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(&val), &size) == ERROR_SUCCESS &&
        type == REG_DWORD) {
        return val;
    }
    return defVal;
}

} // namespace

void SplitUninstallCommand(const std::wstring& cmd, std::wstring& outExe, std::wstring& outArgs) {
    outExe.clear();
    outArgs.clear();
    std::wstring t = TrimWide(cmd);
    if (t.empty()) return;

    if (t.front() == L'"') {
        size_t close = t.find(L'"', 1);
        if (close != std::wstring::npos) {
            outExe = t.substr(1, close - 1);
            outArgs = TrimWide(t.substr(close + 1));
            return;
        }
    }

    if (GetFileAttributesW(t.c_str()) != INVALID_FILE_ATTRIBUTES) {
        outExe = t;
        return;
    }

    for (size_t pos = 0; pos < t.size(); ++pos) {
        if (t[pos] == L' ' || t[pos] == L'\t') {
            std::wstring cand = t.substr(0, pos);
            if (EndsWithNoCase(cand, L".exe") || EndsWithNoCase(cand, L".bat") ||
                EndsWithNoCase(cand, L".cmd") || GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) {
                outExe = cand;
                outArgs = TrimWide(t.substr(pos + 1));
                return;
            }
        }
    }

    size_t firstWs = t.find_first_of(L" \t");
    if (firstWs == std::wstring::npos) {
        outExe = t;
    } else {
        outExe = t.substr(0, firstWs);
        outArgs = TrimWide(t.substr(firstWs + 1));
    }
}

bool IsSafeAppInstallDir(const std::wstring& dir, const std::wstring& otvdmDir) {
    std::wstring t = TrimWide(dir);
    while (t.size() > 3 && (t.back() == L'\\' || t.back() == L'/')) t.pop_back();
    if (t.size() < 4) return false;
    if (t[1] != L':' || (t[2] != L'\\' && t[2] != L'/')) return false;
    if (t.size() == 3) return false; // drive root

    std::wstring low = ToLowerWide(t);
    for (wchar_t& c : low) if (c == L'/') c = L'\\';

    auto normEnv = [](const wchar_t* envName) -> std::wstring {
        wchar_t buf[MAX_PATH] = {};
        DWORD n = GetEnvironmentVariableW(envName, buf, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) return L"";
        std::wstring s = ToLowerWide(buf);
        while (s.size() > 3 && s.back() == L'\\') s.pop_back();
        return s;
    };

    const wchar_t* protectedEnvs[] = {
        L"SystemRoot", L"windir", L"ProgramFiles", L"ProgramFiles(x86)",
        L"ProgramW6432", L"CommonProgramFiles", L"CommonProgramFiles(x86)",
        L"ProgramData", L"USERPROFILE", L"LOCALAPPDATA", L"APPDATA", L"TEMP", L"TMP"
    };
    for (const wchar_t* env : protectedEnvs) {
        std::wstring p = normEnv(env);
        if (!p.empty() && low == p) return false;
    }

    std::wstring sysRoot = normEnv(L"SystemRoot");
    if (!sysRoot.empty() && low.rfind(sysRoot + L"\\", 0) == 0) return false;

    std::wstring sysDrive = normEnv(L"SystemDrive");
    if (!sysDrive.empty() && low == (sysDrive + L"\\users")) return false;

    const KNOWNFOLDERID* protectedKnownFolders[] = {
        &FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads,
        &FOLDERID_Pictures, &FOLDERID_Music, &FOLDERID_Videos,
        &FOLDERID_Public, &FOLDERID_PublicDesktop, &FOLDERID_PublicDocuments,
        &FOLDERID_PublicDownloads
    };
    for (const KNOWNFOLDERID* kf : protectedKnownFolders) {
        PWSTR kfPath = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*kf, 0, nullptr, &kfPath)) && kfPath) {
            std::wstring s = ToLowerWide(kfPath);
            CoTaskMemFree(kfPath);
            for (wchar_t& c : s) if (c == L'/') c = L'\\';
            while (s.size() > 3 && s.back() == L'\\') s.pop_back();
            if (!s.empty() && low == s) return false;
        }
    }

    if (!otvdmDir.empty()) {
        std::wstring od = ToLowerWide(TrimWide(otvdmDir));
        for (wchar_t& c : od) if (c == L'/') c = L'\\';
        while (od.size() > 3 && od.back() == L'\\') od.pop_back();
        if (!od.empty() && low == od) return false;
    }

    return true;
}

bool Is16BitNeExecutable(const std::wstring& path) {
    if (path.empty()) return false;
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) return false;
    IMAGE_DOS_HEADER dos = {};
    if (!f.read(reinterpret_cast<char*>(&dos), sizeof(dos))) return false;
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER))) return false;
    f.seekg(dos.e_lfanew, std::ios::beg);
    DWORD sig = 0;
    if (!f.read(reinterpret_cast<char*>(&sig), sizeof(sig))) return false;
    if (sig == IMAGE_NT_SIGNATURE) return false;
    return (sig & 0xFFFFu) == IMAGE_OS2_SIGNATURE;
}

bool ExtractNeIconToIco(const std::wstring& exePath, int iconIndex, const std::wstring& icoOutPath) {
    if (exePath.empty() || icoOutPath.empty()) return false;
    std::ifstream f(exePath.c_str(), std::ios::binary);
    if (!f) return false;

    IMAGE_DOS_HEADER dos = {};
    if (!f.read(reinterpret_cast<char*>(&dos), sizeof(dos))) return false;
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER))) return false;

    f.seekg(dos.e_lfanew, std::ios::beg);
    IMAGE_OS2_HEADER ne = {};
    if (!f.read(reinterpret_cast<char*>(&ne), sizeof(ne))) return false;
    if (ne.ne_magic != IMAGE_OS2_SIGNATURE || ne.ne_rsrctab == 0) return false;

    const std::streamoff rsrcBase = static_cast<std::streamoff>(dos.e_lfanew) + ne.ne_rsrctab;
    f.seekg(rsrcBase, std::ios::beg);
    WORD alignShift = 0;
    if (!f.read(reinterpret_cast<char*>(&alignShift), sizeof(alignShift))) return false;
    if (alignShift > 16) return false;

    struct NeResEntry {
        WORD id = 0;
        DWORD offset = 0;
        DWORD length = 0;
    };
    std::vector<NeResEntry> groupIcons;
    std::vector<NeResEntry> iconImages;

    while (f) {
        WORD typeId = 0;
        if (!f.read(reinterpret_cast<char*>(&typeId), sizeof(typeId)) || typeId == 0) break;
        WORD count = 0;
        DWORD reserved = 0;
        if (!f.read(reinterpret_cast<char*>(&count), sizeof(count))) break;
        if (!f.read(reinterpret_cast<char*>(&reserved), sizeof(reserved))) break;
        for (WORD i = 0; i < count; ++i) {
            WORD rnOffset = 0, rnLength = 0, rnFlags = 0, rnId = 0, rnHandle = 0, rnUsage = 0;
            if (!f.read(reinterpret_cast<char*>(&rnOffset), 2) ||
                !f.read(reinterpret_cast<char*>(&rnLength), 2) ||
                !f.read(reinterpret_cast<char*>(&rnFlags), 2) ||
                !f.read(reinterpret_cast<char*>(&rnId), 2) ||
                !f.read(reinterpret_cast<char*>(&rnHandle), 2) ||
                !f.read(reinterpret_cast<char*>(&rnUsage), 2)) {
                return false;
            }
            NeResEntry entry;
            entry.id = rnId;
            entry.offset = static_cast<DWORD>(rnOffset) << alignShift;
            entry.length = static_cast<DWORD>(rnLength) << alignShift;
            if (typeId == (0x8000u | 14u)) {
                groupIcons.push_back(entry);
            } else if (typeId == (0x8000u | 3u)) {
                iconImages.push_back(entry);
            }
        }
    }

    if (groupIcons.empty() || iconImages.empty()) return false;

    const NeResEntry* chosenGroup = nullptr;
    if (iconIndex < 0) {
        WORD targetId = static_cast<WORD>(0x8000u | static_cast<WORD>(-iconIndex));
        for (const auto& g : groupIcons) {
            if (g.id == targetId || g.id == static_cast<WORD>(-iconIndex)) {
                chosenGroup = &g;
                break;
            }
        }
    } else if (static_cast<size_t>(iconIndex) < groupIcons.size()) {
        chosenGroup = &groupIcons[iconIndex];
    }
    if (!chosenGroup) chosenGroup = &groupIcons[0];

    std::vector<BYTE> grpData(chosenGroup->length);
    f.clear();
    f.seekg(chosenGroup->offset, std::ios::beg);
    if (!f.read(reinterpret_cast<char*>(grpData.data()), grpData.size())) return false;
    if (grpData.size() < 6) return false;

    WORD idReserved = *reinterpret_cast<const WORD*>(&grpData[0]);
    WORD idType = *reinterpret_cast<const WORD*>(&grpData[2]);
    WORD idCount = *reinterpret_cast<const WORD*>(&grpData[4]);
    if (idReserved != 0 || idType != 1 || idCount == 0) return false;
    if (grpData.size() < 6u + static_cast<size_t>(idCount) * 14u) return false;

#pragma pack(push, 1)
    struct GrpIconDirEntry {
        BYTE bWidth;
        BYTE bHeight;
        BYTE bColorCount;
        BYTE bReserved;
        WORD wPlanes;
        WORD wBitCount;
        DWORD dwBytesInRes;
        WORD nID;
    };
    struct IcoDirHeader {
        WORD idReserved;
        WORD idType;
        WORD idCount;
    };
    struct IcoDirEntry {
        BYTE bWidth;
        BYTE bHeight;
        BYTE bColorCount;
        BYTE bReserved;
        WORD wPlanes;
        WORD wBitCount;
        DWORD dwBytesInRes;
        DWORD dwImageOffset;
    };
#pragma pack(pop)

    struct ExtractedImage {
        IcoDirEntry dirEntry;
        std::vector<BYTE> bytes;
    };
    std::vector<ExtractedImage> images;
    for (WORD i = 0; i < idCount; ++i) {
        const auto* ge = reinterpret_cast<const GrpIconDirEntry*>(&grpData[6 + i * 14]);
        WORD matchId1 = static_cast<WORD>(0x8000u | ge->nID);
        const NeResEntry* imgRes = nullptr;
        for (const auto& img : iconImages) {
            if (img.id == matchId1 || img.id == ge->nID) {
                imgRes = &img;
                break;
            }
        }
        if (!imgRes || imgRes->length == 0) continue;
        DWORD readLen = (ge->dwBytesInRes > 0 && ge->dwBytesInRes <= imgRes->length)
                            ? ge->dwBytesInRes
                            : imgRes->length;
        std::vector<BYTE> imgBytes(readLen);
        f.clear();
        f.seekg(imgRes->offset, std::ios::beg);
        if (!f.read(reinterpret_cast<char*>(imgBytes.data()), readLen)) continue;

        ExtractedImage outImg;
        outImg.dirEntry.bWidth = ge->bWidth;
        outImg.dirEntry.bHeight = ge->bHeight;
        outImg.dirEntry.bColorCount = ge->bColorCount;
        outImg.dirEntry.bReserved = 0;
        outImg.dirEntry.wPlanes = ge->wPlanes;
        outImg.dirEntry.wBitCount = ge->wBitCount;
        outImg.dirEntry.dwBytesInRes = readLen;
        outImg.dirEntry.dwImageOffset = 0;
        outImg.bytes = std::move(imgBytes);
        images.push_back(std::move(outImg));
    }

    if (images.empty()) return false;

    std::ofstream out(icoOutPath.c_str(), std::ios::binary | std::ios::trunc);
    if (!out) return false;

    IcoDirHeader hdr = {0, 1, static_cast<WORD>(images.size())};
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    DWORD runningOffset = sizeof(IcoDirHeader) + static_cast<DWORD>(images.size()) * sizeof(IcoDirEntry);
    for (auto& img : images) {
        img.dirEntry.dwImageOffset = runningOffset;
        out.write(reinterpret_cast<const char*>(&img.dirEntry), sizeof(IcoDirEntry));
        runningOffset += img.dirEntry.dwBytesInRes;
    }
    for (const auto& img : images) {
        out.write(reinterpret_cast<const char*>(img.bytes.data()), img.bytes.size());
    }
    return out.good();
}

int Fix16BitShortcutIcons(const std::wstring& appDir) {
    std::wstring normAppDir = TrimWide(appDir);
    while (normAppDir.size() > 3 && (normAppDir.back() == L'\\' || normAppDir.back() == L'/')) {
        normAppDir.pop_back();
    }
    bool matchAll = normAppDir.empty();
    std::wstring normAppLow = ToLowerWide(normAppDir);
    for (wchar_t& c : normAppLow) if (c == L'/') c = L'\\';
    std::wstring normAppPrefix = normAppLow + L"\\";

    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool needUninit = SUCCEEDED(hrInit);

    std::vector<std::wstring> roots;
    const KNOWNFOLDERID* kfIds[] = {
        &FOLDERID_Programs, &FOLDERID_CommonPrograms,
        &FOLDERID_Desktop, &FOLDERID_PublicDesktop,
        &FOLDERID_StartMenu, &FOLDERID_CommonStartMenu
    };
    for (const KNOWNFOLDERID* kf : kfIds) {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*kf, 0, nullptr, &p)) && p) {
            roots.emplace_back(p);
            CoTaskMemFree(p);
        }
    }
    wchar_t appData[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH) > 0) {
        roots.push_back(std::wstring(appData) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar");
    }

    auto collectLnks = [](auto& self, const std::wstring& dir,
                        std::set<std::wstring>& seen, std::vector<std::wstring>& out) -> void {
        WIN32_FIND_DATAW fd = {};
        std::wstring pattern = dir + L"\\*";
        HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) return;
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring full = dir + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                    self(self, full, seen, out);
                }
            } else {
                std::wstring ext = ToLowerWide(std::filesystem::path(fd.cFileName).extension().wstring());
                if (ext == L".lnk" && seen.insert(ToLowerWide(full)).second) {
                    out.push_back(std::move(full));
                }
            }
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    };

    int fixedCount = 0;
    std::set<std::wstring> seenLnks;
    std::vector<std::wstring> lnkFiles;
    for (const auto& root : roots) {
        std::wstring cleanRoot = root;
        while (cleanRoot.size() > 3 && (cleanRoot.back() == L'\\' || cleanRoot.back() == L'/')) {
            cleanRoot.pop_back();
        }
        collectLnks(collectLnks, cleanRoot, seenLnks, lnkFiles);
    }

    for (const auto& lnkPath : lnkFiles) {
        std::error_code ec;
        IShellLinkW* sl = nullptr;
        IPersistFile* pf = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_IShellLinkW, reinterpret_cast<void**>(&sl))) || !sl) {
            continue;
        }
        if (FAILED(sl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&pf))) || !pf) {
            sl->Release();
            continue;
        }
        if (SUCCEEDED(pf->Load(lnkPath.c_str(), STGM_READWRITE))) {
            wchar_t targetBuf[MAX_PATH] = {};
            wchar_t iconBuf[MAX_PATH] = {};
            int iconIdx = 0;
            sl->GetPath(targetBuf, MAX_PATH, nullptr, SLGP_RAWPATH);
            if (!targetBuf[0]) sl->GetPath(targetBuf, MAX_PATH, nullptr, 0);
            sl->GetIconLocation(iconBuf, MAX_PATH, &iconIdx);

            auto expandEnv = [](const wchar_t* s) -> std::wstring {
                if (!s || !*s) return L"";
                wchar_t out[MAX_PATH] = {};
                DWORD n = ExpandEnvironmentStringsW(s, out, MAX_PATH);
                return (n > 0 && n < MAX_PATH) ? std::wstring(out) : std::wstring(s);
            };
            std::wstring target = expandEnv(targetBuf);
            std::wstring iconSrc = expandEnv(iconBuf);
            std::wstring exeForIcon = iconSrc.empty() ? target : iconSrc;

            std::wstring targetLow = ToLowerWide(target);
            std::wstring iconSrcLow = ToLowerWide(exeForIcon);
            bool underAppDir = matchAll ||
                               (targetLow == normAppLow || targetLow.rfind(normAppPrefix, 0) == 0 ||
                                iconSrcLow == normAppLow || iconSrcLow.rfind(normAppPrefix, 0) == 0);

            if (underAppDir && Is16BitNeExecutable(exeForIcon)) {
                std::filesystem::path ep(exeForIcon);
                std::wstring icoName = ep.stem().wstring();
                if (iconIdx != 0) {
                    icoName += L"_" + std::to_wstring(iconIdx);
                }
                icoName += L".ico";
                std::wstring icoPath = (ep.parent_path() / icoName).wstring();
                if (std::filesystem::exists(icoPath, ec) || ExtractNeIconToIco(exeForIcon, iconIdx, icoPath)) {
                    if (SUCCEEDED(sl->SetIconLocation(icoPath.c_str(), 0)) &&
                        SUCCEEDED(pf->Save(lnkPath.c_str(), TRUE))) {
                        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, lnkPath.c_str(), nullptr);
                        ++fixedCount;
                    }
                }
            }
        }
        pf->Release();
        sl->Release();
    }

    if (fixedCount > 0) {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }

    if (needUninit) CoUninitialize();
    return fixedCount;
}

std::wstring BuildElevatedUninstallCommand(const std::wstring& rawCmd,
                                           const std::wstring& cleanupDir) {
    std::wstring trimmed = TrimWide(rawCmd);
    if (trimmed.empty()) return trimmed;
    if (ContainsNoCase(trimmed, L"-EncodedCommand") ||
        ContainsNoCase(trimmed, L"-Verb RunAs") ||
        ContainsNoCase(trimmed, L"msiexec")) {
        return trimmed;
    }

    std::wstring exe, args;
    SplitUninstallCommand(trimmed, exe, args);
    if (exe.empty()) return trimmed;

    wchar_t winDir[MAX_PATH] = {};
    std::wstring psExe = L"powershell.exe";
    if (GetWindowsDirectoryW(winDir, MAX_PATH) > 0) {
        psExe = std::wstring(winDir) + L"\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";
    }

    std::wstring runStep = L"Start-Process -FilePath " + PsSingleQuote(exe);
    if (!args.empty()) {
        runStep += L" -ArgumentList " + PsSingleQuote(args);
    }
    size_t slash = exe.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        runStep += L" -WorkingDirectory " + PsSingleQuote(exe.substr(0, slash));
    }

    if (cleanupDir.empty()) {
        std::wstring script = runStep + L" -Verb RunAs -Wait";
        return L"\"" + psExe + L"\" -NoProfile -WindowStyle Hidden -EncodedCommand " + Base64EncodeUtf16Le(script);
    }

    // Run an elevated inner PowerShell script that executes the uninstaller, waits,
    // and then removes any leftover files/copied ISO contents in cleanupDir.
    std::wstring innerScript = runStep + L" -Wait; "
        L"if (Test-Path -LiteralPath " + PsSingleQuote(cleanupDir) + L") { "
        L"Remove-Item -LiteralPath " + PsSingleQuote(cleanupDir) + L" -Recurse -Force -ErrorAction SilentlyContinue }";
    std::wstring innerArgs = L"-NoProfile -WindowStyle Hidden -EncodedCommand " + Base64EncodeUtf16Le(innerScript);
    std::wstring outerScript = L"Start-Process -FilePath " + PsSingleQuote(psExe) +
                               L" -ArgumentList " + PsSingleQuote(innerArgs) +
                               L" -Verb RunAs -Wait";
    return L"\"" + psExe + L"\" -NoProfile -WindowStyle Hidden -EncodedCommand " + Base64EncodeUtf16Le(outerScript);
}

UninstallSnapshot CaptureUninstallSnapshot() {
    UninstallSnapshot snap;
    const bool has64 = IsWow64Or64BitOS();
    snap.keys32 = EnumerateUninstallKeys(has64 ? KEY_WOW64_32KEY : 0);
    if (has64) {
        snap.keys64 = EnumerateUninstallKeys(KEY_WOW64_64KEY);
    }
    return snap;
}

int WrapNewUninstallStringsElevated(const UninstallSnapshot& before,
                                    const std::wstring& otvdmDir,
                                    std::vector<std::wstring>* wrappedNamesOut,
                                    const std::wstring& isoCopyDir,
                                    const std::wstring& preUninstallScript,
                                    bool preUninstallShowConsole) {
    int wrapped = 0;
    const bool has64 = IsWow64Or64BitOS();
    struct ViewPass {
        REGSAM flag;
        const std::set<std::wstring>* prev;
    };
    ViewPass passes[2] = {
        {has64 ? static_cast<REGSAM>(KEY_WOW64_32KEY) : static_cast<REGSAM>(0), &before.keys32},
        {KEY_WOW64_64KEY, &before.keys64}
    };
    int nPasses = has64 ? 2 : 1;

    for (int p = 0; p < nPasses; ++p) {
        std::set<std::wstring> current = EnumerateUninstallKeys(passes[p].flag);
        for (const auto& subLower : current) {
            if (subLower == L"otvdm") continue;
            if (passes[p].prev->count(subLower) != 0) continue;

            std::wstring fullKey = std::wstring(otvdm_const::kRegUninstallParent) + L"\\" + subLower;
            HKEY hKey = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, fullKey.c_str(), 0,
                              KEY_READ | KEY_WRITE | passes[p].flag, &hKey) != ERROR_SUCCESS) {
                continue;
            }
            if (ReadRegDword(hKey, L"WindowsInstaller", 0) == 1) {
                RegCloseKey(hKey);
                continue;
            }

            std::wstring uninst = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"UninstallString", passes[p].flag);
            std::wstring installLoc = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"InstallLocation", passes[p].flag);
            std::wstring cleanupDir;
            if (!installLoc.empty() && IsSafeAppInstallDir(installLoc, otvdmDir)) {
                cleanupDir = installLoc;
            } else if (!uninst.empty()) {
                std::wstring uExe, uArgs;
                SplitUninstallCommand(uninst, uExe, uArgs);
                size_t sl = uExe.find_last_of(L"\\/");
                if (sl != std::wstring::npos && sl > 0) {
                    std::wstring parentDir = uExe.substr(0, sl);
                    if (IsSafeAppInstallDir(parentDir, otvdmDir)) {
                        cleanupDir = parentDir;
                    }
                }
            }

            std::wstring setupExePath;
            if (!otvdmDir.empty()) {
                std::filesystem::path candidate = std::filesystem::path(otvdmDir) / otvdm_const::kSetupExeName;
                std::error_code ec;
                if (std::filesystem::exists(candidate, ec)) {
                    setupExePath = candidate.wstring();
                }
            }

            bool modified = false;
            if (!setupExePath.empty() && !uninst.empty() &&
                !ContainsNoCase(uninst, L"/uninstall-app=") &&
                !ContainsNoCase(uninst, L"-EncodedCommand") &&
                !ContainsNoCase(uninst, L"msiexec")) {
                std::wstring viewPrefix = (passes[p].flag == KEY_WOW64_64KEY) ? L"64:" : L"32:";
                std::wstring nativeUninst = L"\"" + setupExePath + L"\" /uninstall-app=" + viewPrefix + subLower;
                WriteRegString(hKey, L"OtvdmOrigUninstall", uninst);
                if (!cleanupDir.empty()) {
                    WriteRegString(hKey, L"OtvdmCleanupDir", cleanupDir);
                }
                if (!isoCopyDir.empty() && IsSafeAppInstallDir(isoCopyDir, otvdmDir)) {
                    WriteRegString(hKey, L"OtvdmIsoCopyDir", isoCopyDir);
                }
                if (!preUninstallScript.empty()) {
                    WriteRegString(hKey, otvdm_const::kRegValPreUninstallScript, preUninstallScript);
                    WriteRegDword(hKey, otvdm_const::kRegValPreUninstallShowConsole, preUninstallShowConsole ? 1 : 0);
                }
                if (WriteRegString(hKey, L"UninstallString", nativeUninst)) {
                    modified = true;
                }
            } else {
                if (!preUninstallScript.empty()) {
                    WriteRegString(hKey, otvdm_const::kRegValPreUninstallScript, preUninstallScript);
                    WriteRegDword(hKey, otvdm_const::kRegValPreUninstallShowConsole, preUninstallShowConsole ? 1 : 0);
                    modified = true;
                }
                std::wstring wrappedCmd = BuildElevatedUninstallCommand(uninst, cleanupDir);
                if (!uninst.empty() && wrappedCmd != uninst) {
                    if (WriteRegString(hKey, L"UninstallString", wrappedCmd)) {
                        modified = true;
                    }
                }
            }
            std::wstring quietUninst = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"QuietUninstallString", passes[p].flag);
            std::wstring wrappedQuiet = BuildElevatedUninstallCommand(quietUninst, cleanupDir);
            if (!quietUninst.empty() && wrappedQuiet != quietUninst) {
                if (WriteRegString(hKey, L"QuietUninstallString", wrappedQuiet)) {
                    modified = true;
                }
            }

            std::wstring dispIcon = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"DisplayIcon", passes[p].flag);
            if (dispIcon.empty() || !HasValidPeIcon(StripIconPath(dispIcon))) {
                std::wstring iconTarget = FindAppPeIconExe(cleanupDir);
                if (iconTarget.empty() && !otvdmDir.empty()) {
                    std::error_code ec;
                    std::filesystem::path setupCand = std::filesystem::path(otvdmDir) / otvdm_const::kSetupExeName;
                    if (std::filesystem::exists(setupCand, ec)) iconTarget = setupCand.wstring();
                }
                if (!iconTarget.empty()) {
                    if (WriteRegString(hKey, L"DisplayIcon", iconTarget + L",0")) {
                        modified = true;
                    }
                }
            }

            if (modified) {
                ++wrapped;
                if (wrappedNamesOut) {
                    std::wstring disp = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"DisplayName", passes[p].flag);
                    wrappedNamesOut->push_back(disp.empty() ? subLower : disp);
                }
            }
            RegCloseKey(hKey);
        }
    }
    return wrapped;
}

int RunWrappedAppUninstall(const std::wstring& spec) {
    if (spec.size() < 4) return 1;
    REGSAM viewFlag = 0;
    std::wstring subkey = spec;
    if (spec.rfind(L"64:", 0) == 0) {
        viewFlag = KEY_WOW64_64KEY;
        subkey = spec.substr(3);
    } else if (spec.rfind(L"32:", 0) == 0) {
        viewFlag = IsWow64Or64BitOS() ? KEY_WOW64_32KEY : 0;
        subkey = spec.substr(3);
    }

    std::wstring fullKey = std::wstring(otvdm_const::kRegUninstallParent) + L"\\" + subkey;
    std::wstring origCmd = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"OtvdmOrigUninstall", viewFlag);
    std::wstring cleanupDir = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"OtvdmCleanupDir", viewFlag);
    std::wstring isoCopyDir = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"OtvdmIsoCopyDir", viewFlag);
    std::wstring regPreUninst = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), otvdm_const::kRegValPreUninstallScript, viewFlag);
    bool preUninstShowConsole = (ReadRegDwordKey(HKEY_LOCAL_MACHINE, fullKey.c_str(), otvdm_const::kRegValPreUninstallShowConsole, viewFlag, 0) != 0);
    std::wstring dispName = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"DisplayName", viewFlag);
    if (origCmd.empty()) {
        return 1;
    }

    std::wstring exe, args;
    SplitUninstallCommand(origCmd, exe, args);
    std::wstring cmdLine = origCmd;
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    std::wstring workDir = cleanupDir;
    if (workDir.empty()) {
        size_t sl = exe.find_last_of(L"\\/");
        if (sl != std::wstring::npos && sl > 0) workDir = exe.substr(0, sl);
    }

    wchar_t selfPath[MAX_PATH] = {};
    std::wstring selfDir;
    if (GetModuleFileNameW(nullptr, selfPath, MAX_PATH) > 0) {
        selfDir = std::filesystem::path(selfPath).parent_path().wstring();
    }

    std::wstring preScript = FindPreUninstallScript(regPreUninst, workDir);
    if (!preScript.empty()) {
        ScriptEnvContext envCtx;
        envCtx.otvdmDir = selfDir;
        envCtx.appName = dispName.empty() ? subkey : dispName;
        envCtx.appDir = workDir;
        DWORD scriptExit = 0;
        std::wstring scriptErr;
        RunElevatedScript(preScript, workDir, preUninstShowConsole, envCtx, nullptr, scriptExit, scriptErr);
    }

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        workDir.empty() ? nullptr : workDir.c_str(), &si, &pi)) {
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (!cleanupDir.empty() && IsSafeAppInstallDir(cleanupDir, selfDir)) {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(cleanupDir), ec);
    }
    if (!isoCopyDir.empty() && IsSafeAppInstallDir(isoCopyDir, selfDir)) {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(isoCopyDir), ec);
    }
    return static_cast<int>(exitCode);
}

std::vector<InstalledAppEntry> DiscoverUninstallableApps(const std::wstring& otvdmDir) {
    std::vector<InstalledAppEntry> result;
    const bool has64 = IsWow64Or64BitOS();
    const REGSAM flags[2] = {has64 ? KEY_WOW64_32KEY : static_cast<REGSAM>(0), KEY_WOW64_64KEY};
    const int nPasses = has64 ? 2 : 1;
    std::set<std::wstring> seenKeys;

    for (int p = 0; p < nPasses; ++p) {
        std::set<std::wstring> subkeys = EnumerateUninstallKeys(flags[p]);
        for (const auto& subLower : subkeys) {
            if (subLower == L"otvdm") continue;
            std::wstring fullKey = std::wstring(otvdm_const::kRegUninstallParent) + L"\\" + subLower;
            HKEY hAppKey = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, fullKey.c_str(), 0, KEY_READ | flags[p], &hAppKey) == ERROR_SUCCESS) {
                DWORD isMsi = ReadRegDword(hAppKey, L"WindowsInstaller", 0);
                RegCloseKey(hAppKey);
                if (isMsi == 1) continue;
            }
            std::wstring uninst = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"UninstallString", flags[p]);
            std::wstring origUninst = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"OtvdmOrigUninstall", flags[p]);
            bool isManaged = !origUninst.empty() || ContainsNoCase(uninst, L"/uninstall-app=");
            std::wstring cmdToInspect = origUninst.empty() ? uninst : origUninst;
            std::wstring exe, args;
            SplitUninstallCommand(cmdToInspect, exe, args);
            bool is16 = !exe.empty() && Is16BitNeExecutable(exe);

            if (!isManaged && !is16) continue;

            std::wstring prefix = (flags[p] == KEY_WOW64_64KEY) ? L"64:" : L"32:";
            std::wstring spec = prefix + subLower;
            if (!seenKeys.insert(spec).second) continue;

            InstalledAppEntry entry;
            entry.displayName = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"DisplayName", flags[p]);
            if (entry.displayName.empty()) entry.displayName = subLower;
            entry.displayVersion = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"DisplayVersion", flags[p]);
            entry.installDir = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"OtvdmCleanupDir", flags[p]);
            if (entry.installDir.empty()) {
                entry.installDir = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"InstallLocation", flags[p]);
            }
            if (entry.installDir.empty() && !exe.empty()) {
                std::wstring parent = std::filesystem::path(exe).parent_path().wstring();
                if (IsSafeAppInstallDir(parent, otvdmDir)) entry.installDir = parent;
            }
            entry.isoCopyDir = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"OtvdmIsoCopyDir", flags[p]);
            std::wstring regPreUninst = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), otvdm_const::kRegValPreUninstallScript, flags[p]);
            entry.preUninstallShowConsole = (ReadRegDwordKey(HKEY_LOCAL_MACHINE, fullKey.c_str(), otvdm_const::kRegValPreUninstallShowConsole, flags[p], 0) != 0);
            entry.preUninstallScript = FindPreUninstallScript(regPreUninst, entry.installDir);
            entry.uninstallCmd = cmdToInspect;
            entry.regSubkey = spec;
            entry.isOtvdmManaged = isManaged;
            entry.is16BitUninstaller = is16;
            result.push_back(std::move(entry));
        }
    }
    return result;
}

bool PerformAppUninstall(const InstalledAppEntry& entry,
                         const std::wstring& otvdmDir,
                         bool deleteLeftoverDirs,
                         std::wstring& summaryOut,
                         std::wstring& errorOut,
                         std::function<void(const std::wstring&)> onLog) {
    summaryOut.clear();
    errorOut.clear();
    auto log = [&](const std::wstring& m) { if (onLog) onLog(m); };
    log(L"=== Uninstalling: " + entry.displayName + L" ===");

    std::wstring cmdToRun = entry.uninstallCmd;
    if (!entry.regSubkey.empty() && entry.isOtvdmManaged) {
        REGSAM viewFlag = 0;
        std::wstring subkey = entry.regSubkey;
        if (entry.regSubkey.rfind(L"64:", 0) == 0) {
            viewFlag = KEY_WOW64_64KEY;
            subkey = entry.regSubkey.substr(3);
        } else if (entry.regSubkey.rfind(L"32:", 0) == 0) {
            viewFlag = IsWow64Or64BitOS() ? KEY_WOW64_32KEY : 0;
            subkey = entry.regSubkey.substr(3);
        }
        std::wstring fullKey = std::wstring(otvdm_const::kRegUninstallParent) + L"\\" + subkey;
        std::wstring orig = ReadRegString(HKEY_LOCAL_MACHINE, fullKey.c_str(), L"OtvdmOrigUninstall", viewFlag);
        if (!orig.empty()) cmdToRun = orig;
    }

    std::wstring preScriptNote;
    std::wstring preScript = FindPreUninstallScript(entry.preUninstallScript, entry.installDir);
    if (!preScript.empty()) {
        std::wstring scriptWorkDir = entry.installDir;
        if (scriptWorkDir.empty()) {
            scriptWorkDir = std::filesystem::path(preScript).parent_path().wstring();
        }
        ScriptEnvContext envCtx;
        envCtx.otvdmDir = otvdmDir;
        envCtx.appName = entry.displayName;
        envCtx.appDir = entry.installDir;
        log(L"Running pre-uninstall script elevated: " + preScript);
        DWORD scriptExit = 0;
        std::wstring scriptErr;
        if (!RunElevatedScript(preScript, scriptWorkDir, entry.preUninstallShowConsole, envCtx, nullptr, scriptExit, scriptErr, onLog)) {
            log(L"Warning: pre-uninstall script failed to run: " + scriptErr);
            preScriptNote = L" [Warning: pre-uninstall script failed to run: " + scriptErr + L"]";
        } else if (scriptExit != 0) {
            log(L"Warning: pre-uninstall script exited with code " + std::to_wstring(scriptExit) + L" (continuing).");
            preScriptNote = L" [Warning: pre-uninstall script exited with code " + std::to_wstring(scriptExit) + L"]";
        } else {
            log(L"Pre-uninstall script completed (exit code 0).");
            preScriptNote = L" [Pre-uninstall script ran]";
        }
    } else {
        log(L"No pre-uninstall script found.");
    }

    bool ranUninstaller = false;
    if (!cmdToRun.empty()) {
        std::wstring exe, args;
        SplitUninstallCommand(cmdToRun, exe, args);
        std::wstring launchLine = cmdToRun;
        std::wstring workDir = entry.installDir;
        if (workDir.empty() && !exe.empty()) {
            workDir = std::filesystem::path(exe).parent_path().wstring();
        }
        if (!exe.empty() && Is16BitNeExecutable(exe) && !otvdmDir.empty()) {
            std::filesystem::path host = std::filesystem::path(otvdmDir) / otvdm_const::kExeNoConsole;
            if (!std::filesystem::exists(host)) host = std::filesystem::path(otvdmDir) / otvdm_const::kExeConsole;
            if (std::filesystem::exists(host)) {
                launchLine = L"\"" + host.wstring() + L"\" \"" + exe + L"\"";
                if (!args.empty()) launchLine += L" " + args;
            }
        }
        log(L"Running uninstaller: " + launchLine);
        std::vector<wchar_t> cmdBuf(launchLine.begin(), launchLine.end());
        cmdBuf.push_back(L'\0');
        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi = {};
        AllowSetForegroundWindow(ASFW_ANY);
        if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr,
                            workDir.empty() ? nullptr : workDir.c_str(), &si, &pi)) {
            errorOut = FormatLocString(IDS_ERR_LAUNCH_UNINST,
                                       L"Failed to launch uninstaller: %1",
                                       {FormatWin32Error(GetLastError())});
            log(L"Error: " + errorOut);
            return false;
        }
        bool focusedChild = false;
        for (int i = 0; i < 100 && !focusedChild; ++i) {
            if (WaitForSingleObject(pi.hProcess, 100) != WAIT_TIMEOUT) {
                focusedChild = true;
                break;
            }
            struct FindCtx {
                DWORD pid;
                HWND found = nullptr;
            } fctx{pi.dwProcessId, nullptr};
            EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
                auto* c = reinterpret_cast<FindCtx*>(lp);
                if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
                if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
                DWORD wpid = 0;
                GetWindowThreadProcessId(hwnd, &wpid);
                if (wpid == c->pid) {
                    c->found = hwnd;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&fctx));
            if (fctx.found) {
                DWORD fgTid = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
                DWORD targetTid = GetWindowThreadProcessId(fctx.found, nullptr);
                DWORD curTid = GetCurrentThreadId();
                if (fgTid != curTid) AttachThreadInput(curTid, fgTid, TRUE);
                if (targetTid != curTid) AttachThreadInput(curTid, targetTid, TRUE);
                SetWindowPos(fctx.found, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                SetForegroundWindow(fctx.found);
                BringWindowToTop(fctx.found);
                SetActiveWindow(fctx.found);
                SetWindowPos(fctx.found, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                if (targetTid != curTid) AttachThreadInput(curTid, targetTid, FALSE);
                if (fgTid != curTid) AttachThreadInput(curTid, fgTid, FALSE);
                focusedChild = true;
            }
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD uninstExit = 0;
        GetExitCodeProcess(pi.hProcess, &uninstExit);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        log(L"Uninstaller exited with code " + std::to_wstring(uninstExit) + L".");
        ranUninstaller = true;
    } else {
        log(L"No uninstaller command configured.");
    }

    int removedDirs = 0;
    if (deleteLeftoverDirs) {
        std::error_code ec;
        if (!entry.installDir.empty() && IsSafeAppInstallDir(entry.installDir, otvdmDir) &&
            std::filesystem::exists(entry.installDir, ec)) {
            std::filesystem::remove_all(entry.installDir, ec);
            if (!ec) {
                ++removedDirs;
                log(L"Removed leftover folder: " + entry.installDir);
            } else {
                log(L"Warning: Failed to remove folder " + entry.installDir + L": " + FormatWin32Error(ec.value()));
            }
        }
        if (!entry.isoCopyDir.empty() && IsSafeAppInstallDir(entry.isoCopyDir, otvdmDir) &&
            std::filesystem::exists(entry.isoCopyDir, ec)) {
            std::filesystem::remove_all(entry.isoCopyDir, ec);
            if (!ec) {
                ++removedDirs;
                log(L"Removed copied ISO folder: " + entry.isoCopyDir);
            } else {
                log(L"Warning: Failed to remove copied ISO folder " + entry.isoCopyDir + L": " + FormatWin32Error(ec.value()));
            }
        }
    }

    bool removedReg = false;
    if (!entry.regSubkey.empty()) {
        REGSAM viewFlag = 0;
        std::wstring subkey = entry.regSubkey;
        if (entry.regSubkey.rfind(L"64:", 0) == 0) {
            viewFlag = KEY_WOW64_64KEY;
            subkey = entry.regSubkey.substr(3);
        } else if (entry.regSubkey.rfind(L"32:", 0) == 0) {
            viewFlag = IsWow64Or64BitOS() ? KEY_WOW64_32KEY : 0;
            subkey = entry.regSubkey.substr(3);
        }
        HKEY hParent = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, otvdm_const::kRegUninstallParent,
                          0, KEY_WRITE | viewFlag, &hParent) == ERROR_SUCCESS) {
            if (RegDeleteTreeW(hParent, subkey.c_str()) == ERROR_SUCCESS) {
                removedReg = true;
                log(L"Removed Uninstall registry entry: " + entry.regSubkey);
            }
            RegCloseKey(hParent);
        }
    }

    if (!ranUninstaller && removedDirs == 0 && !removedReg) {
        errorOut = FormatLocString(IDS_UNINST_APP_NOTHING_DONE,
                                   L"%1 - nothing was uninstalled or removed (no uninstaller found, and the folder was not removed).",
                                   {entry.displayName});
        return false;
    }

    if (ranUninstaller && removedDirs > 0) {
        summaryOut = FormatLocString(IDS_UNINST_APP_DONE_DIRS,
                                     L"%1 - uninstaller completed (removed leftover directories).",
                                     {entry.displayName});
    } else if (ranUninstaller) {
        summaryOut = FormatLocString(IDS_UNINST_APP_DONE,
                                     L"%1 - uninstaller completed.",
                                     {entry.displayName});
    } else if (removedDirs > 0) {
        summaryOut = FormatLocString(IDS_UNINST_APP_REMOVED_DIRS,
                                     L"%1 - removed leftover directories.",
                                     {entry.displayName});
    } else {
        summaryOut = FormatLocString(IDS_UNINST_APP_REMOVED,
                                     L"%1 - removed.",
                                     {entry.displayName});
    }
    if (!preScriptNote.empty()) {
        summaryOut += preScriptNote;
    }
    return true;
}

std::wstring FindPreUninstallScript(const std::wstring& regScriptPath, const std::wstring& appDir) {
    std::error_code ec;
    if (!regScriptPath.empty() && std::filesystem::exists(regScriptPath, ec) &&
        std::filesystem::is_regular_file(regScriptPath, ec)) {
        return regScriptPath;
    }
    if (!appDir.empty()) {
        const wchar_t* exts[] = {otvdm_const::kExtPs1, otvdm_const::kExtCmd, otvdm_const::kExtBat};
        for (const wchar_t* ext : exts) {
            ec.clear();
            std::filesystem::path cand = std::filesystem::path(appDir) / (std::wstring(otvdm_const::kPreUninstallBaseName) + ext);
            if (std::filesystem::exists(cand, ec) && std::filesystem::is_regular_file(cand, ec)) {
                return cand.wstring();
            }
        }
    }
    return L"";
}

bool RunElevatedScript(const std::wstring& scriptPath,
                       const std::wstring& workingDir,
                       bool showConsole,
                       const ScriptEnvContext& envCtx,
                       const std::atomic<bool>* cancelFlag,
                       DWORD& exitCodeOut,
                       std::wstring& errorOut,
                       std::function<void(const std::wstring&)> onLog) {
    exitCodeOut = 0;
    errorOut.clear();
    auto isCancelled = [&]() { return cancelFlag && cancelFlag->load(); };

    std::error_code ec;
    if (scriptPath.empty() || !std::filesystem::exists(scriptPath, ec) ||
        !std::filesystem::is_regular_file(scriptPath, ec)) {
        errorOut = L"Script not found: " + scriptPath;
        return false;
    }

    std::wstring ext = ToLowerWide(std::filesystem::path(scriptPath).extension().wstring());
    std::wstring cmdLine;
    if (ext == otvdm_const::kExtBat || ext == otvdm_const::kExtCmd) {
        cmdLine = L"cmd.exe /c \"\"" + scriptPath + L"\"\"";
    } else if (ext == otvdm_const::kExtPs1) {
        cmdLine = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + scriptPath + L"\"";
    } else {
        errorOut = L"Unsupported script type (" + ext + L"). Expected .bat, .cmd, or .ps1.";
        return false;
    }

    // Build merged Unicode environment block with OTVDM_* variables
    struct CaseInsensitiveLess {
        bool operator()(const std::wstring& a, const std::wstring& b) const {
            return _wcsicmp(a.c_str(), b.c_str()) < 0;
        }
    };
    std::map<std::wstring, std::wstring, CaseInsensitiveLess> envMap;
    if (LPWCH rawEnv = GetEnvironmentStringsW()) {
        const wchar_t* p = rawEnv;
        while (*p) {
            std::wstring entry(p);
            p += entry.size() + 1;
            size_t eq = entry.find(L'=', 1);
            if (eq != std::wstring::npos) {
                envMap[entry.substr(0, eq)] = entry.substr(eq + 1);
            }
        }
        FreeEnvironmentStringsW(rawEnv);
    }
    auto setIfNonEmpty = [&](const wchar_t* k, const std::wstring& v) {
        if (!v.empty()) envMap[k] = v;
    };
    setIfNonEmpty(otvdm_const::kEnvOtvdmDir, envCtx.otvdmDir);
    setIfNonEmpty(otvdm_const::kEnvOtvdmAppName, envCtx.appName);
    setIfNonEmpty(otvdm_const::kEnvOtvdmAppDir, envCtx.appDir);
    setIfNonEmpty(otvdm_const::kEnvOtvdmSourceDir, envCtx.sourceDir);
    setIfNonEmpty(otvdm_const::kEnvOtvdmPlanDir, envCtx.planDir);

    std::wstring envBlock;
    for (const auto& kv : envMap) {
        envBlock += kv.first;
        envBlock += L'=';
        envBlock += kv.second;
        envBlock.push_back(L'\0');
    }
    envBlock.push_back(L'\0');

    std::wstring workDirArg;
    ec.clear();
    if (!workingDir.empty() && std::filesystem::exists(workingDir, ec) &&
        std::filesystem::is_directory(workingDir, ec)) {
        workDirArg = workingDir;
    }

    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    HANDLE hReadPipe = nullptr;
    HANDLE hWritePipe = nullptr;
    HANDLE hNulIn = INVALID_HANDLE_VALUE;
    DWORD createFlags = CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW;

    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0)) {
        errorOut = L"Failed to create pipe for script output: " + FormatWin32Error(GetLastError());
        return false;
    }
    SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);
    hNulIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = (hNulIn != INVALID_HANDLE_VALUE) ? hNulIn : nullptr;
    si.hStdOutput = hWritePipe;
    si.hStdError = hWritePipe;

    bool createdConsole = false;
    HANDLE hConOut = INVALID_HANDLE_VALUE;
    struct ConsoleGuard {
        bool* created;
        ~ConsoleGuard() {
            if (*created) {
                FreeConsole();
                *created = false;
            }
        }
    } consoleGuard{&createdConsole};

    if (showConsole) {
        if (GetConsoleWindow() == nullptr) {
            if (AllocConsole()) {
                createdConsole = true;
            }
        }
        HWND hConWnd = GetConsoleWindow();
        if (hConWnd) {
            std::wstring title = L"OTVDM Script - " + std::filesystem::path(scriptPath).filename().wstring();
            SetConsoleTitleW(title.c_str());
            if (HMENU hSysMenu = GetSystemMenu(hConWnd, FALSE)) {
                EnableMenuItem(hSysMenu, SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
            }
        }
        hConOut = GetStdHandle(STD_OUTPUT_HANDLE);
    }

    BOOL started = CreateProcessW(
        nullptr,
        cmdBuf.data(),
        nullptr,
        nullptr,
        TRUE,
        createFlags,
        envBlock.data(),
        workDirArg.empty() ? nullptr : workDirArg.c_str(),
        &si,
        &pi);

    if (hWritePipe) { CloseHandle(hWritePipe); hWritePipe = nullptr; }
    if (hNulIn != INVALID_HANDLE_VALUE) { CloseHandle(hNulIn); hNulIn = INVALID_HANDLE_VALUE; }

    if (!started) {
        DWORD err = GetLastError();
        if (hReadPipe) CloseHandle(hReadPipe);
        errorOut = L"Failed to launch script: " + FormatWin32Error(err);
        return false;
    }

    std::string pending;
    auto logSingleLine = [&](std::string line) {
        while (!line.empty() && line.back() == '\r') line.pop_back();
        size_t lastCr = line.rfind('\r');
        if (lastCr != std::string::npos) {
            line = line.substr(lastCr + 1);
        }
        if (onLog && !line.empty()) {
            UINT cp = GetOEMCP();
            int wlen = MultiByteToWideChar(cp, 0, line.c_str(), static_cast<int>(line.size()), nullptr, 0);
            if (wlen > 0) {
                std::wstring wline(wlen, L'\0');
                MultiByteToWideChar(cp, 0, line.c_str(), static_cast<int>(line.size()), &wline[0], wlen);
                onLog(L"  [script] " + wline);
            }
        }
    };

    auto emitBytes = [&](const char* data, DWORD len, bool flushAll) {
        if (len > 0) pending.append(data, len);
        size_t pos = 0;
        while (true) {
            size_t nl = pending.find('\n', pos);
            if (nl == std::string::npos) break;
            logSingleLine(pending.substr(pos, nl - pos));
            pos = nl + 1;
        }
        if (pos > 0) pending.erase(0, pos);
        if (flushAll && !pending.empty()) {
            std::string tail = std::move(pending);
            pending.clear();
            logSingleLine(std::move(tail));
        }
    };

    auto drainPipe = [&]() {
        DWORD avail = 0;
        while (hReadPipe && PeekNamedPipe(hReadPipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            char buf[1024];
            DWORD toRead = (avail < sizeof(buf)) ? avail : static_cast<DWORD>(sizeof(buf));
            DWORD readBytes = 0;
            if (!ReadFile(hReadPipe, buf, toRead, &readBytes, nullptr) || readBytes == 0) break;
            if (showConsole && hConOut != INVALID_HANDLE_VALUE && hConOut != nullptr) {
                DWORD written = 0;
                WriteFile(hConOut, buf, readBytes, &written, nullptr);
            }
            emitBytes(buf, readBytes, false);
        }
    };

    bool cancelled = false;
    while (WaitForSingleObject(pi.hProcess, static_cast<DWORD>(otvdm_const::kPostInstallPollMs)) == WAIT_TIMEOUT) {
        drainPipe();
        if (isCancelled()) {
            TerminateProcess(pi.hProcess, 1);
            cancelled = true;
            break;
        }
    }
    drainPipe();
    emitBytes(nullptr, 0, true);
    if (hReadPipe) CloseHandle(hReadPipe);
    if (cancelled) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        errorOut = L"Cancelled by user.";
        return false;
    }

    GetExitCodeProcess(pi.hProcess, &exitCodeOut);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
