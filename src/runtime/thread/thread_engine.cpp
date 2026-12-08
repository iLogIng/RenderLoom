#include "thread_engine.h"

#include "protocol.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstring>
#include <string>
#include <utility>

#if defined(RENDERLOOM_HAS_QUICKJS)

#include "quickjs.h"

#include <thread>

namespace renderloom::detail {

namespace {

double elapsedMs(std::chrono::steady_clock::time_point since)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since)
        .count();
}

std::string exceptionText(JSContext* ctx)
{
    JSValue exception = JS_GetException(ctx);
    std::string text;
    const char* cString = JS_ToCString(ctx, exception);
    if (cString != nullptr) {
        text = cString;
        JS_FreeCString(ctx, cString);
    }
    JS_FreeValue(ctx, exception);
    if (text.empty()) {
        text = "JavaScript exception";
    }
    return text;
}

} // namespace

class ThreadEngine final : public LaneEngine
{
public:
    explicit ThreadEngine(ThreadEngineConfig config)
        : config_(std::move(config))
    {
    }

    ~ThreadEngine() override { shutdown(); }

    [[nodiscard]] const char* name() const override { return "thread"; }

    bool start(const std::chrono::milliseconds& readyTimeout, RenderError* error) override;
    RawRender render(const RenderRequest& request, const std::atomic<bool>& cancel) override;
    void interrupt() override { interrupted_.store(true); }
    void reset() override { destroyContext(); }
    void shutdown() override { destroyContext(); }

private:
    bool createContext(RenderError* error);
    bool loadBundle(const std::chrono::milliseconds& readyTimeout, RenderError* error);
    void destroyContext();
    bool waitForResponse(std::chrono::steady_clock::time_point deadline,
                         std::string* errorMessage);
    bool drainAvailableJobs(std::string* errorMessage);
    bool evalModule(std::string* errorMessage);
    std::string readGlobalString(const char* name);
    bool validateMeta(RenderError* error);
    void log(std::string_view message) const;

    static int interruptHandler(JSContext* ctx, void* opaque);
    static JSValue hostEmit(JSContext* ctx, JSValueConst thisValue, int argc, JSValueConst* argv);
    static JSValue hostLog(JSContext* ctx, JSValueConst thisValue, int argc, JSValueConst* argv);
    static void rejectionTracker(JSContext* ctx,
                                 JSValueConst promise,
                                 JSValueConst reason,
                                 bool isHandled,
                                 void* opaque);
    static void installConsole(JSContext* ctx);

    ThreadEngineConfig config_;
    JSRuntime* runtime_ = nullptr;
    JSContext* context_ = nullptr;
    std::string emitted_;
    std::string rendererVersion_;
    unsigned long long requestId_ = 0;
    std::atomic<bool> interrupted_{false};
    std::atomic<bool> timedOut_{false};
    std::atomic<bool> broken_{false};
    std::chrono::steady_clock::time_point deadline_{};
};

bool ThreadEngine::start(const std::chrono::milliseconds& readyTimeout, RenderError* error)
{
    if (context_ != nullptr) {
        return true;
    }
    if (!createContext(error)) {
        return false;
    }
    if (!loadBundle(readyTimeout, error)) {
        destroyContext();
        return false;
    }
    return true;
}

