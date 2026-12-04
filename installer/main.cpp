#include "ini_merge.h"
#include "registry.h"
#include "resource.h"

#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

namespace fs = std::filesystem;

#ifndef OTVDM_VERSION_WSTR
#define OTVDM_VERSION_WSTR L"1.0.0"
#endif

namespace {

struct Options {
    enum class Mode { Gui, Install, Uninstall, Help };
    Mode mode = Mode::Gui;
    bool silent = false;
    std::wstring installDir;
    bool hideConsole = true;
    bool hideConsoleExplicit = false;
    bool mergeIni = true;
    bool preserveWindows = true;
    bool createShortcuts = true;
    bool deleteFilesOnUninstall = true;
    std::wstring explicitOldIni;
};

std::wstring GetSelfPath() {
    wchar_t buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::wstring(buf, len);
}

std::wstring GetDefaultInstallDir() {
    wchar_t progFiles[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAM_FILESX86, nullptr, SHGFP_TYPE_CURRENT, progFiles))) {
        return std::wstring(progFiles) + L"\\otvdm";
    }
    return L"C:\\otvdm";
}

std::wstring GetStartMenuFolder() {
    wchar_t programs[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_COMMON_PROGRAMS, nullptr, SHGFP_TYPE_CURRENT, programs))) {
        return std::wstring(programs) + L"\\OTVDM";
    }
    return L"";
}

bool CreateShortcut(const std::wstring& lnkPath,
                    const std::wstring& targetPath,
                    const std::wstring& args,
                    const std::wstring& workDir,
                    const std::wstring& desc) {
    IShellLinkW* psl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&psl));
    if (FAILED(hr) || !psl) return false;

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

    // Prefer built-in Windows 10/11 tar.exe
    DWORD exitCode = 1;
    std::wstring tarCmd = L"tar.exe -xf \"" + zipPath + L"\" -C \"" + destDir + L"\"";
    if (RunHiddenProcess(tarCmd, exitCode) && exitCode == 0) {
        return true;
    }

    // Fallback to PowerShell Expand-Archive
    std::wstring psCmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath '" +
                         zipPath + L"' -DestinationPath '" + destDir + L"' -Force\"";
    if (RunHiddenProcess(psCmd, exitCode) && exitCode == 0) {
        return true;
    }

    errorOut = L"Failed to extract payload archive (tar.exe / PowerShell Expand-Archive failed).";
    return false;
}

