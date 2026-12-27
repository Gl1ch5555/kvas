#pragma once

#include "config.hpp"

#include <windows.h>

#include <atomic>
#include <deque>
#include <string>
#include <vector>

namespace kvas {

struct LogEntry {
    std::string ts;
    std::string level; // "INF" | "WRN" | "ERR"
    std::string msg;
};

enum class LaunchAction {
    Play,
    PrepareShaders,
    NvProfile,
};

class ProcessRunner {
public:
    ProcessRunner();
    ~ProcessRunner();

    ProcessRunner(const ProcessRunner&) = delete;
    ProcessRunner& operator=(const ProcessRunner&) = delete;

    // Starts the selected vodka-continued action (Play, PrepareShaders, or NvProfile).
    bool Start(const KvasConfig& cfg, const std::string& launcher_dir, LaunchAction action, std::string& out_error);

    // Gracefully posts WM_CLOSE to child windows, waits up to 5s, then terminates.
    void StopGraceful();

    // True while child process is running.
    bool IsRunning() const { return running_.load(std::memory_order_acquire); }

    // Drains newly captured log lines into `out_entries`. Returns true if anything changed.
    bool DrainLogs(std::vector<LogEntry>& out_entries);

    // Pushes a local launcher info/warn/error line into the console buffer.
    void PushLocalLog(const std::string& level, const std::string& msg);

    // Resolves default vodka-continued.exe path relative to launcher_dir / game_dir.
    static std::string DiscoverCoreExe(const std::string& launcher_dir, const std::string& game_dir);

private:
    static DWORD WINAPI PipeReaderThread(LPVOID param);
    void ReaderLoop();
    void PushLineLocked(const std::string& raw_line);

    mutable SRWLOCK lock_ = SRWLOCK_INIT;
    std::deque<LogEntry> pending_logs_;

    std::atomic<bool> running_{false};
    HANDLE process_handle_ = nullptr;
    DWORD process_id_ = 0;
    HANDLE pipe_read_ = nullptr;
    HANDLE reader_thread_ = nullptr;
    bool is_native_mode_ = false;
};

} // namespace kvas
