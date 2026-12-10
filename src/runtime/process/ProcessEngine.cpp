#include "runtime/process/ProcessEngine.hpp"

#include "core/WorkerProtocol.hpp"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <utility>

namespace renderloom::detail {

namespace {

// Remaining time until the deadline, in milliseconds.
std::chrono::milliseconds remainingMs(std::chrono::steady_clock::time_point deadline)
{
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) {
        return std::chrono::milliseconds(0);
    }
    return std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
}

// Writes to a child pipe without letting a dead child raise SIGPIPE in the
// host process. SIGPIPE is blocked only for the duration of the write and a
// newly pending signal is consumed, so the process-wide disposition is left
// untouched for the host.
bool writeFully(int fd, std::string_view data)
{
    sigset_t pipeSet;
    sigemptyset(&pipeSet);
    sigaddset(&pipeSet, SIGPIPE);

    sigset_t pendingBefore;
    sigemptyset(&pendingBefore);
    sigpending(&pendingBefore);
    const bool wasPending = sigismember(&pendingBefore, SIGPIPE) == 1;

    sigset_t oldMask;
    pthread_sigmask(SIG_BLOCK, &pipeSet, &oldMask);

    bool ok = true;
    std::size_t written = 0;
    while (written < data.size()) {
        const ssize_t result = ::write(fd, data.data() + written, data.size() - written);
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            ok = false;
            break;
        }
        written += static_cast<std::size_t>(result);
    }

    if (!wasPending) {
        sigset_t pendingNow;
        sigemptyset(&pendingNow);
        if (sigpending(&pendingNow) == 0 && sigismember(&pendingNow, SIGPIPE) == 1) {
            struct timespec zero = {0, 0};
            while (sigtimedwait(&pipeSet, nullptr, &zero) < 0 && errno == EINTR) {
            }
        }
    }

    pthread_sigmask(SIG_SETMASK, &oldMask, nullptr);
    return ok;
}

bool setNonBlocking(int fd)
{
    const int flags = ::fcntl(fd, F_GETFL, 0);
    return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

} // namespace

ProcessEngine::ProcessEngine(Config config)
    : config_(std::move(config))
{
}

ProcessEngine::~ProcessEngine()
{
    shutdown();
}

bool ProcessEngine::start(std::chrono::milliseconds readyTimeout, RenderError* error)
{
    {
        std::lock_guard lock(stateMutex_);
        if (pid_ > 0) {
            return true;
        }
    }
    if (!spawn(error)) {
        return false;
    }
    if (!readReady(readyTimeout, error)) {
        std::lock_guard lock(stateMutex_);
        terminateLocked();
        return false;
    }
    return true;
}

bool ProcessEngine::spawn(RenderError* error)
{
    int stdinPipe[2] = {-1, -1};
    int stdoutPipe[2] = {-1, -1};
    int stderrPipe[2] = {-1, -1};
    auto closeAll = [&]() {
        for (int* fd : {&stdinPipe[0], &stdinPipe[1], &stdoutPipe[0], &stdoutPipe[1],
                        &stderrPipe[0], &stderrPipe[1]}) {
            if (*fd >= 0) {
                ::close(*fd);
                *fd = -1;
            }
        }
    };
    if (::pipe2(stdinPipe, O_CLOEXEC) != 0 || ::pipe2(stdoutPipe, O_CLOEXEC) != 0
        || ::pipe2(stderrPipe, O_CLOEXEC) != 0) {
        closeAll();
        error->code = RenderErrorCode::js_startup_failed;
        error->message = std::string("pipe2 failed: ") + std::strerror(errno);
        return false;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        closeAll();
        error->code = RenderErrorCode::js_startup_failed;
        error->message = std::string("fork failed: ") + std::strerror(errno);
        return false;
    }

    if (pid == 0) {
        // Child: only async-signal-safe calls before exec.
        ::setpgid(0, 0);
        ::dup2(stdinPipe[0], STDIN_FILENO);
        ::dup2(stdoutPipe[1], STDOUT_FILENO);
        ::dup2(stderrPipe[1], STDERR_FILENO);

        struct rlimit addressSpace {};
        addressSpace.rlim_cur = config_.memoryLimitBytes;
        addressSpace.rlim_max = config_.memoryLimitBytes;
        ::setrlimit(RLIMIT_AS, &addressSpace);

        struct rlimit cpu {};
        cpu.rlim_cur = config_.cpuLimitSeconds;
        cpu.rlim_max = config_.cpuLimitSeconds;
        ::setrlimit(RLIMIT_CPU, &cpu);

        ::execl(config_.qjsPath.c_str(), "qjs", "--std", config_.bundlePath.c_str(),
                static_cast<char*>(nullptr));
        ::_exit(127);
    }

    ::close(stdinPipe[0]);
    ::close(stdoutPipe[1]);
    ::close(stderrPipe[1]);
    setNonBlocking(stdoutPipe[0]);
    setNonBlocking(stderrPipe[0]);

    std::lock_guard lock(stateMutex_);
    pid_ = static_cast<int>(pid);
    stdinFd_ = stdinPipe[1];
    stdoutFd_ = stdoutPipe[0];
    stderrFd_ = stderrPipe[0];
    stdoutBuffer_.clear();
    stderrBuffer_.clear();
    stderrTail_.clear();
    killed_.store(false);
    return true;
}

