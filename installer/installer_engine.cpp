#include "installer_engine.h"
#include "constants.h"
#include "lang.h"
#include "ini_merge.h"
#include "ini_model.h"
#include "iso_mount.h"
#include "process_watch.h"
#include "registry.h"
#include "resource.h"
#include "ui_replayer.h"

#include <windows.h>
#include <aclapi.h>
#include <shlobj.h>

#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

#ifndef OTVDM_VERSION_WSTR
#define OTVDM_VERSION_WSTR L"2.0.0"
#endif

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &out[0], len);
    return out;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], len, nullptr, nullptr);
    return out;
}

std::wstring GetSelfExePath() {
    wchar_t buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::wstring(buf, len);
}

std::wstring GetDefaultOtvdmInstallDir() {
    wchar_t sysDrive[MAX_PATH] = {};
    DWORD len = GetEnvironmentVariableW(L"SystemDrive", sysDrive, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::wstring drive(sysDrive, len);
        while (!drive.empty() && (drive.back() == L'\\' || drive.back() == L'/')) {
            drive.pop_back();
        }
        if (!drive.empty()) {
            return drive + otvdm_const::kDefaultDirSuffix;
        }
    }
    return otvdm_const::kFallbackInstallDir;
}

std::wstring SuggestIsoCopyDir(const std::wstring& otvdmInstallDir, const std::wstring& appName) {
    std::wstring base = otvdmInstallDir.empty() ? GetDefaultOtvdmInstallDir() : otvdmInstallDir;
    std::wstring cleanName;
    for (wchar_t ch : appName) {
        if (iswalnum(ch) || ch == L'-' || ch == L'_') cleanName.push_back(ch);
        else if (ch == L' ') cleanName.push_back(L'_');
    }
    if (cleanName.empty()) cleanName = otvdm_const::kDefaultAppSrcName;
    return base + otvdm_const::kSourcesSubdir + cleanName;
}

namespace {

std::wstring GetStartMenuFolder() {
    wchar_t programs[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_COMMON_PROGRAMS, nullptr, SHGFP_TYPE_CURRENT, programs))) {
        return std::wstring(programs) + otvdm_const::kStartMenuSubdir;
    }
    return L"";
}

bool CreateShortcut(const std::wstring& lnkPath,
                    const std::wstring& targetPath,
                    const std::wstring& args,
                    const std::wstring& workDir,
                    const std::wstring& desc) {
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool needUninit = SUCCEEDED(hrInit);

    IShellLinkW* psl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&psl));
    if (FAILED(hr) || !psl) {
        if (needUninit) CoUninitialize();
        return false;
    }

    psl->SetPath(targetPath.c_str());
    if (!args.empty()) psl->SetArguments(args.c_str());
    if (!workDir.empty()) psl->SetWorkingDirectory(workDir.c_str());
    if (!desc.empty()) psl->SetDescription(desc.c_str());

    IPersistFile* ppf = nullptr;
    hr = psl->QueryInterface(IID_PPV_ARGS(&ppf));
    bool ok = false;
    if (SUCCEEDED(hr) && ppf) {
        ok = SUCCEEDED(ppf->Save(lnkPath.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    if (needUninit) CoUninitialize();
    return ok;
}

bool RunHiddenProcess(const std::wstring& cmdLine, DWORD& exitCodeOut) {
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};

    std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
    mutableCmd.push_back(L'\0');

    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exitCodeOut);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool ExtractZipFile(const std::wstring& zipPath, const std::wstring& destDir, std::wstring& errorOut) {
    std::error_code ec;
    fs::create_directories(destDir, ec);

    DWORD exitCode = 1;
    std::wstring tarCmd = L"tar.exe -xf \"" + zipPath + L"\" -C \"" + destDir + L"\"";
    if (RunHiddenProcess(tarCmd, exitCode) && exitCode == 0) {
        return true;
    }

    std::wstring psCmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath '" +
                         zipPath + L"' -DestinationPath '" + destDir + L"' -Force\"";
    if (RunHiddenProcess(psCmd, exitCode) && exitCode == 0) {
        return true;
    }

    errorOut = L"Failed to extract payload archive.";
    return false;
}

bool PreparePayloadDirectory(std::wstring& outStageDir,
                             bool& outIsTempStage,
                             std::wstring& outTempRootToClean,
                             std::wstring& errorOut) {
    outIsTempStage = false;
    outTempRootToClean.clear();

    HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_PAYLOAD_ZIP), RT_RCDATA);
    if (hRes) {
        HGLOBAL hMem = LoadResource(nullptr, hRes);
        DWORD size = SizeofResource(nullptr, hRes);
        const void* data = hMem ? LockResource(hMem) : nullptr;
        if (!data || size == 0) {
            errorOut = L"Embedded payload resource is empty or invalid.";
            return false;
        }

        wchar_t tempBase[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tempBase);
        std::wstring tempRoot = std::wstring(tempBase) + otvdm_const::kTempPrefix + std::to_wstring(GetCurrentProcessId());
        std::wstring zipPath = tempRoot + L"\\" + otvdm_const::kPayloadZipName;
        std::wstring stageDir = tempRoot + L"\\" + otvdm_const::kStageDirName;

        std::error_code ec;
        fs::create_directories(tempRoot, ec);
        {
            std::ofstream out(zipPath.c_str(), std::ios::binary | std::ios::trunc);
            if (!out) {
                errorOut = L"Failed to write temporary payload archive.";
                return false;
            }
            out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        }

        if (!ExtractZipFile(zipPath, stageDir, errorOut)) {
            fs::remove_all(tempRoot, ec);
            return false;
        }
        outStageDir = stageDir;
        outIsTempStage = true;
        outTempRootToClean = tempRoot;
        return true;
    }

    fs::path selfDir = fs::path(GetSelfExePath()).parent_path();
    if (fs::exists(selfDir / otvdm_const::kExeConsole) && fs::exists(selfDir / otvdm_const::kExeNoConsole)) {
        outStageDir = selfDir.wstring();
        return true;
    }

    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(selfDir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::wstring name = entry.path().filename().wstring();
        if (_wcsnicmp(name.c_str(), L"otvdm", 5) == 0 && entry.path().extension() == otvdm_const::kExtZip) {
            wchar_t tempBase[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, tempBase);
            std::wstring tempRoot = std::wstring(tempBase) + otvdm_const::kTempPrefix + std::to_wstring(GetCurrentProcessId());
            std::wstring stageDir = tempRoot + L"\\" + otvdm_const::kStageDirName;
            if (!ExtractZipFile(entry.path().wstring(), stageDir, errorOut)) {
                fs::remove_all(tempRoot, ec);
                return false;
            }
            outStageDir = stageDir;
            outIsTempStage = true;
            outTempRootToClean = tempRoot;
            return true;
        }
    }

    errorOut = L"No installation payload found.";
    return false;
}

