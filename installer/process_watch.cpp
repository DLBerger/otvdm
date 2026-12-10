#include "process_watch.h"

#include <algorithm>
#include <cwctype>
#include <filesystem>

namespace fs = std::filesystem;

namespace {

std::wstring ToLowerW(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return s;
}

bool ContainsExeRecursive(const fs::path& dir, int maxDepth = 2) {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (entry.is_regular_file()) {
            std::wstring ext = ToLowerW(entry.path().extension().wstring());
            if (ext == L".exe") return true;
        } else if (entry.is_directory() && maxDepth > 0) {
            if (ContainsExeRecursive(entry.path(), maxDepth - 1)) return true;
        }
    }
    return false;
}

} // namespace

WatchedJob::~WatchedJob() {
    CloseHandles();
}

bool WatchedJob::Launch(const std::wstring& exePath,
                        const std::wstring& args,
                        const std::wstring& workingDir,
                        std::wstring& errorOut) {
    CloseHandles();

    {
        std::lock_guard<std::mutex> lock(mu_);
        activePids_.clear();
        allExited_ = false;
    }

    hJob_ = CreateJobObjectW(nullptr, nullptr);
    if (!hJob_) {
        errorOut = L"CreateJobObjectW failed";
        return false;
    }

    hIocp_ = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
    if (!hIocp_) {
        CloseHandles();
        errorOut = L"CreateIoCompletionPort failed";
        return false;
    }

    hAllExitedEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hAllExitedEvent_) {
        CloseHandles();
        errorOut = L"CreateEventW failed";
        return false;
    }

    JOBOBJECT_ASSOCIATE_COMPLETION_PORT assoc = {};
    assoc.CompletionKey = hJob_;
    assoc.CompletionPort = hIocp_;
    if (!SetInformationJobObject(hJob_, JobObjectAssociateCompletionPortInformation, &assoc, sizeof(assoc))) {
        CloseHandles();
        errorOut = L"SetInformationJobObject failed";
        return false;
    }

    std::wstring cmdLine = L"\"" + exePath + L"\"";
    if (!args.empty()) {
        cmdLine += L" " + args;
    }
    std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
    mutableCmd.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};

    const wchar_t* workDirPtr = workingDir.empty() ? nullptr : workingDir.c_str();
    AllowSetForegroundWindow(ASFW_ANY);
    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                        CREATE_SUSPENDED, nullptr, workDirPtr, &si, &pi)) {
        CloseHandles();
        errorOut = L"Failed to launch process: " + exePath;
        return false;
    }

    if (!AssignProcessToJobObject(hJob_, pi.hProcess)) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CloseHandles();
        errorOut = L"AssignProcessToJobObject failed";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mu_);
        activePids_.insert(pi.dwProcessId);
    }

    monitorThread_ = std::thread(&WatchedJob::MonitorLoop, this);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    stopFocus_.store(false);
    focusThread_ = std::thread([this]() {
        for (int i = 0; i < 100 && !stopFocus_.load(); ++i) {
            std::set<DWORD> pids;
            {
                std::lock_guard<std::mutex> lock(mu_);
                if (allExited_) break;
                pids = activePids_;
            }
            struct FindCtx {
                const std::set<DWORD>* pids;
                HWND found = nullptr;
            } ctx{&pids, nullptr};
            EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
                auto* c = reinterpret_cast<FindCtx*>(lp);
                if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
                if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
                DWORD wpid = 0;
                GetWindowThreadProcessId(hwnd, &wpid);
                if (c->pids->count(wpid) != 0) {
                    c->found = hwnd;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&ctx));
            if (ctx.found) {
                DWORD fgTid = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
                DWORD targetTid = GetWindowThreadProcessId(ctx.found, nullptr);
                DWORD curTid = GetCurrentThreadId();
                if (fgTid != curTid) AttachThreadInput(curTid, fgTid, TRUE);
                if (targetTid != curTid) AttachThreadInput(curTid, targetTid, TRUE);
                SetWindowPos(ctx.found, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                SetForegroundWindow(ctx.found);
                BringWindowToTop(ctx.found);
                SetActiveWindow(ctx.found);
                SetWindowPos(ctx.found, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                if (targetTid != curTid) AttachThreadInput(curTid, targetTid, FALSE);
                if (fgTid != curTid) AttachThreadInput(curTid, fgTid, FALSE);
                break;
            }
            Sleep(100);
        }
    });
    return true;
}

