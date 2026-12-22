#pragma once

#include "playback_file.h"
#include "process_watch.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

class UiReplayer {
public:
    using LogCallback = std::function<void(const std::wstring&)>;

    // Replays |steps| sequentially against the running processes in |job|.
    bool Replay(const WatchedJob& job,
                const std::vector<RecordedStep>& steps,
                std::wstring& errorOut,
                LogCallback onLog = nullptr,
                const std::atomic<bool>* cancelFlag = nullptr);
};
