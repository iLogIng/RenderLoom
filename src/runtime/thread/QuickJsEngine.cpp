#include "runtime/thread/QuickJsEngine.hpp"

#include "core/JsBridge.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstring>
#include <string>
#include <utility>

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

QuickJsEngine::QuickJsEngine(QuickJsEngineConfig config)
    : config_(std::move(config))
{
}

QuickJsEngine::~QuickJsEngine()
{
    shutdown();
}

void QuickJsEngine::reset()
{
    destroyContext();
}

void QuickJsEngine::shutdown()
{
    destroyContext();
}

bool QuickJsEngine::start(std::chrono::milliseconds readyTimeout, RenderError* error)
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

// 构建qjs引擎上下文
bool QuickJsEngine::createContext(RenderError* error)
{
    // 构建qjs引擎运行时
    runtime_ = JS_NewRuntime();
    if (runtime_ == nullptr) {
        error->code = RenderErrorCode::js_startup_failed;
        error->message = "cannot create a QuickJS runtime";
        return false;
    }
    // 引擎运行时参数
    JS_SetRuntimeInfo(runtime_, "RenderLoom embedded renderer");
    JS_SetMemoryLimit(runtime_, config_.memoryLimitBytes);
    JS_SetMaxStackSize(runtime_, config_.stackSizeBytes);
    JS_SetCanBlock(runtime_, false);
    // 超时与取消熔断
    // 注册心跳回调函数，若超时/接收到外部cancel信号，则返回异常并退出
    JS_SetInterruptHandler(runtime_, &QuickJsEngine::interruptHandler, this);
    JS_SetHostPromiseRejectionTracker(runtime_, &QuickJsEngine::rejectionTracker, this);

    // 运行上下文
    context_ = JS_NewContext(runtime_);
    if (context_ == nullptr) {
        JS_FreeRuntime(runtime_);
        runtime_ = nullptr;
        error->code = RenderErrorCode::js_startup_failed;
        error->message = "cannot create a QuickJS context";
        return false;
    }
    // 使用this指针将当前对象存入上下文
    JS_SetContextOpaque(context_, this);

    JSValue global = JS_GetGlobalObject(context_);
    JS_SetPropertyStr(context_, global, "__renderloomEmit",
                      JS_NewCFunction(context_, &QuickJsEngine::hostEmit, "__renderloomEmit", 1));
    JS_SetPropertyStr(context_, global, "__renderloomLog",
                      JS_NewCFunction(context_, &QuickJsEngine::hostLog, "__renderloomLog", 1));
    JS_FreeValue(context_, global);
    installConsole(context_);

    interrupted_.store(false);
    timedOut_.store(false);
    broken_.store(false);
    emitted_.clear();
    return true;
}

bool QuickJsEngine::loadBundle(std::chrono::milliseconds readyTimeout, RenderError* error)
{
    deadline_ = std::chrono::steady_clock::now() + readyTimeout;

    std::string evalError;
    if (!evalModule(&evalError)) {
        error->code = RenderErrorCode::js_startup_failed;
        error->message = "cannot evaluate the embedded renderer bundle: " + evalError;
        return false;
    }

    // Module evaluation may queue jobs (the shipped bundles have no top-level
    // await, but a future bundle could).
    if (!drainAvailableJobs(&evalError)) {
        error->code = RenderErrorCode::js_startup_failed;
        error->message = "renderer bundle initialization failed: " + evalError;
        return false;
    }

    return validateMeta(error);
}

bool QuickJsEngine::evalModule(std::string* errorMessage)
{
    if (!config_.bundleSource) {
        *errorMessage = "embedded renderer bundle is missing";
        return false;
    }
    const std::string& source = *config_.bundleSource;
    JSValue result = JS_Eval(context_, source.data(), source.size(), "renderloom-embed.mjs",
                             JS_EVAL_TYPE_MODULE);
    if (JS_IsException(result)) {
        *errorMessage = exceptionText(context_);
        return false;
    }
    JS_FreeValue(context_, result);
    return true;
}