void WatchedJob::MonitorLoop() {
    DWORD completionCode = 0;
    ULONG_PTR completionKey = 0;
    LPOVERLAPPED overlapped = nullptr;

    while (GetQueuedCompletionStatus(hIocp_, &completionCode, &completionKey, &overlapped, INFINITE)) {
        if (completionCode == 0 && completionKey == 0) {
            break; // Explicit shutdown signal
        }

        DWORD pid = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(overlapped));
        if (completionCode == JOB_OBJECT_MSG_NEW_PROCESS) {
            std::lock_guard<std::mutex> lock(mu_);
            activePids_.insert(pid);
        } else if (completionCode == JOB_OBJECT_MSG_EXIT_PROCESS ||
                   completionCode == JOB_OBJECT_MSG_ABNORMAL_EXIT_PROCESS) {
            std::lock_guard<std::mutex> lock(mu_);
            activePids_.erase(pid);
        } else if (completionCode == JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO) {
            std::lock_guard<std::mutex> lock(mu_);
            activePids_.clear();
            allExited_ = true;
            if (hAllExitedEvent_) SetEvent(hAllExitedEvent_);
            break;
        }
    }
}

bool WatchedJob::WaitForAllExit(DWORD timeoutMs) {
    if (!hAllExitedEvent_) return true;
    DWORD waitRes = WaitForSingleObject(hAllExitedEvent_, timeoutMs);
    if (waitRes == WAIT_OBJECT_0) {
        if (monitorThread_.joinable()) {
            monitorThread_.join();
        }
        return true;
    }
    return false;
}

bool WatchedJob::ContainsPid(DWORD pid) const {
    std::lock_guard<std::mutex> lock(mu_);
    return activePids_.find(pid) != activePids_.end();
}

std::vector<DWORD> WatchedJob::GetActivePids() const {
    std::lock_guard<std::mutex> lock(mu_);
    return std::vector<DWORD>(activePids_.begin(), activePids_.end());
}

void WatchedJob::TerminateAll() {
    if (hJob_) {
        TerminateJobObject(hJob_, 1);
    }
}

bool WatchedJob::IsRunning() const {
    std::lock_guard<std::mutex> lock(mu_);
    return !allExited_ && !activePids_.empty();
}

void WatchedJob::CloseHandles() {
    stopFocus_.store(true);
    if (focusThread_.joinable()) {
        focusThread_.join();
    }
    if (hIocp_) {
        PostQueuedCompletionStatus(hIocp_, 0, 0, nullptr);
    }
    if (monitorThread_.joinable()) {
        monitorThread_.join();
    }
    if (hAllExitedEvent_) {
        CloseHandle(hAllExitedEvent_);
        hAllExitedEvent_ = nullptr;
    }
    if (hIocp_) {
        CloseHandle(hIocp_);
        hIocp_ = nullptr;
    }
    if (hJob_) {
        CloseHandle(hJob_);
        hJob_ = nullptr;
    }
}

std::vector<std::wstring> GetDefaultInstallWatchRoots(const std::wstring& otvdmDir) {
    std::vector<std::wstring> roots;
    roots.push_back(L"C:\\");

    wchar_t buf[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"ProgramFiles(x86)", buf, MAX_PATH) > 0) {
        roots.push_back(buf);
    }
    if (GetEnvironmentVariableW(L"ProgramFiles", buf, MAX_PATH) > 0) {
        roots.push_back(buf);
    }
    if (!otvdmDir.empty()) {
        fs::path winDir = fs::path(otvdmDir) / L"WINDOWS";
        if (fs::exists(winDir)) {
            roots.push_back(winDir.wstring());
        }
    }
    return roots;
}

DirectorySnapshot CaptureDirectorySnapshot(const std::vector<std::wstring>& roots) {
    DirectorySnapshot snap;
    std::error_code ec;
    for (const auto& root : roots) {
        if (!fs::exists(root, ec)) continue;
        for (const auto& entry : fs::directory_iterator(root, ec)) {
            if (ec) break;
            if (entry.is_directory()) {
                snap.entries.insert(ToLowerW(entry.path().wstring()));
            }
        }
    }
    return snap;
}

std::vector<std::wstring> FindNewAppDirectories(const std::vector<std::wstring>& roots,
                                                const DirectorySnapshot& before,
                                                bool requireExe) {
    std::vector<std::wstring> found;
    std::error_code ec;
    for (const auto& root : roots) {
        if (!fs::exists(root, ec)) continue;
        for (const auto& entry : fs::directory_iterator(root, ec)) {
            if (ec) break;
            if (!entry.is_directory()) continue;
            std::wstring lower = ToLowerW(entry.path().wstring());
            if (before.entries.find(lower) == before.entries.end()) {
                if (!requireExe || ContainsExeRecursive(entry.path())) {
                    found.push_back(entry.path().wstring());
                }
            }
        }
    }
    return found;
}