bool ProcessEngine::readReady(std::chrono::milliseconds timeout, RenderError* error)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    std::atomic<bool> neverCancelled{false};
    std::string line;
    switch (readLine(&line, deadline, neverCancelled)) {
    case ReadStatus::line:
        break;
    case ReadStatus::timeout:
        error->code = RenderErrorCode::timeout;
        error->message = "renderer worker did not become ready in time";
        return false;
    case ReadStatus::cancelled:
    case ReadStatus::closed:
        error->code = RenderErrorCode::runtime_crashed;
        error->message = "renderer worker exited before ready";
        return false;
    case ReadStatus::error:
        error->code = RenderErrorCode::internal;
        error->message = "cannot read renderer worker output";
        return false;
    }

    protocol::ReadyInfo ready;
    std::string parseError;
    if (!protocol::decodeReady(line, &ready, &parseError)) {
        error->code = RenderErrorCode::protocol_error;
        error->message = parseError;
        return false;
    }
    if (ready.protocolVersion != protocol::kVersion) {
        error->code = RenderErrorCode::protocol_error;
        error->message = "unsupported protocol version " + std::to_string(ready.protocolVersion);
        return false;
    }
    if (ready.worker != config_.workerName) {
        error->code = RenderErrorCode::protocol_error;
        error->message
            = "worker mismatch: expected " + config_.workerName + ", got " + ready.worker;
        return false;
    }
    if (!config_.expectedRendererVersion.empty()
        && ready.rendererVersion != config_.expectedRendererVersion) {
        error->code = RenderErrorCode::protocol_error;
        error->message = "rendererVersion mismatch: expected " + config_.expectedRendererVersion
                         + ", got " + ready.rendererVersion;
        return false;
    }
    rendererVersion_ = ready.rendererVersion;
    const bool hasRender = std::find(ready.capabilities.begin(), ready.capabilities.end(), "render")
                           != ready.capabilities.end();
    if (!hasRender) {
        error->code = RenderErrorCode::protocol_error;
        error->message = "worker does not advertise the render capability";
        return false;
    }
    return true;
}