bool IsPreservedWindowsUserFile(const fs::path& relPath) {
    std::wstring s = relPath.wstring();
    for (wchar_t& ch : s) {
        if (ch == L'/') ch = L'\\';
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return s == otvdm_const::kPreservedWinIni ||
           s == otvdm_const::kPreservedSysIni ||
           s == otvdm_const::kPreservedMidiCfg;
}

void ScheduleSelfDelete(const std::wstring& selfPath, const std::wstring& dirPath) {
    std::wstring cmd = L"cmd.exe /c ping 127.0.0.1 -n 2 > nul & del /f /q \"" + selfPath +
                       L"\" & rmdir \"" + dirPath + L"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(L'\0');
    if (CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

std::wstring ResolvePlanPath(const std::wstring& rawPath, const std::wstring& baseDir) {
    if (rawPath.empty()) return L"";
    fs::path p(rawPath);
    if (p.is_absolute() || baseDir.empty()) return p.wstring();
    return (fs::path(baseDir) / p).lexically_normal().wstring();
}

bool ReadTextFile(const fs::path& p, std::string& out) {
    std::ifstream f(p.c_str(), std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool WriteTextFile(const fs::path& p, const std::string& data) {
    std::ofstream out(p.c_str(), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return out.good();
}

} // namespace

bool LoadTemplateOtvdmIni(std::string& outContent) {
    std::wstring stageDir, tempRoot, err;
    bool isTemp = false;
    if (PreparePayloadDirectory(stageDir, isTemp, tempRoot, err)) {
        bool ok = ReadTextFile(fs::path(stageDir) / otvdm_const::kIniFileName, outContent);
        if (isTemp && !tempRoot.empty()) {
            std::error_code ec;
            fs::remove_all(tempRoot, ec);
        }
        if (ok) return true;
    }

    ExistingInstallInfo existing = DetectExistingInstallation();
    if (existing.isInstalled && !existing.installDir.empty()) {
        if (ReadTextFile(fs::path(existing.installDir) / otvdm_const::kIniFileName, outContent)) {
            return true;
        }
    }
    return false;
}

bool PerformOtvdmInstall(const InstallOptions& opts,
                         const ExistingInstallInfo& existing,
                         std::wstring& summaryOut,
                         std::wstring& errorOut,
                         EngineLogCallback onLog) {
    auto log = [&](const std::wstring& s) {
        if (onLog) onLog(s);
    };

    if (opts.installDir.empty()) {
        errorOut = L"Install folder cannot be empty.";
        return false;
    }

    log(L"Preparing OTVDM payload...");
    std::wstring stageDir, tempRoot;
    bool isTempStage = false;
    if (!PreparePayloadDirectory(stageDir, isTempStage, tempRoot, errorOut)) {
        return false;
    }

    struct TempCleanup {
        bool active;
        std::wstring dir;
        ~TempCleanup() {
            if (active && !dir.empty()) {
                std::error_code ec;
                fs::remove_all(dir, ec);
            }
        }
    } cleanup{isTempStage, tempRoot};

    fs::path targetRoot(opts.installDir);
    fs::path stageRoot(stageDir);

    fs::path oldIniPath;
    if (!opts.explicitOldIni.empty() && fs::exists(opts.explicitOldIni)) {
        oldIniPath = opts.explicitOldIni;
    } else if (fs::exists(targetRoot / otvdm_const::kIniFileName)) {
        oldIniPath = targetRoot / otvdm_const::kIniFileName;
    } else if (existing.isInstalled && !existing.installDir.empty() &&
               fs::exists(fs::path(existing.installDir) / otvdm_const::kIniFileName)) {
        oldIniPath = fs::path(existing.installDir) / otvdm_const::kIniFileName;
    }

    std::error_code ec;
    fs::create_directories(targetRoot, ec);
    if (ec) {
        errorOut = L"Failed to create install folder: " + targetRoot.wstring();
        return false;
    }

    log(L"Copying OTVDM files to " + targetRoot.wstring() + L"...");
    for (const auto& entry : fs::recursive_directory_iterator(stageRoot, ec)) {
        if (ec) {
            errorOut = L"Error enumerating staged files.";
            return false;
        }
        fs::path rel = fs::relative(entry.path(), stageRoot, ec);
        if (ec) continue;
        fs::path dst = targetRoot / rel;

        if (entry.is_directory()) {
            fs::create_directories(dst, ec);
            continue;
        }
        if (!entry.is_regular_file()) continue;
        if (_wcsicmp(rel.wstring().c_str(), otvdm_const::kIniFileName) == 0) continue;
        if (opts.preserveWindows && IsPreservedWindowsUserFile(rel) && fs::exists(dst)) continue;

        fs::create_directories(dst.parent_path(), ec);
        if (_wcsicmp(rel.filename().wstring().c_str(), L"otvdm_overlay.dll") == 0) {
            for (const auto& oldEntry : fs::directory_iterator(dst.parent_path(), ec)) {
                std::wstring fn = oldEntry.path().filename().wstring();
                if (fn.rfind(L"otvdm_overlay.dll", 0) == 0 && fn.size() > 4 &&
                    _wcsicmp(fn.c_str() + fn.size() - 4, L".old") == 0) {
                    DeleteFileW(oldEntry.path().c_str());
                }
            }
            ec.clear();
        }
        fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            std::wstring oldPath = dst.wstring() + L"." + std::to_wstring(GetTickCount64()) + L".old";
            if (MoveFileExW(dst.c_str(), oldPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                ec.clear();
                fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing, ec);
            }
            if (ec) {
                errorOut = FormatLocString(IDS_ERR_COPY_FILE,
                                           L"Failed to copy file: %1\nEnsure no 16-bit apps are running.",
                                           {dst.wstring()});
                return false;
            }
        }
        ACL emptyAcl = {};
        if (InitializeAcl(&emptyAcl, sizeof(emptyAcl), ACL_REVISION)) {
            std::wstring dstStr = dst.wstring();
            SetNamedSecurityInfoW(const_cast<LPWSTR>(dstStr.c_str()),
                                  SE_FILE_OBJECT,
                                  DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION,
                                  nullptr, nullptr, &emptyAcl, nullptr);
        }
    }

    log(L"Configuring otvdm.ini...");
    fs::path stagedIni = stageRoot / otvdm_const::kIniFileName;
    fs::path targetIni = targetRoot / otvdm_const::kIniFileName;
    IniMergeStats mergeStats;
    bool didMerge = false;

    if (fs::exists(stagedIni)) {
        if (!oldIniPath.empty() && fs::exists(oldIniPath)) {
            fs::copy_file(oldIniPath, targetRoot / otvdm_const::kIniBackupName, fs::copy_options::overwrite_existing, ec);
        }

        if (opts.mergeIni && !oldIniPath.empty() && fs::exists(oldIniPath)) {
            if (!MergeOtvdmIniFiles(oldIniPath.wstring(), stagedIni.wstring(), targetIni.wstring(), &mergeStats)) {
                errorOut = L"Failed to merge otvdm.ini.";
                return false;
            }
            didMerge = true;
        } else {
            fs::copy_file(stagedIni, targetIni, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                errorOut = L"Failed to copy otvdm.ini.";
                return false;
            }
        }

        // Apply any explicit overrides from the visual editor / playback file
        if (!opts.mainIniOverrides.empty()) {
            std::string curIni;
            if (ReadTextFile(targetIni, curIni)) {
                std::string updated = ApplyIniOverridesToTemplate(opts.mainIniOverrides, curIni);
                WriteTextFile(targetIni, updated);
            }
        }
    }

    fs::path selfPath = GetSelfExePath();
    fs::path installedSetup = targetRoot / otvdm_const::kSetupExeName;
    ec.clear();
    bool sameFile = fs::exists(installedSetup, ec) && !ec && fs::equivalent(selfPath, installedSetup, ec);
    ec.clear();
    if (!sameFile) {
        log(L"Copying " + std::wstring(otvdm_const::kSetupExeName) + L" to " + targetRoot.wstring() + L"...");
        bool copied = false;
        DWORD lastErr = 0;
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (CopyFileW(selfPath.c_str(), installedSetup.c_str(), FALSE)) {
                copied = true;
                break;
            }
            lastErr = GetLastError();
            Sleep(250);
        }
        if (!copied) {
            ec.clear();
            if (fs::exists(installedSetup, ec) && !ec) {
                std::wstring oldPath = installedSetup.wstring() + L"." + std::to_wstring(GetTickCount64()) + L".old";
                if (MoveFileExW(installedSetup.c_str(), oldPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                    if (CopyFileW(selfPath.c_str(), installedSetup.c_str(), FALSE)) {
                        copied = true;
                    } else {
                        lastErr = GetLastError();
                    }
                } else {
                    lastErr = GetLastError();
                }
            }
        }
        ec.clear();
        if (!copied || !fs::exists(installedSetup, ec)) {
            if (lastErr == 0) lastErr = GetLastError();
            errorOut = L"Failed to copy " + installedSetup.wstring() +
                       L" (Win32 error " + std::to_wstring(lastErr) + L").";
            return false;
        }
    }

    fs::remove(targetRoot / otvdm_const::kExeLegacyWinHlp32, ec);

    log(L"Registering Windows 16-bit integration...");
    if (!InstallRegistryIntegration(targetRoot.wstring(), opts.hideConsole, OTVDM_VERSION_WSTR,
                                    installedSetup.wstring(), opts.associateHlp, errorOut)) {
        return false;
    }

    if (opts.createShortcuts) {
        std::wstring smDir = GetStartMenuFolder();
        if (!smDir.empty()) {
            fs::create_directories(smDir, ec);
            CreateShortcut(smDir + L"\\OTVDM Setup.lnk",
                           installedSetup.wstring(), L"", targetRoot.wstring(), L"OTVDM Setup & Configuration");
            CreateShortcut(smDir + L"\\OTVDM Configuration (otvdm.ini).lnk",
                           targetIni.wstring(), L"", targetRoot.wstring(), L"Edit OTVDM configuration");
            CreateShortcut(smDir + L"\\OTVDM README.lnk",
                           (targetRoot / otvdm_const::kReadmeFileName).wstring(), L"", targetRoot.wstring(), L"OTVDM Documentation");
            CreateShortcut(smDir + L"\\Uninstall OTVDM.lnk",
                           installedSetup.wstring(), otvdm_const::kCliUninstall, targetRoot.wstring(), L"Uninstall OTVDM");
        }
    }

    std::wostringstream sum;
    sum << L"OTVDM v" << OTVDM_VERSION_WSTR << L" installed to:\n" << targetRoot.wstring();
    sum << L"\nMode: " << (opts.hideConsole ? L"No console (otvdmw.exe)" : L"With console (otvdm.exe)");
    if (didMerge) {
        sum << L"\notvdm.ini: Merged " << mergeStats.mergedKeys << L" setting(s)";
        if (mergeStats.preservedCustomKeys > 0) {
            sum << L", preserved " << mergeStats.preservedCustomKeys << L" custom key(s)";
        }
        sum << L" (backup saved to otvdm.ini.bak).";
    }
    summaryOut = sum.str();
    log(L"OTVDM installation complete.");
    return true;
}

static bool MoveLockedFileToTempForRebootDelete(const fs::path& filePath, std::wstring& movedToOut) {
    movedToOut.clear();
    wchar_t tempDir[MAX_PATH] = {};
    DWORD len = GetTempPathW(MAX_PATH, tempDir);
    std::wstring fp = filePath.wstring();
    auto sameDrive = [](const std::wstring& a, const std::wstring& b) -> bool {
        return a.size() >= 2 && b.size() >= 2 && a[1] == L':' && b[1] == L':' &&
               towlower(a[0]) == towlower(b[0]);
    };
    std::wstring chosenTemp;
    if (len > 0 && len < MAX_PATH && sameDrive(fp, tempDir)) {
        chosenTemp = tempDir;
    } else {
        wchar_t winDir[MAX_PATH] = {};
        if (GetWindowsDirectoryW(winDir, MAX_PATH) > 0) {
            std::wstring winTemp = std::wstring(winDir) + L"\\Temp\\";
            if (sameDrive(fp, winTemp)) chosenTemp = winTemp;
        }
    }
    if (!chosenTemp.empty()) {
        static DWORD seq = 0;
        std::wstring dst = chosenTemp + L"otvdm-del-" + std::to_wstring(GetCurrentProcessId()) +
                           L"-" + std::to_wstring(++seq) + L"-" + filePath.filename().wstring();
        if (MoveFileExW(fp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            MoveFileExW(dst.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            movedToOut = dst;
            return true;
        }
    }
    MoveFileExW(fp.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    return false;
}

bool PerformOtvdmUninstall(const UninstallOptions& opts,
                           const ExistingInstallInfo& existing,
                           bool& outScheduledSelfDelete,
                           std::wstring& summaryOut,
                           std::wstring& errorOut,
                           EngineLogCallback onLog) {
    outScheduledSelfDelete = false;
    if (onLog) onLog(L"Removing Windows registry integration...");

    if (!UninstallRegistryIntegration(errorOut)) {
        return false;
    }

    std::error_code ec;
    std::wstring smDir = GetStartMenuFolder();
    if (!smDir.empty() && fs::exists(smDir, ec)) {
        fs::remove_all(smDir, ec);
    }

    std::wstring targetDir = !opts.installDir.empty() ? opts.installDir : existing.installDir;
    bool scheduledRebootDelete = false;
    if (opts.deleteFiles && !targetDir.empty() && fs::exists(targetDir, ec)) {
        if (onLog) onLog(L"Removing installed files...");
        fs::path selfPath = GetSelfExePath();
        fs::path dirPath(targetDir);

        bool runningFromTarget = false;
        for (const auto& entry : fs::directory_iterator(dirPath, ec)) {
            if (fs::equivalent(entry.path(), selfPath, ec)) {
                runningFromTarget = true;
                continue;
            }
            std::error_code remEc;
            fs::remove_all(entry.path(), remEc);
            if (remEc && fs::exists(entry.path(), remEc)) {
                if (fs::is_directory(entry.path(), remEc)) {
                    for (fs::recursive_directory_iterator it(entry.path(), remEc), end;
                         it != end; it.increment(remEc)) {
                        if (remEc) { remEc.clear(); continue; }
                        if (it->is_regular_file(remEc)) {
                            std::error_code fEc;
                            fs::remove(it->path(), fEc);
                            if (fEc && fs::exists(it->path(), fEc)) {
                                std::wstring movedTo;
                                MoveLockedFileToTempForRebootDelete(it->path(), movedTo);
                                scheduledRebootDelete = true;
                            }
                        }
                    }
                    fs::remove_all(entry.path(), remEc);
                    if (remEc && fs::exists(entry.path(), remEc)) {
                        if (MoveFileExW(entry.path().wstring().c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT)) {
                            scheduledRebootDelete = true;
                        }
                    }
                } else {
                    std::wstring movedTo;
                    MoveLockedFileToTempForRebootDelete(entry.path(), movedTo);
                    scheduledRebootDelete = true;
                    if (onLog) {
                        onLog(L"Scheduled removal on next reboot: " +
                              (movedTo.empty() ? entry.path().wstring() : movedTo));
                    }
                }
            }
        }

        if (runningFromTarget) {
            ScheduleSelfDelete(selfPath.wstring(), dirPath.wstring());
            outScheduledSelfDelete = true;
        } else {
            std::error_code dirEc;
            fs::remove(dirPath, dirEc);
            if (dirEc && fs::exists(dirPath, dirEc)) {
                if (MoveFileExW(dirPath.wstring().c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT)) {
                    scheduledRebootDelete = true;
                }
            }
        }
    }

    std::wostringstream sum;
    sum << L"OTVDM Windows integration has been uninstalled.";
    if (opts.deleteFiles && !targetDir.empty()) {
        sum << L"\nFiles in " << targetDir << L" were removed.";
        if (scheduledRebootDelete) {
            sum << L"\nLocked file(s) (such as otvdm_overlay.dll) were scheduled for deletion on next reboot.";
        }
    } else if (!targetDir.empty()) {
        sum << L"\nFiles in " << targetDir << L" were preserved.";
    }
    summaryOut = sum.str();
    if (onLog) onLog(L"Uninstall complete.");
    return true;
}

void EnsureWinDirEnvFor32BitApp(std::vector<IniSectionOverrides>& overrides) {
    auto setKey = [](IniSectionOverrides& sec, const char* key, const char* val) {
        for (auto& kv : sec.entries) {
            if (_stricmp(kv.first.c_str(), key) == 0) {
                kv.second = val;
                return;
            }
        }
        sec.entries.emplace_back(key, val);
    };

    for (auto& sec : overrides) {
        if (_stricmp(sec.section.c_str(), otvdm_const::kIniSectionOtvdm) == 0) {
            setKey(sec, "WINDIR", "%SystemRoot%");
            setKey(sec, "INIDir", "%SystemRoot%");
            setKey(sec, "EnableRegistryRedirection", "0");
            return;
        }
    }
    overrides.push_back({
        otvdm_const::kIniSectionOtvdm,
        {{"WINDIR", "%SystemRoot%"}, {"INIDir", "%SystemRoot%"}, {"EnableRegistryRedirection", "0"}}
    });
}

namespace {
void ExpandSpecialIniDirVars(std::vector<IniSectionOverrides>& overrides) {
    for (auto& sec : overrides) {
        if (_stricmp(sec.section.c_str(), otvdm_const::kIniSectionOtvdm) != 0) continue;
        for (auto& kv : sec.entries) {
            if ((_stricmp(kv.first.c_str(), "WINDIR") == 0 ||
                 _stricmp(kv.first.c_str(), "INIDir") == 0) &&
                (_stricmp(kv.second.c_str(), "%SystemRoot%") == 0 ||
                 _stricmp(kv.second.c_str(), "%windir%") == 0)) {
                wchar_t winDirBuf[MAX_PATH] = {};
                if (GetWindowsDirectoryW(winDirBuf, MAX_PATH) > 0) {
                    kv.second = WideToUtf8(winDirBuf);
                }
            }
        }
    }
}
} // namespace

bool WritePerAppOtvdmIni(const std::wstring& otvdmDir,
                         const std::wstring& targetAppDir,
                         const std::vector<IniSectionOverrides>& overrides,
                         std::wstring& outIniPath,
                         std::wstring& errorOut) {
    outIniPath.clear();
    if (overrides.empty() || targetAppDir.empty()) {
        return true;
    }

    std::string baseIni;
    if (!otvdmDir.empty()) {
        ReadTextFile(fs::path(otvdmDir) / otvdm_const::kIniFileName, baseIni);
    }
    if (baseIni.empty()) {
        LoadTemplateOtvdmIni(baseIni);
    }
    if (baseIni.empty()) {
        baseIni = "[otvdm]\r\n";
    }

    std::error_code ec;
    fs::create_directories(targetAppDir, ec);
    if (ec) {
        errorOut = L"Failed to create application directory for otvdm.ini: " + targetAppDir;
        return false;
    }

    fs::path appIniPath = fs::path(targetAppDir) / otvdm_const::kIniFileName;
    if (fs::exists(appIniPath, ec)) {
        fs::copy_file(appIniPath, fs::path(targetAppDir) / otvdm_const::kIniBackupName,
                      fs::copy_options::overwrite_existing, ec);
    }

    std::vector<IniSectionOverrides> expandedOverrides = overrides;
    ExpandSpecialIniDirVars(expandedOverrides);

    std::string rendered = ApplyIniOverridesToTemplate(expandedOverrides, baseIni);
    if (!WriteTextFile(appIniPath, rendered)) {
        errorOut = L"Failed to write per-application otvdm.ini: " + appIniPath.wstring();
        return false;
    }

    // If WINDIR in the per-app otvdm.ini resolves to a subfolder inside targetAppDir
    // (such as the recommended .\WINDOWS), create it and mark it hidden so users
    // only see the app's own files and INIDir=. .ini files in targetAppDir.
    std::string effectiveWindir = ".\\WINDOWS";
    for (const auto& sec : expandedOverrides) {
        if (_stricmp(sec.section.c_str(), otvdm_const::kIniSectionOtvdm) != 0) continue;
        for (const auto& kv : sec.entries) {
            if (_stricmp(kv.first.c_str(), "WINDIR") == 0 && !kv.second.empty()) {
                effectiveWindir = kv.second;
            }
        }
    }
    if (effectiveWindir.find('%') == std::string::npos &&
        effectiveWindir.find(':') == std::string::npos &&
        effectiveWindir.rfind("\\\\", 0) != 0 &&
        effectiveWindir.rfind("//", 0) != 0) {
        fs::path baseNorm = fs::path(targetAppDir).lexically_normal();
        fs::path winSub = (baseNorm / Utf8ToWide(effectiveWindir)).lexically_normal();
        if (winSub != baseNorm && winSub.wstring().rfind(baseNorm.wstring() + L"\\", 0) == 0) {
            fs::create_directories(winSub, ec);
            DWORD attrs = GetFileAttributesW(winSub.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                SetFileAttributesW(winSub.c_str(), attrs | FILE_ATTRIBUTE_HIDDEN);
            }
        }
    }

    outIniPath = appIniPath.wstring();
    return true;
}

ScopedAppIniLaunch::~ScopedAppIniLaunch() {
    if (!tempIniPath_.empty()) {
        if (hadPrevEnv_) {
            SetEnvironmentVariableW(L"OTVDM_INI", prevEnvIni_.c_str());
        } else {
            SetEnvironmentVariableW(L"OTVDM_INI", nullptr);
        }
        if (deleteOnExit_) {
            std::error_code ec;
            fs::remove(tempIniPath_, ec);
        }
        tempIniPath_.clear();
    }
}

bool ScopedAppIniLaunch::ActivateExisting(const std::wstring& existingIniPath) {
    if (existingIniPath.empty()) return false;
    wchar_t prevBuf[4096] = {};
    DWORD prevLen = GetEnvironmentVariableW(L"OTVDM_INI", prevBuf, 4096);
    if (prevLen > 0 && prevLen < 4096) {
        hadPrevEnv_ = true;
        prevEnvIni_ = prevBuf;
    } else if (GetLastError() != ERROR_ENVVAR_NOT_FOUND) {
        hadPrevEnv_ = true;
        prevEnvIni_.clear();
    }
    SetEnvironmentVariableW(L"OTVDM_INI", existingIniPath.c_str());
    tempIniPath_ = existingIniPath;
    deleteOnExit_ = false;
    return true;
}

bool ScopedAppIniLaunch::Activate(const std::wstring& otvdmDir,
                                  const std::vector<IniSectionOverrides>& overrides,
                                  std::wstring& errorOut) {
    if (overrides.empty()) return true;

    std::string baseIni;
    if (!otvdmDir.empty()) {
        ReadTextFile(fs::path(otvdmDir) / otvdm_const::kIniFileName, baseIni);
    }
    if (baseIni.empty()) {
        LoadTemplateOtvdmIni(baseIni);
    }
    if (baseIni.empty()) {
        baseIni = "[otvdm]\r\n";
    }

    wchar_t tmpBase[MAX_PATH] = {};
    DWORD tmpLen = GetTempPathW(MAX_PATH, tmpBase);
    if (tmpLen == 0 || tmpLen >= MAX_PATH) {
        errorOut = L"Failed to resolve temporary directory for per-app otvdm.ini.";
        return false;
    }

    std::wstring iniFile = std::wstring(tmpBase) + L"otvdm-runini-" +
                           std::to_wstring(GetCurrentProcessId()) + L"-" +
                           std::to_wstring(GetTickCount64()) + L".ini";
    std::vector<IniSectionOverrides> expandedOverrides = overrides;
    ExpandSpecialIniDirVars(expandedOverrides);

    std::string rendered = ApplyIniOverridesToTemplate(expandedOverrides, baseIni);
    if (!WriteTextFile(iniFile, rendered)) {
        errorOut = L"Failed to write temporary per-app otvdm.ini: " + iniFile;
        return false;
    }

    wchar_t prevBuf[4096] = {};
    DWORD prevLen = GetEnvironmentVariableW(L"OTVDM_INI", prevBuf, 4096);
    if (prevLen > 0 && prevLen < 4096) {
        hadPrevEnv_ = true;
        prevEnvIni_ = prevBuf;
    } else if (GetLastError() != ERROR_ENVVAR_NOT_FOUND) {
        hadPrevEnv_ = true;
        prevEnvIni_.clear();
    }
    SetEnvironmentVariableW(L"OTVDM_INI", iniFile.c_str());
    tempIniPath_ = std::move(iniFile);
    return true;
}

std::wstring ScopedAppIniLaunch::cliArg() const {
    if (tempIniPath_.empty()) return L"";
    return L"\"-ini=" + tempIniPath_ + L"\"";
}

static std::wstring ResolvePlanOtvdmDir(const OtvdmPlan& plan, const ExistingInstallInfo& existing) {
    std::wstring otvdmDir = Utf8ToWide(plan.otvdm.installDir);
    if (otvdmDir.empty()) {
        otvdmDir = (existing.isInstalled && !existing.installDir.empty())
                       ? existing.installDir
                       : GetDefaultOtvdmInstallDir();
    }
    return otvdmDir;
}

bool ExecuteOtvdmStep(const OtvdmPlan& plan,
                      const std::wstring& /*planBaseDir*/,
                      std::wstring& errorOut,
                      EngineLogCallback onLog) {
    auto log = [&](const std::wstring& s) { if (onLog) onLog(s); };
    ExistingInstallInfo existing = DetectExistingInstallation();
    std::wstring otvdmDir = ResolvePlanOtvdmDir(plan, existing);

    if (plan.otvdm.action != otvdm_const::kActionSkip) {
        InstallOptions iopts;
        iopts.installDir = otvdmDir;
        iopts.hideConsole = plan.otvdm.hideConsole;
        iopts.mergeIni = plan.otvdm.mergeIni;
        iopts.preserveWindows = plan.otvdm.preserveWindows;
        iopts.createShortcuts = plan.otvdm.createShortcuts;
        iopts.associateHlp = plan.otvdm.associateHlp;
        iopts.mainIniOverrides = plan.mainIniOverrides;

        std::wstring installSummary;
        if (!PerformOtvdmInstall(iopts, existing, installSummary, errorOut, onLog)) {
            return false;
        }
        int fixedLnks = Fix16BitShortcutIcons(L"");
        if (fixedLnks > 0) {
            log(L"Updated " + std::to_wstring(fixedLnks) + L" existing 16-bit shortcut icon(s).");
        }
        return true;
    }

    if (!plan.mainIniOverrides.empty()) {
        fs::path mainIni = fs::path(otvdmDir) / otvdm_const::kIniFileName;
        std::string curIni;
        std::error_code ec;
        if (ReadTextFile(mainIni, curIni)) {
            fs::copy_file(mainIni, fs::path(otvdmDir) / otvdm_const::kIniBackupName,
                          fs::copy_options::overwrite_existing, ec);
        }
        std::string baseTmpl;
        if (!LoadTemplateOtvdmIni(baseTmpl)) {
            baseTmpl = curIni.empty() ? std::string("[otvdm]\r\n") : curIni;
        }
        std::string outIni = ApplyIniOverridesToTemplate(plan.mainIniOverrides, baseTmpl);
        if (!WriteTextFile(mainIni, outIni)) {
            errorOut = L"Failed to save otvdm.ini to: " + mainIni.wstring();
            return false;
        }
        log(L"Saved modified otvdm.ini to: " + mainIni.wstring());
    }
    return true;
}

static bool RunPostInstallElevated(const AppInstallPlan& app,
                                   const std::wstring& targetAppDir,
                                   const std::wstring& hostExe,
                                   const std::atomic<bool>* cancelFlag,
                                   std::wstring& errorOut,
                                   const EngineLogCallback& onLog) {
    auto log = [&](const std::wstring& m) { if (onLog) onLog(m); };
    auto isCancelled = [&]() { return cancelFlag && cancelFlag->load(); };

    std::wstring postExeRaw = Utf8ToWide(app.postInstallExe);
    while (!postExeRaw.empty() && iswspace(postExeRaw.back())) postExeRaw.pop_back();
    size_t lead = 0;
    while (lead < postExeRaw.size() && iswspace(postExeRaw[lead])) ++lead;
    postExeRaw.erase(0, lead);
    if (postExeRaw.empty()) return true;

    std::wstring resolvedPostExe;
    if (fs::path(postExeRaw).is_absolute()) {
        resolvedPostExe = postExeRaw;
    } else if (!targetAppDir.empty()) {
        resolvedPostExe = (fs::path(targetAppDir) / postExeRaw).wstring();
    } else {
        resolvedPostExe = postExeRaw;
    }

    std::error_code ec;
    if (!fs::exists(resolvedPostExe, ec)) {
        errorOut = L"Post-install program not found: " + resolvedPostExe;
        return false;
    }

    std::wstring postArgs = Utf8ToWide(app.postInstallArgs);
    std::wstring postWorkDir = fs::path(resolvedPostExe).parent_path().wstring();
    log(L"Running post-install program elevated: " + resolvedPostExe);

    std::wstring cmdLine;
    if (Is16BitNeExecutable(resolvedPostExe)) {
        cmdLine = L"\"" + hostExe + L"\" \"" + resolvedPostExe + L"\"";
        if (!postArgs.empty()) cmdLine += L" " + postArgs;
    } else {
        cmdLine = L"\"" + resolvedPostExe + L"\"";
        if (!postArgs.empty()) cmdLine += L" " + postArgs;
    }
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    AllowSetForegroundWindow(ASFW_ANY);
    if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        postWorkDir.empty() ? nullptr : postWorkDir.c_str(), &si, &pi)) {
        errorOut = L"Failed to launch post-install program: " + resolvedPostExe +
                   L" (Win32 error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }
    CloseHandle(pi.hThread);
    struct ProcGuard {
        HANDLE h;
        ~ProcGuard() { if (h) CloseHandle(h); }
    } procGuard{pi.hProcess};
    const DWORD targetPid = pi.dwProcessId;

    auto waitExited = [&](DWORD ms) -> bool {
        return WaitForSingleObject(pi.hProcess, ms) == WAIT_OBJECT_0;
    };

    auto collectVisibleWindows = [&](std::vector<HWND>& outWins) {
        outWins.clear();
        struct EnumCtx {
            DWORD pid;
            std::vector<HWND>* wins;
        } ctx{targetPid, &outWins};
        EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<EnumCtx*>(lp);
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid == c->pid && IsWindowVisible(hwnd)) {
                c->wins->push_back(hwnd);
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
    };

    if (!app.postInstallAutoClose) {
        log(L"Waiting for post-install program to exit...");
        while (!waitExited(static_cast<DWORD>(otvdm_const::kPostInstallPollMs))) {
            if (isCancelled()) {
                TerminateProcess(pi.hProcess, 1);
                errorOut = L"Cancelled by user.";
                return false;
            }
        }
        log(L"Post-install program exited.");
        return true;
    }

    log(L"Waiting for post-install program to initialize...");
    ULONGLONG startTick = GetTickCount64();
    bool sawWindow = false;
    while (GetTickCount64() - startTick < static_cast<ULONGLONG>(otvdm_const::kPostInstallWindowTimeoutMs)) {
        if (waitExited(static_cast<DWORD>(otvdm_const::kPostInstallPollMs))) {
            log(L"Post-install program exited.");
            return true;
        }
        if (isCancelled()) {
            TerminateProcess(pi.hProcess, 1);
            errorOut = L"Cancelled by user.";
            return false;
        }
        std::vector<HWND> wins;
        collectVisibleWindows(wins);
        if (!wins.empty()) {
            sawWindow = true;
            break;
        }
    }

    if (sawWindow) {
        int waited = 0;
        while (waited < otvdm_const::kPostInstallSettleMs) {
            if (waitExited(static_cast<DWORD>(otvdm_const::kPostInstallPollMs))) {
                log(L"Post-install program exited.");
                return true;
            }
            if (isCancelled()) {
                TerminateProcess(pi.hProcess, 1);
                errorOut = L"Cancelled by user.";
                return false;
            }
            waited += otvdm_const::kPostInstallPollMs;
        }
        std::vector<HWND> wins;
        collectVisibleWindows(wins);
        for (HWND hwnd : wins) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        if (!waitExited(static_cast<DWORD>(otvdm_const::kPostInstallCloseTimeoutMs))) {
            TerminateProcess(pi.hProcess, 1);
        }
        log(L"Post-install program exited.");
        return true;
    }

    log(L"Timed out waiting for post-install program window; terminating process.");
    TerminateProcess(pi.hProcess, 1);
    return true;
}

bool CopyPreUninstallScriptToAppDir(const AppInstallPlan& app,
                                    const std::wstring& targetAppDir,
                                    const std::wstring& planBaseDir,
                                    std::wstring& preUninstallDestOut,
                                    std::wstring& errorOut,
                                    EngineLogCallback onLog) {
    preUninstallDestOut.clear();
    if (app.preUninstallScript.empty()) return true;
    auto log = [&](const std::wstring& s) { if (onLog) onLog(s); };

    std::wstring rawPre = Utf8ToWide(app.preUninstallScript);
    std::wstring resolvedPre = ResolvePathRelativeToOtvdmDir(planBaseDir, rawPre);
    if (resolvedPre.empty()) resolvedPre = rawPre;
    std::error_code ec;
    if (!fs::exists(resolvedPre, ec) || !fs::is_regular_file(resolvedPre, ec)) {
        errorOut = L"Pre-uninstall script not found: " + rawPre;
        return false;
    }
    std::wstring ext = fs::path(resolvedPre).extension().wstring();
    for (wchar_t& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
    if (ext != otvdm_const::kExtBat && ext != otvdm_const::kExtCmd && ext != otvdm_const::kExtPs1) {
        errorOut = L"Unsupported pre-uninstall script type (" + ext + L"). Expected .bat, .cmd, or .ps1.";
        return false;
    }
    if (targetAppDir.empty()) {
        log(L"Warning: Could not determine application folder; pre-uninstall script was not copied.");
        return true;
    }
    const wchar_t* oldExts[] = {otvdm_const::kExtBat, otvdm_const::kExtCmd, otvdm_const::kExtPs1};
    for (const wchar_t* oe : oldExts) {
        ec.clear();
        fs::remove(fs::path(targetAppDir) / (std::wstring(otvdm_const::kPreUninstallBaseName) + oe), ec);
    }
    fs::path dst = fs::path(targetAppDir) / (std::wstring(otvdm_const::kPreUninstallBaseName) + ext);
    if (!CopyFileW(resolvedPre.c_str(), dst.c_str(), FALSE)) {
        errorOut = L"Failed to copy pre-uninstall script to " + dst.wstring() +
                   L" (Win32 error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }
    preUninstallDestOut = dst.wstring();
    log(L"Copied pre-uninstall script to: " + preUninstallDestOut);
    return true;
}

bool FinalizeAppInstallation(const AppInstallPlan& app,
                             const std::wstring& appName,
                             const std::wstring& otvdmDir,
                             const std::wstring& hostExe,
                             const std::wstring& targetAppDir,
                             const std::wstring& workDir,
                             const std::wstring& planBaseDir,
                             const std::wstring& isoCopyDirForWrap,
                             const std::vector<IniSectionOverrides>& effectiveOverrides,
                             bool wroteIniBeforeLaunch,
                             const UninstallSnapshot& beforeUninstall,
                             const std::atomic<bool>* cancelFlag,
                             std::wstring& errorOut,
                             EngineLogCallback onLog,
                             const std::wstring& existingPreUninstallDest) {
    auto log = [&](const std::wstring& s) { if (onLog) onLog(s); };

    std::wstring preUninstallDest = existingPreUninstallDest;
    std::error_code ecPre;
    bool alreadyCopied = !preUninstallDest.empty() &&
                         fs::exists(preUninstallDest, ecPre) &&
                         fs::is_regular_file(preUninstallDest, ecPre);
    if (!app.preUninstallScript.empty() && !alreadyCopied) {
        if (!CopyPreUninstallScriptToAppDir(app, targetAppDir, planBaseDir, preUninstallDest, errorOut, onLog)) {
            return false;
        }
    }

    std::vector<std::wstring> wrappedNames;
    if (WrapNewUninstallStringsElevated(beforeUninstall, otvdmDir, &wrappedNames,
                                        isoCopyDirForWrap,
                                        preUninstallDest,
                                        app.preUninstallScriptShowConsole) > 0) {
        for (const auto& wn : wrappedNames) {
            log(L"Enabled UAC elevation for Windows Uninstall entry: " + wn);
        }
    }

    if (!effectiveOverrides.empty() && !app.is32BitWith16BitInstaller && !wroteIniBeforeLaunch) {
        if (!targetAppDir.empty()) {
            std::wstring writtenIni;
            if (!WritePerAppOtvdmIni(otvdmDir, targetAppDir, effectiveOverrides, writtenIni, errorOut)) {
                return false;
            }
            if (!writtenIni.empty()) {
                log(L"Wrote per-application otvdm.ini to: " + writtenIni);
            }
        }
    }

    if (!targetAppDir.empty()) {
        int fixedLnks = Fix16BitShortcutIcons(targetAppDir);
        if (fixedLnks > 0) {
            log(L"Updated " + std::to_wstring(fixedLnks) + L" shortcut icon(s) from 16-bit NE resources.");
        }
    }

    if (!app.postInstallScript.empty()) {
        std::wstring rawPost = Utf8ToWide(app.postInstallScript);
        std::wstring resolvedPost = ResolvePathRelativeToOtvdmDir(planBaseDir, rawPost);
        if (resolvedPost.empty()) resolvedPost = rawPost;
        std::error_code ec;
        if (!fs::exists(resolvedPost, ec) || !fs::is_regular_file(resolvedPost, ec)) {
            errorOut = L"Post-install script not found: " + rawPost;
            return false;
        }
        ScriptEnvContext envCtx;
        envCtx.otvdmDir = otvdmDir;
        envCtx.appName = appName;
        envCtx.appDir = targetAppDir;
        envCtx.sourceDir = workDir;
        envCtx.planDir = planBaseDir;
        std::wstring scriptWorkDir = !targetAppDir.empty() ? targetAppDir : workDir;
        log(L"Running post-install script elevated: " + resolvedPost);
        DWORD scriptExit = 0;
        if (!RunElevatedScript(resolvedPost, scriptWorkDir, app.postInstallScriptShowConsole,
                               envCtx, cancelFlag, scriptExit, errorOut, onLog)) {
            return false;
        }
        if (scriptExit != 0) {
            log(L"Warning: Post-install script exited with code " + std::to_wstring(scriptExit) + L" (continuing).");
        }
    }

    if (!RunPostInstallElevated(app, targetAppDir, hostExe, cancelFlag, errorOut, onLog)) {
        return false;
    }

    return true;
}

static bool ExecuteSingleAppInstallDepth(const OtvdmPlan& plan,
                                         size_t appIndex,
                                         const std::wstring& planBaseDir,
                                         const std::atomic<bool>* cancelFlag,
                                         std::wstring& errorOut,
                                         EngineLogCallback onLog,
                                         EngineProgressCallback onProgress,
                                         int depth) {
    if (depth > otvdm_const::kMaxNestedOtvdmDepth) {
        errorOut = L"Maximum nested .otvdm depth exceeded (possible circular reference).";
        return false;
    }
    if (appIndex >= plan.applications.size()) {
        errorOut = L"Invalid application index.";
        return false;
    }
    auto log = [&](const std::wstring& s) { if (onLog) onLog(s); };
    auto prog = [&](int p) { if (onProgress) onProgress(p); };
    auto isCancelled = [&]() { return cancelFlag && cancelFlag->load(); };

    const AppInstallPlan& appRef = plan.applications[appIndex];
    if (appRef.sourceType == otvdm_const::kSourceOtvdm) {
        std::wstring rawOtvdm = Utf8ToWide(appRef.otvdmPath);
        std::wstring resolvedOtvdm = ResolvePathRelativeToOtvdmDir(planBaseDir, rawOtvdm);
        if (resolvedOtvdm.empty()) {
            errorOut = L"Cannot find referenced .otvdm file: " + rawOtvdm;
            return false;
        }
        log(L"--- Loading nested .otvdm: " + resolvedOtvdm + L" ---");
        OtvdmPlan childPlan;
        std::string loadErr;
        if (!LoadOtvdmPlanFile(resolvedOtvdm, childPlan, loadErr)) {
            errorOut = L"Failed to load nested .otvdm (" + resolvedOtvdm + L"): " + Utf8ToWide(loadErr);
            return false;
        }
        std::wstring childDir = fs::path(resolvedOtvdm).parent_path().wstring();
        const size_t total = childPlan.applications.size();
        for (size_t ci = 0; ci < total; ++ci) {
            if (isCancelled()) {
                errorOut = L"Cancelled by user.";
                return false;
            }
            auto childProg = [&](int p) {
                if (total > 0) prog(static_cast<int>((ci * 100 + p) / total));
            };
            if (!ExecuteSingleAppInstallDepth(childPlan, ci, childDir, cancelFlag, errorOut, onLog, childProg, depth + 1)) {
                return false;
            }
        }
        prog(100);
        return true;
    }

    ExistingInstallInfo existing = DetectExistingInstallation();
    std::wstring otvdmDir = ResolvePlanOtvdmDir(plan, existing);
    std::wstring hostExe = (fs::path(otvdmDir) / (plan.otvdm.hideConsole ? otvdm_const::kExeNoConsole : otvdm_const::kExeConsole)).wstring();
    if (!fs::exists(hostExe)) {
        errorOut = L"OTVDM is not installed at: " + otvdmDir;
        return false;
    }

    const int sliceStart = 0;
    const int sliceSpan = 100;
    size_t i = appIndex;
    {
        const AppInstallPlan& app = plan.applications[i];
        std::wstring appName = app.name.empty() ? (L"App " + std::to_wstring(i + 1)) : Utf8ToWide(app.name);
        log(L"--- Installing application: " + appName + L" ---");

        if (isCancelled()) {
            errorOut = L"Cancelled by user.";
            return false;
        }

        MountedIso mountedIso;
        std::wstring sourceRoot;
        bool isIsoCopy = false;
        std::wstring isoCopyDir;
        std::wstring tempIso2048Path;

        struct IsoCleanup {
            MountedIso& mount;
            bool& cleanupCopy;
            std::wstring& copyDir;
            std::wstring& tempIso;
            ~IsoCleanup() {
                UnmountIsoImage(mount);
                if (cleanupCopy && !copyDir.empty()) {
                    std::error_code ec;
                    fs::remove_all(copyDir, ec);
                }
                if (!tempIso.empty()) {
                    std::error_code ec;
                    fs::remove(tempIso, ec);
                }
            }
        } isoGuard{mountedIso, isIsoCopy, isoCopyDir, tempIso2048Path};

        std::wstring exeToRun;
        std::wstring exeArgs = Utf8ToWide(app.exeArgs);
        std::wstring workDir;

        if (app.sourceType == otvdm_const::kSourceIso) {
            std::wstring rawIso = Utf8ToWide(app.isoPath);
            std::wstring isoPath = ResolvePathRelativeToOtvdmDir(planBaseDir, rawIso);
            if (isoPath.empty()) {
                errorOut = L"Cannot find ISO file: " + rawIso;
                return false;
            }
            std::wstring mode = Utf8ToWide(app.isoMode);
            if (mode != otvdm_const::kIsoModeCopyW) {
                IsoAnalysis isoInfo;
                if (AnalyzeIsoFile(isoPath, isoInfo) && isoInfo.valid && !isoInfo.isStandard2048) {
                    wchar_t tmpBase[MAX_PATH] = {};
                    if (GetTempPathW(MAX_PATH, tmpBase) > 0) {
                        tempIso2048Path = std::wstring(tmpBase) + L"otvdm-temp2048-" +
                                          std::to_wstring(GetCurrentProcessId()) + L"-" +
                                          std::to_wstring(GetTickCount64()) + L".iso";
                        log(L"Non-standard ISO detected (" + isoInfo.description +
                            L"). Creating temporary 2048-byte ISO...");
                        int lastConvDecile = -1;
                        auto convProg = [&](int isoPct) {
                            if (isoPct / 10 != lastConvDecile || isoPct == 100) {
                                lastConvDecile = isoPct / 10;
                                log(L"Converting ISO to 2048-byte: " + std::to_wstring(isoPct) + L"%");
                            }
                            prog(sliceStart + (isoPct * sliceSpan) / 200);
                        };
                        if (!ConvertIsoToStandard2048(isoPath, tempIso2048Path, errorOut, convProg)) {
                            return false;
                        }
                        isoPath = tempIso2048Path;
                    }
                }
            }
            isoCopyDir = Utf8ToWide(app.isoCopyDir);
            if (mode == otvdm_const::kIsoModeCopyW && isoCopyDir.empty()) {
                isoCopyDir = SuggestIsoCopyDir(otvdmDir, appName);
            }
            isIsoCopy = (mode == otvdm_const::kIsoModeCopyW && app.cleanupIsoCopy);

            log(L"Preparing ISO (" + mode + L"): " + isoPath);
            int lastCopyDecile = -1;
            auto isoProg = [&](int isoPct) {
                if (mode == otvdm_const::kIsoModeCopyW) {
                    if (isoPct / 10 != lastCopyDecile || isoPct == 100) {
                        lastCopyDecile = isoPct / 10;
                        log(L"Copying ISO: " + std::to_wstring(isoPct) + L"%");
                    }
                    prog(sliceStart + (isoPct * sliceSpan) / 200);
                }
            };
            if (!PrepareIsoSource(isoPath, mode, isoCopyDir, mountedIso, sourceRoot, errorOut, isoProg)) {
                return false;
            }
            workDir = sourceRoot;

            if (app.useAutorun || app.exePath.empty()) {
                AutorunCommand autoCmd = DetectInstallerInDirectory(sourceRoot);
                if (!autoCmd.found && app.exePath.empty()) {
                    errorOut = L"Could not detect AUTORUN.INF or SETUP.EXE in ISO for " + appName;
                    return false;
                }
                if (autoCmd.found) {
                    exeToRun = (fs::path(sourceRoot) / autoCmd.exeRelativePath).wstring();
                    if (exeArgs.empty()) exeArgs = autoCmd.arguments;
                } else {
                    exeToRun = (fs::path(sourceRoot) / Utf8ToWide(app.exePath)).wstring();
                }
            } else {
                exeToRun = (fs::path(sourceRoot) / Utf8ToWide(app.exePath)).wstring();
            }
        } else {
            std::wstring rawExe = Utf8ToWide(app.exePath);
            exeToRun = ResolvePathRelativeToOtvdmDir(planBaseDir, rawExe);
            if (exeToRun.empty()) {
                errorOut = L"Cannot find installer executable: " + rawExe;
                return false;
            }
            workDir = fs::path(exeToRun).parent_path().wstring();
        }

        auto watchRoots = GetDefaultInstallWatchRoots(otvdmDir);
        DirectorySnapshot beforeSnap = CaptureDirectorySnapshot(watchRoots);
        UninstallSnapshot beforeUninstall = CaptureUninstallSnapshot();

        std::vector<IniSectionOverrides> effectiveOverrides = app.perAppIniOverrides;
        if (app.is32BitWith16BitInstaller) {
            EnsureWinDirEnvFor32BitApp(effectiveOverrides);
        }

        std::wstring targetAppDir = Utf8ToWide(app.targetDir);
        bool wroteIniBeforeLaunch = false;
        ScopedAppIniLaunch scopedIni;
        if (!effectiveOverrides.empty()) {
            if (!app.is32BitWith16BitInstaller && !targetAppDir.empty()) {
                std::wstring writtenIni;
                if (!WritePerAppOtvdmIni(otvdmDir, targetAppDir, effectiveOverrides, writtenIni, errorOut)) {
                    return false;
                }
                if (!writtenIni.empty()) {
                    log(L"Wrote per-application otvdm.ini to: " + writtenIni);
                    scopedIni.ActivateExisting(writtenIni);
                    wroteIniBeforeLaunch = true;
                }
            } else if (!scopedIni.Activate(otvdmDir, effectiveOverrides, errorOut)) {
                return false;
            }
        }

        std::wstring preUninstallDest;
        {
            std::error_code ecDir;
            if (!app.preUninstallScript.empty() && !targetAppDir.empty() &&
                fs::exists(targetAppDir, ecDir) && fs::is_directory(targetAppDir, ecDir)) {
                if (!CopyPreUninstallScriptToAppDir(app, targetAppDir, planBaseDir, preUninstallDest, errorOut, onLog)) {
                    return false;
                }
            }
        }

        std::wstring launchArgs;
        if (scopedIni.active()) {
            launchArgs += scopedIni.cliArg() + L" ";
            log(L"Using custom app otvdm.ini for installer: " + scopedIni.iniPath());
        }
        launchArgs += L"\"" + exeToRun + L"\"";
        if (!exeArgs.empty()) launchArgs += L" " + exeArgs;

        log(L"Launching under OTVDM: " + exeToRun);
        WatchedJob job;
        if (!job.Launch(hostExe, launchArgs, workDir, errorOut)) {
            return false;
        }

        if (!app.steps.empty()) {
            UiReplayer replayer;
            if (!replayer.Replay(job, app.steps, errorOut, onLog, cancelFlag)) {
                job.TerminateAll();
                if (targetAppDir.empty()) {
                    auto newDirs = FindNewAppDirectories(watchRoots, beforeSnap, true);
                    if (!newDirs.empty()) targetAppDir = newDirs.front();
                }
                std::error_code ecDir;
                if (!app.preUninstallScript.empty() && !targetAppDir.empty() &&
                    fs::exists(targetAppDir, ecDir) && fs::is_directory(targetAppDir, ecDir)) {
                    std::error_code ecPre;
                    if (preUninstallDest.empty() || !fs::exists(preUninstallDest, ecPre)) {
                        std::wstring ignoreErr;
                        CopyPreUninstallScriptToAppDir(app, targetAppDir, planBaseDir, preUninstallDest, ignoreErr, onLog);
                    }
                }
                WrapNewUninstallStringsElevated(beforeUninstall, otvdmDir, nullptr,
                                                isIsoCopy ? isoCopyDir : L"",
                                                preUninstallDest,
                                                app.preUninstallScriptShowConsole);
                return false;
            }
        }

        log(L"Waiting for application installer to exit...");
        while (!job.WaitForAllExit(150)) {
            if (isCancelled()) {
                log(L"Aborting " + appName + L" and unwinding partial install...");
                job.TerminateAll();
                auto partialDirs = FindNewAppDirectories(watchRoots, beforeSnap, true);
                for (const auto& pd : partialDirs) {
                    if (IsSafeAppInstallDir(pd, otvdmDir)) {
                        std::error_code ec;
                        fs::remove_all(pd, ec);
                        log(L"Removed partial folder: " + pd);
                    }
                }
                if (isIsoCopy && !isoCopyDir.empty() && IsSafeAppInstallDir(isoCopyDir, otvdmDir)) {
                    std::error_code ec;
                    fs::remove_all(isoCopyDir, ec);
                }
                errorOut = L"Cancelled by user.";
                return false;
            }
        }

        if (targetAppDir.empty()) {
            auto newDirs = FindNewAppDirectories(watchRoots, beforeSnap, true);
            if (!newDirs.empty()) targetAppDir = newDirs.front();
        }

        if (!FinalizeAppInstallation(app, appName, otvdmDir, hostExe, targetAppDir, workDir,
                                     planBaseDir, isIsoCopy ? isoCopyDir : L"",
                                     effectiveOverrides, wroteIniBeforeLaunch,
                                     beforeUninstall, cancelFlag, errorOut, onLog, preUninstallDest)) {
            return false;
        }

        prog(100);
    }
    return true;
}

bool ExecuteSingleAppInstall(const OtvdmPlan& plan,
                             size_t appIndex,
                             const std::wstring& planBaseDir,
                             const std::atomic<bool>* cancelFlag,
                             std::wstring& errorOut,
                             EngineLogCallback onLog,
                             EngineProgressCallback onProgress) {
    return ExecuteSingleAppInstallDepth(plan, appIndex, planBaseDir, cancelFlag, errorOut, onLog, onProgress, 0);
}

bool ExecuteOtvdmPlan(const OtvdmPlan& plan,
                      const std::wstring& planBaseDir,
                      std::wstring& summaryOut,
                      std::wstring& errorOut,
                      EngineLogCallback onLog,
                      EngineProgressCallback onProgress) {
    auto prog = [&](int p) { if (onProgress) onProgress(p); };

    ExistingInstallInfo existing = DetectExistingInstallation();
    bool isPermInstall = (plan.otvdm.action != otvdm_const::kActionSkip);
    if (!isPermInstall && !plan.applications.empty() && !existing.isInstalled) {
        errorOut = L"OTVDM is not installed. OTVDM must already be installed or included in the installation plan before installing 16-bit applications.";
        return false;
    }

    if (isPermInstall || !plan.mainIniOverrides.empty() || plan.applications.empty()) {
        prog(5);
        if (!ExecuteOtvdmStep(plan, planBaseDir, errorOut, onLog)) {
            return false;
        }
        prog(isPermInstall ? 25 : 10);
    } else {
        prog(0);
    }

    const size_t appCount = plan.applications.size();
    const int basePct = isPermInstall ? 25 : 0;

    for (size_t i = 0; i < appCount; ++i) {
        const int sliceStart = basePct + static_cast<int>((i * (100 - basePct)) / appCount);
        const int sliceSpan = static_cast<int>((100 - basePct) / appCount);
        auto appProg = [&](int p) {
            prog(sliceStart + (p * sliceSpan) / 100);
        };
        if (!ExecuteSingleAppInstall(plan, i, planBaseDir, nullptr, errorOut, onLog, appProg)) {
            return false;
        }
        prog(basePct + static_cast<int>(((i + 1) * (100 - basePct)) / appCount));
    }

    prog(100);
    std::wostringstream sum;
    sum << L"Completed OTVDM v" << OTVDM_VERSION_WSTR << L" setup";
    if (appCount > 0) {
        sum << L" and installed " << appCount << L" application(s)";
    }
    sum << L".";
    summaryOut = sum.str();
    return true;
}
