# Renderer

> `include/renderloom/Renderer.hpp`
> `namespace renderloom`

## 结构

```cpp
struct RendererStats {
    std::uint64_t submitted = 0;
    std::uint64_t completed = 0;
    std::uint64_t failed = 0;
    std::uint64_t cancelled = 0;
    std::uint64_t workerStarts = 0;
    std::uint64_t workerRestarts = 0;
};

using RenderCompletion = std::function<void(JobHandle, RenderResult)>;

struct RendererConfig {
    std::unique_ptr<RuntimeEnv> mathRuntime;
    std::unique_ptr<RuntimeEnv> mermaidRuntime;
    std::function<std::unique_ptr<SvgRasterizer>()> rasterizerFactory;
    int postProcessWorkers = 0;            // 0 = 由两个 runtime 的 lanes 之和推导
    std::size_t maxOutputBytes = 16 << 20;
    bool sanitizeSvg = true;
    LogCallback log;
};

class Renderer {
public:
    virtual ~Renderer();
    virtual JobHandle submit(RenderRequest, RenderCompletion) = 0;
    virtual bool cancel(JobHandle) = 0;
    virtual void cancelAll() = 0;
    virtual void shutdown() = 0;
    virtual RendererStats stats() const = 0;
    RenderResult renderSync(RenderRequest);
};

std::unique_ptr<Renderer> createRenderer(RendererConfig, std::string* errorMessage = nullptr);
```

## 契约

- `createRenderer` 校验两个 runtime 非空且 `RuntimeEnv::kind()` 与槽位一致；
  失败返回 `nullptr` 并填写 `errorMessage`。
- `submit`：
  - 先做请求校验；校验失败返回无效句柄，**不调用回调**；
  - 运行时队列满或正在关闭时返回无效句柄，同样不调用回调；
  - 接受的任务保证恰好回调一次（正常结果、错误、取消或 shutdown）。
- `cancel`：
  - 未知/已完成/已投递的句柄返回 false；
  - 排队中：从队列移除，回调 `cancelled`；
  - 执行中或后处理中：设置取消标志并中断执行宿主，回调 `cancelled`
    （已完成的光栅结果被丢弃）。
- `cancelAll` 等价于对当前所有活动句柄调用 `cancel`。
- `shutdown`：
  - 幂等，可从多个线程调用（后到者等待完成）；
  - 取消未完成任务、join 所有运行时与后处理线程、回收子进程；
  - 返回后不再调用任何回调；
  - 析构函数调用 `shutdown`，因此析构是阻塞的。
- `renderSync` 是非虚便利方法：内部 `submit` + 条件变量；禁止在回调内调用。
- `stats` 计数器在回调投递后更新；`workerStarts`/`workerRestarts` 汇总两个 runtime。

## 请求选项

| 字段 | 语义 |
|---|---|
| `display` | MathJax 使用独立公式或行内公式；Mermaid 忽略 |
| `wrapTopLevelLineBreaks` | 仅 MathJax display 模式。为 true 时，若源码没有顶层环境且存在顶层 `\\` 或 `\newline`，JS bundle 会包一层 `gathered`（存在顶层 `&` 时用 `aligned`）；默认 false，不改变 LaTeX 语义 |

`wrapTopLevelLineBreaks` 是容错选项，不是 Markdown 解析：实际换行仍由 MathJax 环境
决定；源码中已有 `\begin{...}`、行内公式、嵌套在 `\text{}`/矩阵中的 `\\`、
以及顶层带 `\tag`/`\notag`/`\nonumber` 的编号公式都不会被改写。

## Limits

`RenderRequest::limits` 的当前语义：

| 字段 | 语义 |
|---|---|
| `timeout` | 非零时覆盖执行宿主的默认请求超时 |
| `maxSourceBytes` | 非零时作为本请求的源码上限 |
| `maxOutputBytes` | 非零时收紧 `RendererConfig::maxOutputBytes`，不能放大 |
| `memoryBytes` | 保留字段；实际上限由 `RuntimeConfig::memoryLimitBytes` 在执行宿主启动时确定 |

## 线程

- `submit`/`cancel`/`cancelAll`/`stats` 线程安全；
- 回调在单一 completion 线程上串行执行，可能与其他回调同一线程但不会并发；
- 回调内允许 `cancel`，禁止销毁 `Renderer`、调用 `renderSync` 或 `shutdown`。

## 处理流程

```
submit
  -> 校验 + 分配 JobHandle
  -> RuntimeEnv::submit (对应 kind)
  -> 运行时完成（原始 SVG / 错误）
  -> 后处理池：规范化 SVG、可选光栅化（并行 worker）
  -> completion 队列
  -> completion 线程：复核取消状态、更新统计、回调、释放句柄
```

`RenderResult::timing.totalMs` 从提交时刻算到后处理完成，包含执行宿主启动时间；
`queueMs` 与 `renderMs` 由运行时测量，`postProcessMs` 由后处理池测量。
