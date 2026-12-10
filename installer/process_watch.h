#pragma once

#include <windows.h>

#include <atomic>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

class WatchedJob {
public:
    WatchedJob() = default;
    ~WatchedJob();

    WatchedJob(const WatchedJob&) = delete;
    WatchedJob& operator=(const WatchedJob&) = delete;

    // Launches |exePath| with |args| in |workingDir| inside a Win32 Job Object
    // so the root process and all spawned child processes are tracked.
    bool Launch(const std::wstring& exePath,
                const std::wstring& args,
                const std::wstring& workingDir,
                std::wstring& errorOut);

    // Waits until all processes in the job have exited (or |timeoutMs| elapses).
    // Returns true if all processes exited, false on timeout.
    bool WaitForAllExit(DWORD timeoutMs = INFINITE);

    // Returns true if |pid| is currently active inside this job.
    bool ContainsPid(DWORD pid) const;

    // Returns a snapshot of active PIDs in this job.
    std::vector<DWORD> GetActivePids() const;

    // Terminates all processes in the job.
    void TerminateAll();

    bool IsRunning() const;

private:
    void MonitorLoop();
    void CloseHandles();

    HANDLE hJob_ = nullptr;
    HANDLE hIocp_ = nullptr;
    HANDLE hAllExitedEvent_ = nullptr;
    std::thread monitorThread_;
    std::thread focusThread_;
    std::atomic<bool> stopFocus_{false};

    mutable std::mutex mu_;
    std::set<DWORD> activePids_;
    bool allExited_ = false;
};

struct DirectorySnapshot {
    std::set<std::wstring> entries; // lowercase full paths
};

// Returns default root directories to watch for newly installed 16-bit apps.
std::vector<std::wstring> GetDefaultInstallWatchRoots(const std::wstring& otvdmDir);

// Snapshots immediate subdirectories of each root in |roots|.
DirectorySnapshot CaptureDirectorySnapshot(const std::vector<std::wstring>& roots);

// Returns newly created subdirectories under |roots| that were not in |before|.
// If |requireExe| is true, only returns directories containing at least one .exe file.
std::vector<std::wstring> FindNewAppDirectories(const std::vector<std::wstring>& roots,
                                                const DirectorySnapshot& before,
                                                bool requireExe = true);
