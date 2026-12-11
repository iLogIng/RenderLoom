#pragma once

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

#include "renderloom/Types.hpp"
#include "runtime/Engine.hpp"
#include "quickjs.h"

namespace renderloom::detail {

struct QuickJsEngineConfig {
    // Shared by every lane; the bundle text is large and is never mutated.
    std::shared_ptr<const std::string> bundleSource;
    std::string workerName;   // "mathjax" or "mermaid-full"
    std::string expectedRendererVersion;
    std::chrono::milliseconds defaultTimeout{10000};
    std::size_t memoryLimitBytes = 192ull * 1024 * 1024;
    std::size_t stackSizeBytes = 4ull * 1024 * 1024;
    LogCallback log;
};

// One embedded QuickJS-ng runtime/context. Not thread-safe; one lane owns it.
class QuickJsEngine final : public JsEngine
{
public:
    explicit QuickJsEngine(QuickJsEngineConfig config);
    ~QuickJsEngine() override;

    [[nodiscard]] const char* name() const override { return "thread"; }

    bool start(std::chrono::milliseconds readyTimeout, RenderError* error) override;
    EngineResult render(const RenderRequest& request,
                        const std::atomic<bool>& cancel) override;
    void interrupt() override { interrupted_.store(true); }
    void reset() override;
    void shutdown() override;

private:
    bool createContext(RenderError* error);
    bool loadBundle(std::chrono::milliseconds readyTimeout, RenderError* error);
    void destroyContext();
    bool waitForResponse(std::chrono::steady_clock::time_point deadline, std::string* errorMessage);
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

    QuickJsEngineConfig config_;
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

} // namespace renderloom::detail