bool PreparePayloadDirectory(std::wstring& outStageDir,
                             bool& outIsTempStage,
                             std::wstring& outTempRootToClean,
                             std::wstring& errorOut) {
    outIsTempStage = false;
    outTempRootToClean.clear();

    // 1. Check embedded RCDATA payload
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
        std::wstring tempRoot = std::wstring(tempBase) + L"otvdm-setup-" + std::to_wstring(GetCurrentProcessId());
        std::wstring zipPath = tempRoot + L"\\payload.zip";
        std::wstring stageDir = tempRoot + L"\\stage";

        std::error_code ec;
        fs::create_directories(tempRoot, ec);
        {
            std::ofstream out(zipPath.c_str(), std::ios::binary | std::ios::trunc);
            if (!out) {
                errorOut = L"Failed to write temporary payload archive.";
                return false;
            }
            out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
            if (!out.good()) {
                errorOut = L"Failed to flush temporary payload archive.";
                return false;
            }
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

    // 2. Fallback: adjacent otvdm.exe or otvdm-v*.zip next to otvdm-setup.exe
    fs::path selfDir = fs::path(GetSelfPath()).parent_path();
    if (fs::exists(selfDir / L"otvdm.exe") && fs::exists(selfDir / L"otvdmw.exe")) {
        outStageDir = selfDir.wstring();
        return true;
    }

    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(selfDir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::wstring name = entry.path().filename().wstring();
        if (_wcsnicmp(name.c_str(), L"otvdm", 5) == 0 &&
            entry.path().extension() == L".zip") {
            wchar_t tempBase[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, tempBase);
            std::wstring tempRoot = std::wstring(tempBase) + L"otvdm-setup-" + std::to_wstring(GetCurrentProcessId());
            std::wstring stageDir = tempRoot + L"\\stage";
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

    errorOut = L"No installation payload found (no embedded zip, adjacent otvdm*.zip, or otvdm.exe).";
    return false;
}

bool IsPreservedWindowsUserFile(const fs::path& relPath) {
    std::wstring s = relPath.wstring();
    for (wchar_t& ch : s) {
        if (ch == L'/') ch = L'\\';
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return s == L"windows\\win.ini" ||
           s == L"windows\\system.ini" ||
           s == L"windows\\system\\midimap.cfg";
}

bool PerformInstall(const Options& opts,
                    const ExistingInstallInfo& existing,
                    HWND hProgressStatic,
                    std::wstring& summaryOut,
                    std::wstring& errorOut) {
    auto setStatus = [&](const std::wstring& msg) {
        if (hProgressStatic) {
            SetWindowTextW(hProgressStatic, msg.c_str());
            UpdateWindow(hProgressStatic);
        }
    };

    if (opts.installDir.empty()) {
        errorOut = L"Install folder cannot be empty.";
        return false;
    }

    setStatus(L"Preparing installation files...");
    std::wstring stageDir;
    bool isTempStage = false;
    std::wstring tempRoot;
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

    // Determine source otvdm.ini for smart merge before modifying target files
    fs::path oldIniPath;
    if (!opts.explicitOldIni.empty() && fs::exists(opts.explicitOldIni)) {
        oldIniPath = opts.explicitOldIni;
    } else if (fs::exists(targetRoot / L"otvdm.ini")) {
        oldIniPath = targetRoot / L"otvdm.ini";
    } else if (existing.isInstalled && !existing.installDir.empty() &&
               fs::exists(fs::path(existing.installDir) / L"otvdm.ini")) {
        oldIniPath = fs::path(existing.installDir) / L"otvdm.ini";
    }

    std::error_code ec;
    fs::create_directories(targetRoot, ec);
    if (ec) {
        errorOut = L"Failed to create install folder: " + targetRoot.wstring();
        return false;
    }

    setStatus(L"Copying OTVDM files...");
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

        // Skip otvdm.ini here; we handle it with smart merge below.
        if (_wcsicmp(rel.wstring().c_str(), L"otvdm.ini") == 0) {
            continue;
        }

        // Preserve user Win16 INI / MIDI config files if requested
        if (opts.preserveWindows && IsPreservedWindowsUserFile(rel) && fs::exists(dst)) {
            continue;
        }

        fs::create_directories(dst.parent_path(), ec);
        fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            errorOut = L"Failed to copy file: " + dst.wstring() + L"\nMake sure no 16-bit apps or otvdm processes are currently running.";
            return false;
        }
    }

    // Handle otvdm.ini (smart merge or fresh copy with backup)
    setStatus(L"Configuring otvdm.ini...");
    fs::path stagedIni = stageRoot / L"otvdm.ini";
    fs::path targetIni = targetRoot / L"otvdm.ini";
    IniMergeStats mergeStats;
    bool didMerge = false;

    if (fs::exists(stagedIni)) {
        if (!oldIniPath.empty() && fs::exists(oldIniPath)) {
            fs::path backupIni = targetRoot / L"otvdm.ini.bak";
            fs::copy_file(oldIniPath, backupIni, fs::copy_options::overwrite_existing, ec);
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
    }

    // Copy uninstaller into install folder for Apps & Features
    fs::path selfPath = GetSelfPath();
    fs::path installedSetup = targetRoot / L"otvdm-setup.exe";
    if (!fs::equivalent(selfPath, installedSetup, ec)) {
        fs::copy_file(selfPath, installedSetup, fs::copy_options::overwrite_existing, ec);
    }

    // Register Windows NtVdm64 + Uninstall
    setStatus(L"Registering Windows 16-bit integration...");
    if (!InstallRegistryIntegration(targetRoot.wstring(), opts.hideConsole, OTVDM_VERSION_WSTR,
                                    installedSetup.wstring(), errorOut)) {
        return false;
    }

    // Create Start Menu shortcuts
    if (opts.createShortcuts) {
        std::wstring smDir = GetStartMenuFolder();
        if (!smDir.empty()) {
            fs::create_directories(smDir, ec);
            CreateShortcut(smDir + L"\\OTVDM Configuration (otvdm.ini).lnk",
                           targetIni.wstring(), L"", targetRoot.wstring(),
                           L"Edit OTVDM configuration");
            CreateShortcut(smDir + L"\\OTVDM README.lnk",
                           (targetRoot / L"README.txt").wstring(), L"", targetRoot.wstring(),
                           L"OTVDM Documentation");
            CreateShortcut(smDir + L"\\Uninstall OTVDM.lnk",
                           installedSetup.wstring(), L"/uninstall", targetRoot.wstring(),
                           L"Uninstall OTVDM");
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
        if (mergeStats.addedSections > 0) {
            sum << L", " << mergeStats.addedSections << L" custom section(s)";
        }
        sum << L" (backup saved to otvdm.ini.bak).";
    }
    summaryOut = sum.str();
    setStatus(L"Installation complete.");
    return true;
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

bool PerformUninstall(const Options& opts,
                      const ExistingInstallInfo& existing,
                      HWND hProgressStatic,
                      bool& outScheduledSelfDelete,
                      std::wstring& summaryOut,
                      std::wstring& errorOut) {
    outScheduledSelfDelete = false;
    auto setStatus = [&](const std::wstring& msg) {
        if (hProgressStatic) {
            SetWindowTextW(hProgressStatic, msg.c_str());
            UpdateWindow(hProgressStatic);
        }
    };

    setStatus(L"Removing Windows registry integration...");
    if (!UninstallRegistryIntegration(errorOut)) {
        return false;
    }

    // Remove Start Menu shortcuts
    std::error_code ec;
    std::wstring smDir = GetStartMenuFolder();
    if (!smDir.empty() && fs::exists(smDir, ec)) {
        fs::remove_all(smDir, ec);
    }

    std::wstring targetDir = !opts.installDir.empty() ? opts.installDir : existing.installDir;
    if (opts.deleteFilesOnUninstall && !targetDir.empty() && fs::exists(targetDir, ec)) {
        setStatus(L"Removing installed files...");
        fs::path selfPath = GetSelfPath();
        fs::path dirPath(targetDir);

        bool runningFromTarget = false;
        // Delete contents except ourselves if running from inside targetDir
        for (const auto& entry : fs::directory_iterator(dirPath, ec)) {
            if (fs::equivalent(entry.path(), selfPath, ec)) {
                runningFromTarget = true;
                continue;
            }
            fs::remove_all(entry.path(), ec);
        }

        if (runningFromTarget) {
            ScheduleSelfDelete(selfPath.wstring(), dirPath.wstring());
            outScheduledSelfDelete = true;
        } else {
            fs::remove(dirPath, ec);
        }
    }

    std::wostringstream sum;
    sum << L"OTVDM Windows integration has been uninstalled.";
    if (opts.deleteFilesOnUninstall && !targetDir.empty()) {
        sum << L"\nFiles in " << targetDir << L" were removed.";
    } else if (!targetDir.empty()) {
        sum << L"\nFiles in " << targetDir << L" were preserved.";
    }
    summaryOut = sum.str();
    setStatus(L"Uninstall complete.");
    return true;
}

// GUI state
struct GuiState {
    ExistingInstallInfo existing;
    Options opts;
};

void RefreshGuiStatus(HWND hDlg, GuiState* state) {
    state->existing = DetectExistingInstallation();
    std::wstring statusText;
    if (state->existing.isInstalled) {
        statusText = L"Installed";
        if (!state->existing.version.empty()) {
            statusText += L" (v" + state->existing.version + L")";
        }
        if (!state->existing.installDir.empty()) {
            statusText += L" at:\n" + state->existing.installDir;
        }
    } else {
        statusText = L"OTVDM is not currently installed on this system.";
    }
    SetDlgItemTextW(hDlg, IDC_STATIC_STATUS, statusText.c_str());
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_UNINSTALL), state->existing.isInstalled ? TRUE : FALSE);
}

void BrowseForFolder(HWND hDlg) {
    BROWSEINFOW bi = {};
    bi.hwndOwner = hDlg;
    bi.lpszTitle = L"Select OTVDM installation folder:";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t path[MAX_PATH] = {};
        if (SHGetPathFromIDListW(pidl, path)) {
            SetDlgItemTextW(hDlg, IDC_EDIT_DIR, path);
        }
        CoTaskMemFree(pidl);
    }
}

INT_PTR CALLBACK InstallerDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    GuiState* state = reinterpret_cast<GuiState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        state = reinterpret_cast<GuiState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

        RefreshGuiStatus(hDlg, state);

        std::wstring initialDir = state->opts.installDir;
        if (initialDir.empty()) {
            initialDir = (state->existing.isInstalled && !state->existing.installDir.empty())
                             ? state->existing.installDir
                             : GetDefaultInstallDir();
        }
        SetDlgItemTextW(hDlg, IDC_EDIT_DIR, initialDir.c_str());

        bool hideConsole = state->opts.hideConsoleExplicit
                               ? state->opts.hideConsole
                               : (state->existing.isInstalled ? state->existing.hideConsole : true);
        CheckDlgButton(hDlg, IDC_CHK_HIDE_CONSOLE, hideConsole ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_CHK_MERGE_INI, state->opts.mergeIni ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_CHK_PRESERVE_WIN, state->opts.preserveWindows ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_CHK_SHORTCUTS, state->opts.createShortcuts ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_CHK_DELETE_FILES, state->opts.deleteFilesOnUninstall ? BST_CHECKED : BST_UNCHECKED);
        return TRUE;
    }

    case WM_COMMAND: {
        WORD id = LOWORD(wParam);
        if (id == IDC_BTN_BROWSE) {
            BrowseForFolder(hDlg);
            return TRUE;
        }
        if (id == IDC_BTN_INSTALL) {
            wchar_t dirBuf[MAX_PATH] = {};
            GetDlgItemTextW(hDlg, IDC_EDIT_DIR, dirBuf, MAX_PATH);
            state->opts.installDir = dirBuf;
            state->opts.hideConsole = (IsDlgButtonChecked(hDlg, IDC_CHK_HIDE_CONSOLE) == BST_CHECKED);
            state->opts.mergeIni = (IsDlgButtonChecked(hDlg, IDC_CHK_MERGE_INI) == BST_CHECKED);
            state->opts.preserveWindows = (IsDlgButtonChecked(hDlg, IDC_CHK_PRESERVE_WIN) == BST_CHECKED);
            state->opts.createShortcuts = (IsDlgButtonChecked(hDlg, IDC_CHK_SHORTCUTS) == BST_CHECKED);

            std::wstring summary, err;
            if (PerformInstall(state->opts, state->existing, GetDlgItem(hDlg, IDC_STATIC_PROGRESS), summary, err)) {
                RefreshGuiStatus(hDlg, state);
                MessageBoxW(hDlg, summary.c_str(), L"OTVDM Setup", MB_OK | MB_ICONINFORMATION);
            } else {
                SetDlgItemTextW(hDlg, IDC_STATIC_PROGRESS, L"Installation failed.");
                MessageBoxW(hDlg, err.c_str(), L"OTVDM Setup Error", MB_OK | MB_ICONERROR);
            }
            return TRUE;
        }
        if (id == IDC_BTN_UNINSTALL) {
            wchar_t dirBuf[MAX_PATH] = {};
            GetDlgItemTextW(hDlg, IDC_EDIT_DIR, dirBuf, MAX_PATH);
            state->opts.installDir = state->existing.installDir.empty() ? std::wstring(dirBuf) : state->existing.installDir;
            state->opts.deleteFilesOnUninstall = (IsDlgButtonChecked(hDlg, IDC_CHK_DELETE_FILES) == BST_CHECKED);

            std::wstring confirm = L"Uninstall OTVDM Windows integration";
            if (state->opts.deleteFilesOnUninstall && !state->opts.installDir.empty()) {
                confirm += L" and delete files in:\n" + state->opts.installDir;
            }
            confirm += L"?";
            if (MessageBoxW(hDlg, confirm.c_str(), L"Confirm Uninstall", MB_YESNO | MB_ICONQUESTION) != IDYES) {
                return TRUE;
            }

            bool scheduledSelfDelete = false;
            std::wstring summary, err;
            if (PerformUninstall(state->opts, state->existing, GetDlgItem(hDlg, IDC_STATIC_PROGRESS),
                                 scheduledSelfDelete, summary, err)) {
                MessageBoxW(hDlg, summary.c_str(), L"OTVDM Uninstall", MB_OK | MB_ICONINFORMATION);
                if (scheduledSelfDelete) {
                    EndDialog(hDlg, IDOK);
                } else {
                    RefreshGuiStatus(hDlg, state);
                }
            } else {
                SetDlgItemTextW(hDlg, IDC_STATIC_PROGRESS, L"Uninstall failed.");
                MessageBoxW(hDlg, err.c_str(), L"OTVDM Uninstall Error", MB_OK | MB_ICONERROR);
            }
            return TRUE;
        }
        if (id == IDC_BTN_CLOSE || id == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

Options ParseCommandLine() {
    Options opts;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return opts;

    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (_wcsicmp(arg.c_str(), L"/install") == 0 || _wcsicmp(arg.c_str(), L"-install") == 0) {
            opts.mode = Options::Mode::Install;
        } else if (_wcsicmp(arg.c_str(), L"/uninstall") == 0 || _wcsicmp(arg.c_str(), L"-uninstall") == 0) {
            opts.mode = Options::Mode::Uninstall;
        } else if (_wcsicmp(arg.c_str(), L"/silent") == 0 || _wcsicmp(arg.c_str(), L"/quiet") == 0 ||
                   _wcsicmp(arg.c_str(), L"/S") == 0) {
            opts.silent = true;
        } else if (_wcsicmp(arg.c_str(), L"/console") == 0) {
            opts.hideConsole = false;
            opts.hideConsoleExplicit = true;
        } else if (_wcsicmp(arg.c_str(), L"/noconsole") == 0) {
            opts.hideConsole = true;
            opts.hideConsoleExplicit = true;
        } else if (_wcsicmp(arg.c_str(), L"/nomerge") == 0) {
            opts.mergeIni = false;
        } else if (_wcsicmp(arg.c_str(), L"/nopreservewin") == 0) {
            opts.preserveWindows = false;
        } else if (_wcsicmp(arg.c_str(), L"/noshortcuts") == 0) {
            opts.createShortcuts = false;
        } else if (_wcsicmp(arg.c_str(), L"/keepfiles") == 0) {
            opts.deleteFilesOnUninstall = false;
        } else if (_wcsnicmp(arg.c_str(), L"/dir=", 5) == 0) {
            opts.installDir = arg.substr(5);
        } else if (_wcsnicmp(arg.c_str(), L"/ini=", 5) == 0) {
            opts.explicitOldIni = arg.substr(5);
        } else if (_wcsicmp(arg.c_str(), L"/?") == 0 || _wcsicmp(arg.c_str(), L"/help") == 0 ||
                   _wcsicmp(arg.c_str(), L"--help") == 0) {
            opts.mode = Options::Mode::Help;
        }
    }
    LocalFree(argv);
    return opts;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    Options opts = ParseCommandLine();
    ExistingInstallInfo existing = DetectExistingInstallation();

    if (opts.mode == Options::Mode::Help) {
        const wchar_t* helpText =
            L"OTVDM Setup Usage:\n\n"
            L"  otvdm-setup.exe [options]\n\n"
            L"Options:\n"
            L"  /install          Install or upgrade OTVDM\n"
            L"  /uninstall        Uninstall existing OTVDM installation\n"
            L"  /silent           Run without UI prompts\n"
            L"  /dir=<path>       Target installation directory\n"
            L"  /noconsole        Use otvdmw.exe (hide console, default)\n"
            L"  /console          Use otvdm.exe (show console)\n"
            L"  /nomerge          Overwrite otvdm.ini instead of merging\n"
            L"  /ini=<path>       Explicit old otvdm.ini path to merge from\n"
            L"  /nopreservewin    Overwrite WINDOWS\\WIN.INI and SYSTEM.INI\n"
            L"  /noshortcuts      Skip Start Menu shortcuts\n"
            L"  /keepfiles        Keep installed files during /uninstall\n";
        MessageBoxW(nullptr, helpText, L"OTVDM Setup Help", MB_OK | MB_ICONINFORMATION);
        CoUninitialize();
        return 0;
    }

    if (opts.mode == Options::Mode::Install) {
        if (opts.installDir.empty()) {
            opts.installDir = (existing.isInstalled && !existing.installDir.empty())
                                  ? existing.installDir
                                  : GetDefaultInstallDir();
        }
        if (!opts.hideConsoleExplicit && existing.isInstalled) {
            opts.hideConsole = existing.hideConsole;
        }
        std::wstring summary, err;
        bool ok = PerformInstall(opts, existing, nullptr, summary, err);
        if (!opts.silent) {
            MessageBoxW(nullptr, ok ? summary.c_str() : err.c_str(),
                        L"OTVDM Setup", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
        }
        CoUninitialize();
        return ok ? 0 : 1;
    }

    if (opts.mode == Options::Mode::Uninstall) {
        if (!opts.silent) {
            if (MessageBoxW(nullptr, L"Uninstall OTVDM from this system?", L"OTVDM Uninstall",
                            MB_YESNO | MB_ICONQUESTION) != IDYES) {
                CoUninitialize();
                return 0;
            }
        }
        bool scheduledSelfDelete = false;
        std::wstring summary, err;
        bool ok = PerformUninstall(opts, existing, nullptr, scheduledSelfDelete, summary, err);
        if (!opts.silent) {
            MessageBoxW(nullptr, ok ? summary.c_str() : err.c_str(),
                        L"OTVDM Uninstall", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
        }
        CoUninitialize();
        return ok ? 0 : 1;
    }

    GuiState state;
    state.existing = existing;
    state.opts = opts;
    DialogBoxParamW(hInstance, MAKEINTRESOURCEW(IDD_INSTALLER), nullptr,
                    InstallerDlgProc, reinterpret_cast<LPARAM>(&state));

    CoUninitialize();
    return 0;
}