EngineResult ProcessEngine::render(const RenderRequest& request, const std::atomic<bool>& cancel)
{
    EngineResult raw;
    if (killed_.load()) {
        raw.error = RenderError{RenderErrorCode::runtime_crashed, "renderer worker was interrupted", false};
        return raw;
    }

    const auto started = std::chrono::steady_clock::now();
    const unsigned long long requestId = ++nextRequestId_;
    const std::string line = protocol::encodeRequest(requestId, request);
    if (line.size() > protocol::kMaxRequestBytes) {
        raw.error = RenderError{RenderErrorCode::invalid_request, "request exceeds the wire limit", false};
        return raw;
    }

    const auto timeout = request.limits.timeout.count() > 0 ? request.limits.timeout
                                                           : config_.defaultTimeout;
    const auto deadline = std::chrono::steady_clock::now() + timeout;

    bool wrote = false;
    {
        std::lock_guard lock(stateMutex_);
        wrote = stdinFd_ >= 0 && writeFully(stdinFd_, line + "\n");
    }
    if (!wrote) {
        raw.error = RenderError{RenderErrorCode::runtime_crashed, "cannot write to renderer worker", false};
        reset();
        return raw;
    }

    std::string responseLine;
    const auto status = readLine(&responseLine, deadline, cancel);
    switch (status) {
    case ReadStatus::line:
        break;
    case ReadStatus::timeout:
        raw.error = RenderError{RenderErrorCode::timeout, "renderer timed out", false};
        reset();
        return raw;
    case ReadStatus::cancelled:
        raw.error = RenderError{RenderErrorCode::cancelled, "request cancelled", false};
        reset();
        return raw;
    case ReadStatus::closed: {
        int exitCode = -1;
        {
            std::lock_guard lock(stateMutex_);
            drainLocked();
            exitCode = reapLocked();
        }
        raw.error = RenderError{RenderErrorCode::runtime_crashed,
                                "renderer worker exited (code " + std::to_string(exitCode) + ")",
                                false};
        const auto tail = stderrTail();
        if (!tail.empty()) {
            raw.error.message += ": " + tail;
        }
        reset();
        return raw;
    }
    case ReadStatus::error:
        raw.error = RenderError{RenderErrorCode::internal, "cannot read renderer worker output", false};
        reset();
        return raw;
    }

    protocol::Response response;
    std::string parseError;
    if (!protocol::decodeResponse(responseLine, &response, &parseError)) {
        raw.error = RenderError{RenderErrorCode::protocol_error, parseError, false};
        reset();
        return raw;
    }
    if (response.id != std::to_string(requestId)) {
        raw.error = RenderError{RenderErrorCode::protocol_error, "response id mismatch", false};
        reset();
        return raw;
    }

    raw.elapsedMs = response.elapsedMs;
    if (!raw.elapsedMs) {
        raw.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - started)
                            .count();
    }
    raw.rendererVersion = rendererVersion_;
    raw.ok = response.ok;
    if (response.ok) {
        raw.svg = std::move(response.svg);
    } else {
        raw.error = response.error;
    }
    return raw;
}

void ProcessEngine::interrupt()
{
    std::lock_guard lock(stateMutex_);
    killed_.store(true);
    if (pid_ > 0) {
        ::kill(static_cast<pid_t>(pid_), SIGKILL);
        ::kill(-static_cast<pid_t>(pid_), SIGKILL);
    }
}

ProcessEngine::ReadStatus ProcessEngine::readLine(std::string* line,
                                                  std::chrono::steady_clock::time_point deadline,
                                                  const std::atomic<bool>& cancel)
{
    while (true) {
        {
            std::lock_guard lock(stateMutex_);
            const auto newline = stdoutBuffer_.find('\n');
            if (newline != std::string::npos) {
                *line = stdoutBuffer_.substr(0, newline);
                stdoutBuffer_.erase(0, newline + 1);
                return ReadStatus::line;
            }
        }

        if (cancel.load()) {
            return ReadStatus::cancelled;
        }
        const auto remaining = remainingMs(deadline);
        if (remaining.count() <= 0) {
            return ReadStatus::timeout;
        }

        struct pollfd fds[2] = {};
        {
            std::lock_guard lock(stateMutex_);
            fds[0] = pollfd{stdoutFd_, POLLIN, 0};
            fds[1] = pollfd{stderrFd_, POLLIN, 0};
        }
        const int timeoutMs = static_cast<int>(std::min<std::int64_t>(remaining.count(), 50));
        const int ready = ::poll(fds, 2, timeoutMs);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return ReadStatus::error;
        }
        if (ready == 0) {
            continue;
        }

        bool closed = false;
        {
            std::lock_guard lock(stateMutex_);
            if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
                char buffer[8192];
                const ssize_t size = ::read(stdoutFd_, buffer, sizeof(buffer));
                if (size == 0) {
                    closed = true;
                } else if (size > 0) {
                    stdoutBuffer_.append(buffer, static_cast<std::size_t>(size));
                }
            }
            if (fds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
                drainStderrLocked();
            }
            if (stdoutBuffer_.size() > config_.maxResponseBytes) {
                return ReadStatus::error;
            }
        }
        logStderrLines();
        if (closed) {
            return ReadStatus::closed;
        }
    }
}