bool ThreadEngine::createContext(RenderError* error)
{
    runtime_ = JS_NewRuntime();
    if (runtime_ == nullptr) {
        error->code = ErrorCode::runtime_unavailable;
        error->message = "cannot create a QuickJS runtime";
        return false;
    }
    JS_SetRuntimeInfo(runtime_, "RenderLoom embedded renderer");
    JS_SetMemoryLimit(runtime_, config_.memoryLimitBytes);
    JS_SetMaxStackSize(runtime_, config_.stackSizeBytes);
    JS_SetCanBlock(runtime_, false);
    JS_SetInterruptHandler(runtime_, &ThreadEngine::interruptHandler, this);
    JS_SetHostPromiseRejectionTracker(runtime_, &ThreadEngine::rejectionTracker, this);

    context_ = JS_NewContext(runtime_);
    if (context_ == nullptr) {
        JS_FreeRuntime(runtime_);
        runtime_ = nullptr;
        error->code = ErrorCode::runtime_unavailable;
        error->message = "cannot create a QuickJS context";
        return false;
    }
    JS_SetContextOpaque(context_, this);

    JSValue global = JS_GetGlobalObject(context_);
    JS_SetPropertyStr(context_, global, "__renderloomEmit",
                      JS_NewCFunction(context_, &ThreadEngine::hostEmit, "__renderloomEmit", 1));
    JS_SetPropertyStr(context_, global, "__renderloomLog",
                      JS_NewCFunction(context_, &ThreadEngine::hostLog, "__renderloomLog", 1));
    JS_FreeValue(context_, global);
    installConsole(context_);

    interrupted_.store(false);
    timedOut_.store(false);
    broken_.store(false);
    emitted_.clear();
    return true;
}

bool ThreadEngine::loadBundle(const std::chrono::milliseconds& readyTimeout, RenderError* error)
{
    deadline_ = std::chrono::steady_clock::now() + readyTimeout;

    std::string evalError;
    if (!evalModule(&evalError)) {
        error->code = ErrorCode::runtime_unavailable;
        error->message = "cannot evaluate the embedded renderer bundle: " + evalError;
        return false;
    }

    // Module evaluation may queue jobs (the shipped bundles have no top-level
    // await, but a future bundle could).
    if (!drainAvailableJobs(&evalError)) {
        error->code = ErrorCode::runtime_unavailable;
        error->message = "renderer bundle initialization failed: " + evalError;
        return false;
    }

    return validateMeta(error);
}

bool ThreadEngine::evalModule(std::string* errorMessage)
{
    const std::string& source = config_.bundleSource;
    JSValue result = JS_Eval(context_, source.data(), source.size(), "renderloom-embed.mjs",
                             JS_EVAL_TYPE_MODULE);
    if (JS_IsException(result)) {
        *errorMessage = exceptionText(context_);
        return false;
    }
    JS_FreeValue(context_, result);
    return true;
}

bool ThreadEngine::validateMeta(RenderError* error)
{
    const std::string metaText = readGlobalString("__renderloomMeta");
    if (metaText.empty()) {
        error->code = ErrorCode::protocol_error;
        error->message = "renderer bundle did not expose its metadata";
        return false;
    }

    nlohmann::json meta = nlohmann::json::parse(metaText, nullptr, false);
    if (meta.is_discarded() || !meta.is_object()) {
        error->code = ErrorCode::protocol_error;
        error->message = "renderer metadata is not valid JSON";
        return false;
    }
    const auto worker = meta.value("worker", std::string());
    if (worker != config_.workerName) {
        error->code = ErrorCode::protocol_error;
        error->message = "worker mismatch: expected " + config_.workerName + ", got " + worker;
        return false;
    }
    const int protocolVersion = meta.value("protocolVersion", 0);
    if (protocolVersion != protocol::kVersion) {
        error->code = ErrorCode::protocol_error;
        error->message = "unsupported protocol version " + std::to_string(protocolVersion);
        return false;
    }
    rendererVersion_ = meta.value("rendererVersion", std::string());
    return true;
}

std::string ThreadEngine::readGlobalString(const char* name)
{
    JSValue global = JS_GetGlobalObject(context_);
    JSValue value = JS_GetPropertyStr(context_, global, name);
    std::string text;
    if (JS_IsString(value)) {
        std::size_t length = 0;
        const char* cString = JS_ToCStringLen(context_, &length, value);
        if (cString != nullptr) {
            text.assign(cString, length);
            JS_FreeCString(context_, cString);
        }
    }
    JS_FreeValue(context_, value);
    JS_FreeValue(context_, global);
    return text;
}

