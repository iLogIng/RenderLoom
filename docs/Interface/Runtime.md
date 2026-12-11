# Runtime

> `include/renderloom/Runtime.hpp`
> `include/renderloom/ThreadRuntime.hpp`
> `namespace renderloom`

## 结构

```cpp
struct RuntimeStats {
    std::uint64_t workerStarts = 0;
    std::uint64_t workerRestarts = 0;
};

struct RuntimeConfig {
    Kind kind = Kind::math;
    int lanes = 1;
    int maxQueue = 256;
    std::chrono::milliseconds readyTimeout{5000};
    std::chrono::milliseconds requestTimeout{10000};
    std::size_t memoryLimitBytes = 192 << 20;
    std::size_t stackSizeBytes = 4 << 20;
    std::size_t maxOutputBytes = 16 << 20;
    std::string expectedRendererVersion;
    LogCallback log;
};

struct RuntimeResult {
    bool ok;
    std::string svg;              // 未规范化
    RenderError error;
    std::string rendererVersion;
    double queueMs;
    double renderMs;
};

class RuntimeEnv {
public:
    virtual std::string_view name() const = 0;
    virtual Kind kind() const = 0;
    virtual RuntimeCapabilities capabilities() const = 0;
    virtual bool submit(JobHandle, const RenderRequest&, RuntimeCompletion) = 0;
    virtual bool cancel(JobHandle) = 0;
    virtual void cancelAll() = 0;
    virtual void shutdown() = 0;
    virtual RuntimeStats stats() const = 0;
};
```

工厂：

```cpp
std::unique_ptr<RuntimeEnv> createThreadRuntime(const ThreadRuntimeConfig&,
                                                std::string* error = nullptr);
```

`ThreadRuntimeConfig` 增加 `embeddedBundle`（模块源码文本）。

## 契约

- 一个 `RuntimeEnv` 只服务一个 kind；`submit` 收到其他 kind 返回 false。
- `submit` 在队列满或关闭时返回 false，且不产生回调；返回 true 时保证恰好一次完成。
- `cancel` 对排队任务移除并立即完成；对执行中任务中断执行宿主；
  两种情况都由运行时回调一次 `cancelled`。
- `shutdown` 取消所有任务、join 所有 lane；返回后不再调用完成回调。幂等。
- `RuntimeResult::svg` 是渲染器原始输出，规范化由 `Renderer` 的后处理负责。
- `queueMs` 从提交到 lane 领取任务，`renderMs` 是 worker 自报的 JS 渲染耗时。

## 能力

```cpp
struct RuntimeCapabilities {
    RuntimeIsolation isolation;   // 内置运行时为 thread
    bool hardCancel;              // 内置 thread 为 false（协作式中断）
    bool memoryLimit;             // QuickJS 堆上限
    std::uint32_t maxConcurrentJobs;
};
```

仓库内只提供 thread 实现；`RuntimeEnv` 仍是公开注入点，宿主可以提供自己的
隔离代理并报告不同能力。

## 后端要点

- 线程运行时：每 lane 一个 `JSRuntime`/`JSContext`；超时/取消通过 interrupt handler；
  失败后销毁 context；QuickJS 原生崩溃会杀死宿主进程。
- 需要崩溃/硬超时隔离的宿主应在独立进程中运行整个 `Renderer`，而不是依赖
  `RuntimeEnv` 的进程内实现。