void ProcessEngine::drainStderrLocked()
{
    if (stderrFd_ < 0) {
        return;
    }
    char buffer[4096];
    while (true) {
        const ssize_t size = ::read(stderrFd_, buffer, sizeof(buffer));
        if (size <= 0) {
            break;
        }
        stderrBuffer_.append(buffer, static_cast<std::size_t>(size));
        stderrTail_.append(buffer, static_cast<std::size_t>(size));
    }
    if (stderrTail_.size() > 4096) {
        stderrTail_.erase(0, stderrTail_.size() - 4096);
    }
}

void ProcessEngine::logStderrLines()
{
    std::string logs;
    {
        std::lock_guard lock(stateMutex_);
        std::size_t newline = 0;
        while ((newline = stderrBuffer_.find('\n')) != std::string::npos) {
            std::string text = stderrBuffer_.substr(0, newline);
            stderrBuffer_.erase(0, newline + 1);
            if (text.size() > config_.maxStderrLineBytes) {
                text.resize(config_.maxStderrLineBytes);
            }
            if (!text.empty()) {
                logs += text;
                logs += '\n';
            }
        }
    }
    if (!logs.empty() && config_.log) {
        config_.log(logs);
    }
}

std::string ProcessEngine::stderrTail() const
{
    std::lock_guard lock(stateMutex_);
    std::string text = stderrTail_;
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.pop_back();
    }
    if (text.size() > 512) {
        text = text.substr(text.size() - 512);
    }
    return text;
}

void ProcessEngine::drainLocked()
{
    drainStderrLocked();
}

int ProcessEngine::reapLocked()
{
    if (pid_ <= 0) {
        return -1;
    }
    int status = 0;
    while (::waitpid(static_cast<pid_t>(pid_), &status, 0) < 0 && errno == EINTR) {
    }
    pid_ = -1;
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return -WTERMSIG(status);
    }
    return -1;
}

void ProcessEngine::closeDescriptorsLocked()
{
    for (int* fd : {&stdinFd_, &stdoutFd_, &stderrFd_}) {
        if (*fd >= 0) {
            ::close(*fd);
            *fd = -1;
        }
    }
}

void ProcessEngine::terminateLocked()
{
    if (pid_ > 0) {
        ::kill(static_cast<pid_t>(pid_), SIGKILL);
        ::kill(-static_cast<pid_t>(pid_), SIGKILL);
        reapLocked();
    }
    closeDescriptorsLocked();
}

void ProcessEngine::reset()
{
    {
        std::lock_guard lock(stateMutex_);
        terminateLocked();
        stdoutBuffer_.clear();
        stderrBuffer_.clear();
        killed_.store(false);
    }
}

void ProcessEngine::shutdown()
{
    int pid = -1;
    {
        std::lock_guard lock(stateMutex_);
        if (pid_ <= 0) {
            closeDescriptorsLocked();
            return;
        }
        if (stdinFd_ >= 0) {
            const std::string envelope = protocol::encodeShutdown() + "\n";
            writeFully(stdinFd_, envelope);
            ::close(stdinFd_);
            stdinFd_ = -1;
        }
        pid = pid_;
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    bool exited = false;
    int status = 0;
    while (std::chrono::steady_clock::now() < deadline) {
        const auto result = ::waitpid(static_cast<pid_t>(pid), &status, WNOHANG);
        if (result == pid) {
            exited = true;
            break;
        }
        if (result < 0 && errno != EINTR) {
            break;
        }
        ::usleep(10 * 1000);
    }

    std::lock_guard lock(stateMutex_);
    if (!exited) {
        terminateLocked();
    } else {
        pid_ = -1;
    }
    closeDescriptorsLocked();
    stdoutBuffer_.clear();
    stderrBuffer_.clear();
}

} // namespace renderloom::detail