bool QuickJsEngine::validateMeta(RenderError* error)
{
    const std::string metaText = readGlobalString("__renderloomMeta");
    if (metaText.empty()) {
        error->code = RenderErrorCode::protocol_error;
        error->message = "renderer bundle did not expose its metadata";
        return false;
    }

    nlohmann::json meta = nlohmann::json::parse(metaText, nullptr, false);
    if (meta.is_discarded() || !meta.is_object()) {
        error->code = RenderErrorCode::protocol_error;
        error->message = "renderer metadata is not valid JSON";
        return false;
    }
    const auto worker = meta.value("worker", std::string());
    if (worker != config_.workerName) {
        error->code = RenderErrorCode::protocol_error;
        error->message = "worker mismatch: expected " + config_.workerName + ", got " + worker;
        return false;
    }
    const int protocolVersion = meta.value("protocolVersion", 0);
    if (protocolVersion != jsbridge::kVersion) {
        error->code = RenderErrorCode::protocol_error;
        error->message = "unsupported protocol version " + std::to_string(protocolVersion);
        return false;
    }
    rendererVersion_ = meta.value("rendererVersion", std::string());
    return true;
}

std::string QuickJsEngine::readGlobalString(const char* name)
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

bool QuickJsEngine::drainAvailableJobs(std::string* errorMessage)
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

