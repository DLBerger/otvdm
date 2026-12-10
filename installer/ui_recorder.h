#pragma once

#include "playback_file.h"
#include "process_watch.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class UiRecorder {
public:
    using StepCallback = std::function<void(const RecordedStep&)>;

    UiRecorder() = default;
    ~UiRecorder();

    UiRecorder(const UiRecorder&) = delete;
    UiRecorder& operator=(const UiRecorder&) = delete;

    // Starts recording UI events and inputs for processes inside |job|.
    bool Start(const WatchedJob* job, StepCallback onStep = nullptr);

    void Pause();
    void Resume();
    bool IsPaused() const;

    // Stops recording, flushes any pending Edit text, and joins the hook thread.
    void Stop();

    std::vector<RecordedStep> GetSteps() const;

private:
    void HookThreadProc();
    void RecordStep(RecordedStep step);
    void FlushPendingEdit();
    void HandleWindowShown(HWND hwnd);
    void HandleMouseClick(POINT pt, const char* buttonName);
    void HandleKeyDown(DWORD vkCode, DWORD scanCode, DWORD flags);

    static void CALLBACK WinEventProc(HWINEVENTHOOK hHook, DWORD event, HWND hwnd,
                                      LONG idObject, LONG idChild, DWORD dwEventThread,
                                      DWORD dwmsEventTime);
    static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);

    const WatchedJob* job_ = nullptr;
    StepCallback onStep_;

    std::thread hookThread_;
    DWORD hookThreadId_ = 0;
    HANDLE hReadyEvent_ = nullptr;
    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};

    mutable std::mutex mu_;
    std::vector<RecordedStep> steps_;

    HWND lastWaitHwnd_ = nullptr;
    HWND pendingEditHwnd_ = nullptr;
    HWND pendingEditTopHwnd_ = nullptr;
    bool pendingEditDirty_ = false;
};
