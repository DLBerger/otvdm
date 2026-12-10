#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

static const wchar_t* SkipArg0(const wchar_t* cmd) {
    if (!cmd) return L"";
    if (*cmd == L'"') {
        ++cmd;
        while (*cmd && *cmd != L'"') ++cmd;
        if (*cmd == L'"') ++cmd;
    } else {
        while (*cmd && *cmd != L' ' && *cmd != L'\t') ++cmd;
    }
    while (*cmd == L' ' || *cmd == L'\t') ++cmd;
    return cmd;
}

static BOOL TryLaunchNotepadCandidate(const wchar_t* exePath, const wchar_t* args, int nCmdShow) {
    if (!exePath || !exePath[0]) return FALSE;
    if (GetFileAttributesW(exePath) == INVALID_FILE_ATTRIBUTES) return FALSE;

    size_t exeLen = (size_t)lstrlenW(exePath);
    size_t argsLen = args ? (size_t)lstrlenW(args) : 0;
    size_t cmdBufLen = exeLen + argsLen + 8;
    wchar_t* fullCmd = (wchar_t*)HeapAlloc(GetProcessHeap(), 0, cmdBufLen * sizeof(wchar_t));
    if (fullCmd) {
        lstrcpyW(fullCmd, L"\"");
        lstrcatW(fullCmd, exePath);
        lstrcatW(fullCmd, L"\"");
        if (argsLen > 0) {
            lstrcatW(fullCmd, L" ");
            lstrcatW(fullCmd, args);
        }

        STARTUPINFOW si = {0};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = (WORD)nCmdShow;
        PROCESS_INFORMATION pi = {0};

        BOOL ok = CreateProcessW(exePath, fullCmd, NULL, NULL, FALSE,
                                 0, NULL, NULL, &si, &pi);
        HeapFree(GetProcessHeap(), 0, fullCmd);
        if (ok) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return TRUE;
        }
    }

    // Fallback for Windows 11 Store App Execution Aliases (reparse points) where CreateProcessW fails.
    SHELLEXECUTEINFOW sei = {0};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"open";
    sei.lpFile = exePath;
    sei.lpParameters = (args && args[0]) ? args : NULL;
    sei.nShow = nCmdShow;
    return ShellExecuteExW(&sei);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR lpCmdLine, int nCmdShow) {
    (void)hInst;
    (void)hPrev;
    (void)lpCmdLine;

    const wchar_t* args = SkipArg0(GetCommandLineW());

    wchar_t winDir[MAX_PATH] = {0};
    UINT winLen = GetSystemWindowsDirectoryW(winDir, MAX_PATH);
    if (winLen == 0 || winLen >= MAX_PATH) {
        winLen = GetWindowsDirectoryW(winDir, MAX_PATH);
    }

    wchar_t sysDir[MAX_PATH] = {0};
    UINT sysLen = GetSystemDirectoryW(sysDir, MAX_PATH);

    BOOL isWow64 = FALSE;
    IsWow64Process(GetCurrentProcess(), &isWow64);

    wchar_t cand[MAX_PATH] = {0};

    // 1. Native 64-bit System32\notepad.exe via Sysnative when running under WOW64 (Windows 11)
    if (isWow64 && winLen > 0 && winLen < MAX_PATH - 24) {
        lstrcpyW(cand, winDir);
        lstrcatW(cand, L"\\Sysnative\\notepad.exe");
        if (TryLaunchNotepadCandidate(cand, args, nCmdShow)) return 0;
    }

    // 2. Windows\notepad.exe
    if (winLen > 0 && winLen < MAX_PATH - 16) {
        lstrcpyW(cand, winDir);
        lstrcatW(cand, L"\\notepad.exe");
        if (TryLaunchNotepadCandidate(cand, args, nCmdShow)) return 0;
    }

    // 3. System32 / SysWOW64 notepad.exe
    if (sysLen > 0 && sysLen < MAX_PATH - 16) {
        lstrcpyW(cand, sysDir);
        lstrcatW(cand, L"\\notepad.exe");
        if (TryLaunchNotepadCandidate(cand, args, nCmdShow)) return 0;
    }

    // 4. Windows 11 Store Notepad App Execution Alias
    wchar_t localApp[MAX_PATH] = {0};
    DWORD localLen = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
    if (localLen > 0 && localLen < MAX_PATH - 36) {
        lstrcpyW(cand, localApp);
        lstrcatW(cand, L"\\Microsoft\\WindowsApps\\notepad.exe");
        if (TryLaunchNotepadCandidate(cand, args, nCmdShow)) return 0;
    }

    // 5. Last resort: open the target document directly via ShellExecuteW
    if (args && args[0]) {
        SHELLEXECUTEINFOW sei = {0};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_FLAG_NO_UI;
        sei.lpVerb = L"open";
        sei.lpFile = args;
        sei.nShow = nCmdShow;
        if (ShellExecuteExW(&sei)) return 0;
    }

    return 1;
}