bool ThreadEngine::drainAvailableJobs(std::string* errorMessage)
{
    while (true) {
        JSContext* jobContext = nullptr;
        const int result = JS_ExecutePendingJob(runtime_, &jobContext);
        if (result < 0) {
            *errorMessage = exceptionText(jobContext != nullptr ? jobContext : context_);
            return false;
        }
        if (result == 0) {
            return true;
        }
    }
}

bool ThreadEngine::waitForResponse(std::chrono::steady_clock::time_point deadline,
                                   std::string* errorMessage)
{
    while (emitted_.empty()) {
        if (interrupted_.load()) {
            return false;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            timedOut_.store(true);
            return false;
        }

        JSContext* jobContext = nullptr;
        const int result = JS_ExecutePendingJob(runtime_, &jobContext);
        if (result < 0) {
            *errorMessage = exceptionText(jobContext != nullptr ? jobContext : context_);
            return false;
        }
        if (result == 0) {
            // A pending promise with no queued job: give the engine a moment to
            // settle instead of spinning on an empty job queue.
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    return true;
}

RawRender ThreadEngine::render(const RenderRequest& request, const std::atomic<bool>& cancel)
{
    RawRender raw;
    raw.rendererVersion = rendererVersion_;

    if (context_ == nullptr) {
        raw.error = RenderError{ErrorCode::runtime_unavailable, "embedded runtime is not started",
                                false};
        return raw;
    }

    const auto started = std::chrono::steady_clock::now();
    const auto timeout = request.limits.timeout.count() > 0 ? request.limits.timeout
                                                            : config_.defaultTimeout;
    deadline_ = started + timeout;
    interrupted_.store(false);
    timedOut_.store(false);
    emitted_.clear();

    const std::string line = protocol::encodeRequest(++requestId_, request);
    if (line.size() > protocol::kMaxRequestBytes) {
        raw.error = RenderError{ErrorCode::invalid_request, "request exceeds the wire limit", false};
        return raw;
    }

    JSValue global = JS_GetGlobalObject(context_);
    JSValue requestFunction = JS_GetPropertyStr(context_, global, "__renderloomRequest");
    if (!JS_IsFunction(context_, requestFunction)) {
        JS_FreeValue(context_, requestFunction);
        JS_FreeValue(context_, global);
        raw.error = RenderError{ErrorCode::runtime_unavailable,
                                "renderer bundle did not install the request entry point", false};
        broken_.store(true);
        return raw;
    }
    JSValue argument = JS_NewStringLen(context_, line.data(), line.size());
    JSValue callResult = JS_Call(context_, requestFunction, global, 1, &argument);
    JS_FreeValue(context_, argument);
    JS_FreeValue(context_, requestFunction);
    JS_FreeValue(context_, global);

    if (JS_IsException(callResult)) {
        const std::string text = exceptionText(context_);
        JS_FreeValue(context_, callResult);
        raw.error = RenderError{ErrorCode::render_failed, text, false};
        broken_.store(true);
        return raw;
    }
    JS_FreeValue(context_, callResult);

    std::string drainError;
    const bool responded = waitForResponse(deadline_, &drainError);
    raw.elapsedMs = static_cast<long long>(elapsedMs(started));

    if (cancel.load() || interrupted_.load()) {
        raw.error = RenderError{ErrorCode::cancelled, "request cancelled", false};
        broken_.store(true);
        return raw;
    }
    if (!responded && emitted_.empty()) {
        if (timedOut_.load()) {
            raw.error = RenderError{ErrorCode::timeout, "renderer timed out", false};
        } else if (drainError.find("out of memory") != std::string::npos) {
            raw.error = RenderError{ErrorCode::resource_limit, "renderer memory limit exceeded",
                                    false};
        } else if (!drainError.empty()) {
            raw.error = RenderError{ErrorCode::render_failed, drainError, false};
        } else {
            raw.error = RenderError{ErrorCode::internal, "renderer produced no response", false};
        }
        broken_.store(true);
        return raw;
    }

    protocol::Response response;
    std::string parseError;
    if (!protocol::decodeResponse(emitted_, &response, &parseError)) {
        raw.error = RenderError{ErrorCode::protocol_error, parseError, false};
        broken_.store(true);
        return raw;
    }
    if (response.id != std::to_string(requestId_)) {
        raw.error = RenderError{ErrorCode::protocol_error, "response id mismatch", false};
        broken_.store(true);
        return raw;
    }

    raw.ok = response.ok;
    if (response.ok) {
        raw.svg = std::move(response.svg);
    } else {
        raw.error = response.error;
    }
    if (response.elapsedMs > 0) {
        raw.elapsedMs = response.elapsedMs;
    }
    return raw;
}

void ThreadEngine::destroyContext()
{
    if (context_ != nullptr) {
        JS_FreeContext(context_);
        context_ = nullptr;
    }
    if (runtime_ != nullptr) {
        JS_FreeRuntime(runtime_);
        runtime_ = nullptr;
    }
    emitted_.clear();
}

int ThreadEngine::interruptHandler(JSContext* ctx, void* opaque)
{
    auto* self = static_cast<ThreadEngine*>(opaque);
    if (self->interrupted_.load()) {
        return 1;
    }
    if (std::chrono::steady_clock::now() > self->deadline_) {
        self->timedOut_.store(true);
        return 1;
    }
    return 0;
}

JSValue ThreadEngine::hostEmit(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* self = static_cast<ThreadEngine*>(JS_GetContextOpaque(ctx));
    if (self == nullptr || argc < 1) {
        return JS_UNDEFINED;
    }
    std::size_t length = 0;
    const char* text = JS_ToCStringLen(ctx, &length, argv[0]);
    if (text != nullptr) {
        self->emitted_.assign(text, length);
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

JSValue ThreadEngine::hostLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* self = static_cast<ThreadEngine*>(JS_GetContextOpaque(ctx));
    std::string message;
    for (int i = 0; i < argc; ++i) {
        const char* text = JS_ToCString(ctx, argv[i]);
        if (text != nullptr) {
            if (!message.empty()) {
                message += ' ';
            }
            message += text;
            JS_FreeCString(ctx, text);
        }
    }
    if (self != nullptr) {
        self->log(message);
    }
    return JS_UNDEFINED;
}

void ThreadEngine::rejectionTracker(JSContext* ctx,
                                    JSValueConst,
                                    JSValueConst reason,
                                    bool isHandled,
                                    void*)
{
    if (isHandled) {
        return;
    }
    const char* text = JS_ToCString(ctx, reason);
    if (text != nullptr) {
        JS_FreeCString(ctx, text);
    }
}

void ThreadEngine::installConsole(JSContext* ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue console = JS_NewObject(ctx);
    for (const char* level : {"log", "info", "warn", "error", "debug"}) {
        JS_SetPropertyStr(ctx, console, level,
                          JS_NewCFunction(ctx, &ThreadEngine::hostLog, level, 1));
    }
    JS_SetPropertyStr(ctx, global, "console", console);
    JS_FreeValue(ctx, global);
}

void ThreadEngine::log(std::string_view message) const
{
    if (config_.log && !message.empty()) {
        config_.log(message);
    }
}

} // namespace renderloom::detail

#else // RENDERLOOM_HAS_QUICKJS

namespace renderloom::detail {

std::unique_ptr<LaneEngine> createThreadEngine(ThreadEngineConfig)
{
    return nullptr;
}

} // namespace renderloom::detail

#endif // RENDERLOOM_HAS_QUICKJS

namespace renderloom::detail {

#if defined(RENDERLOOM_HAS_QUICKJS)
std::unique_ptr<LaneEngine> createThreadEngine(ThreadEngineConfig config)
{
    return std::make_unique<ThreadEngine>(std::move(config));
}
#endif

} // namespace renderloom::detail
