#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>

#include "runtime/lane_engine.h"

namespace renderloom::detail {

// Runs one qjs child process and speaks NDJSON v1 over its stdin/stdout.
//
// One process serves one request at a time (the wire protocol is serial).
// Crash, timeout and cancellation are handled by killing the group leader and
// restarting the process on the next job.
class ProcessEngine final : public LaneEngine
{
public:
    struct Config {
        std::string qjsPath;
        std::string bundlePath;
        std::string workerName; // "mathjax" or "mermaid-full"
        std::chrono::milliseconds defaultTimeout{10000};
        std::size_t memoryLimitBytes = 192ull * 1024 * 1024;
        std::size_t cpuLimitSeconds = 60;
        std::size_t maxResponseBytes = 16ull * 1024 * 1024;
        std::size_t maxStderrLineBytes = 4ull * 1024;
        std::function<void(std::string_view)> log;
    };

    explicit ProcessEngine(Config config);
    ~ProcessEngine() override;

    [[nodiscard]] const char* name() const override { return "process"; }

    bool start(const std::chrono::milliseconds& readyTimeout, RenderError* error) override;
    RawRender render(const RenderRequest& request, const std::atomic<bool>& cancel) override;
    void interrupt() override;
    void reset() override;
    void shutdown() override;

private:
    enum class ReadStatus {
        line,
        timeout,
        cancelled,
        closed,
        error,
    };

    bool spawn(RenderError* error);
    bool readReady(const std::chrono::milliseconds& timeout, RenderError* error);
    ReadStatus readLine(std::string* line,
                        std::chrono::steady_clock::time_point deadline,
                        const std::atomic<bool>& cancel);
    void logStderrLines();

    // The *Locked helpers require stateMutex_ to be held.
    void drainLocked();
    void drainStderrLocked();
    int reapLocked();
    void closeDescriptorsLocked();
    void terminateLocked();
    [[nodiscard]] std::string stderrTail() const;

    Config config_;
    mutable std::mutex stateMutex_;
    int pid_ = -1;
    int stdinFd_ = -1;
    int stdoutFd_ = -1;
    int stderrFd_ = -1;
    std::string stdoutBuffer_;
    std::string stderrBuffer_;
    std::string stderrTail_;
    std::string rendererVersion_;
    unsigned long long nextRequestId_ = 0;
    std::atomic<bool> killed_{false};
};

} // namespace renderloom::detail