// 异步等待期间的事件循环检查
// 若js卡死在无法resolve的Promise中，挂载的interruptHandler无法触发，此时由该函数进行审查
bool QuickJsEngine::waitForResponse(std::chrono::steady_clock::time_point deadline,
                                   std::string* errorMessage)
{
    // qjs主机的响应结果仍为空
    while (emitted_.empty()) {
        // 中断
        if (interrupted_.load()) {
            return false;
        }
        // 超时
        if (std::chrono::steady_clock::now() >= deadline) {
            timedOut_.store(true);
            return false;
        }

        JSContext* jobContext = nullptr;
        // JS有待处理的任务
        const int result = JS_ExecutePendingJob(runtime_, &jobContext);
        if (result < 0) {
            *errorMessage = exceptionText(jobContext != nullptr ? jobContext : context_);
            return false;
        }
        // 任务队列为空
        if (result == 0) {
            // A pending promise with no queued job:
            // give the engine a moment to settle instead of spinning on an empty job queue.
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    return true;
}

// 向qjs主机发布渲染任务
EngineResult QuickJsEngine::render(const RenderRequest& request, const std::atomic<bool>& cancel)
{
    // 引擎执行结果
    EngineResult raw;
    raw.rendererVersion = rendererVersion_;

    if (context_ == nullptr) {
        raw.error = RenderError{RenderErrorCode::js_startup_failed, "embedded runtime is not started",
                                false};
        return raw;
    }

    // 记录启动时间
    const auto started = std::chrono::steady_clock::now();
    // 设定超时时长
    const auto timeout = request.limits.timeout.count() > 0
        ? request.limits.timeout
        : config_.defaultTimeout;
    // 死线节点
    deadline_ = started + timeout;
    // 中断
    interrupted_.store(false);
    // 超时
    timedOut_.store(false);
    // 发送
    emitted_.clear();

    // 编码的结果
    const std::string line = jsbridge::encodeRequest(++requestId_, request);
    if (line.size() > jsbridge::kMaxRequestBytes) {
        raw.error = RenderError{RenderErrorCode::invalid_request, "request exceeds the wire limit", false};
        return raw;
    }

    // quickjs-ng
    JSValue global = JS_GetGlobalObject(context_);
    // 获得定义好的js处理函数（唯一处理接口）
    JSValue requestFunction = JS_GetPropertyStr(context_, global, "__renderloomRequest");
    if (!JS_IsFunction(context_, requestFunction)) {
        JS_FreeValue(context_, requestFunction);
        JS_FreeValue(context_, global);
        raw.error = RenderError{RenderErrorCode::js_startup_failed,
                                "renderer bundle did not install the request entry point", false};
        broken_.store(true);
        return raw;
    }
    // 参数
    JSValue argument = JS_NewStringLen(context_, line.data(), line.size());
    // 调用js处理函数
    JSValue callResult = JS_Call(context_, requestFunction, global, 1, &argument);
    JS_FreeValue(context_, argument);
    JS_FreeValue(context_, requestFunction);
    JS_FreeValue(context_, global);

    if (JS_IsException(callResult)) {
        const std::string text = exceptionText(context_);
        JS_FreeValue(context_, callResult);
        raw.error = RenderError{RenderErrorCode::render_failed, text, false};
        broken_.store(true);
        return raw;
    }
    JS_FreeValue(context_, callResult);

    // 排空错误
    std::string drainError;
    const bool responded = waitForResponse(deadline_, &drainError);
    raw.elapsedMs = static_cast<long long>(elapsedMs(started));

    if (cancel.load() || interrupted_.load()) {
        raw.error = RenderError{RenderErrorCode::cancelled, "request cancelled", false};
        broken_.store(true);
        return raw;
    }
    if (!responded && emitted_.empty()) {
        if (timedOut_.load()) {
            raw.error = RenderError{RenderErrorCode::timeout, "renderer timed out", false};
        } else if (drainError.find("out of memory") != std::string::npos) {
            raw.error = RenderError{RenderErrorCode::memory_limit, "renderer memory limit exceeded",
                                    false};
        } else if (!drainError.empty()) {
            raw.error = RenderError{RenderErrorCode::render_failed, drainError, false};
        } else {
            raw.error = RenderError{RenderErrorCode::internal, "renderer produced no response", false};
        }
        broken_.store(true);
        return raw;
    }

    // 响应
    jsbridge::Response response;
    std::string parseError;
    // 从结束任务中解码响应
    if (!jsbridge::decodeResponse(emitted_, &response, &parseError)) {
        raw.error = RenderError{RenderErrorCode::protocol_error, parseError, false};
        broken_.store(true);
        return raw;
    }
    if (response.id != std::to_string(requestId_)) {
        raw.error = RenderError{RenderErrorCode::protocol_error, "response id mismatch", false};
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

void QuickJsEngine::destroyContext()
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

// 中断回调
int QuickJsEngine::interruptHandler(JSContext* ctx, void* opaque)
{
    (void)ctx;
    auto* self = static_cast<QuickJsEngine*>(opaque);
    // 外部中断
    if (self->interrupted_.load()) {
        return 1;
    }
    // 超时熔断
    if (std::chrono::steady_clock::now() > self->deadline_) {
        self->timedOut_.store(true);
        return 1;
    }
    return 0;
}

// qjs主机回传任务结果
JSValue QuickJsEngine::hostEmit(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* self = static_cast<QuickJsEngine*>(JS_GetContextOpaque(ctx));
    if (self == nullptr || argc < 1) {
        return JS_UNDEFINED;
    }
    std::size_t length = 0;
    const char* text = JS_ToCStringLen(ctx, &length, argv[0]);
    if (text != nullptr) {
        // 接收JSON响应体
        self->emitted_.assign(text, length);
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

// 主机日志
JSValue QuickJsEngine::hostLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* self = static_cast<QuickJsEngine*>(JS_GetContextOpaque(ctx));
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

void QuickJsEngine::rejectionTracker(JSContext* ctx,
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

void QuickJsEngine::installConsole(JSContext* ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue console = JS_NewObject(ctx);
    for (const char* level : {"log", "info", "warn", "error", "debug"}) {
        JS_SetPropertyStr(ctx, console, level,
                          JS_NewCFunction(ctx, &QuickJsEngine::hostLog, level, 1));
    }
    JS_SetPropertyStr(ctx, global, "console", console);
    JS_FreeValue(ctx, global);
}

void QuickJsEngine::log(std::string_view message) const
{
    if (config_.log && !message.empty()) {
        config_.log(message);
    }
}

} // namespace renderloom::detail
