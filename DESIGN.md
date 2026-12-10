# RenderLoom Design

- Status：0.1.0 spike + 接口化重构；API 未冻结
- Date：2026-12-08
- Related：`AGENTS.md`、`docs/Interface/`、`docs/Implement/`、`docs/ARCHITECTURE.md`、
  `docs/PROTOCOL.md`、`docs/STATUS.md`、`spikes/report.md`

## 1. 定位

RenderLoom 是一个独立的、可嵌入的 SVG 渲染运行时：

- 宿主提交 MathJax / Mermaid 源码和参数；
- 库在进程内线程或独立子进程中执行 JavaScript；
- 输出规范化 SVG，可选栅格化为位图；
- 不包含会话、Provider、工具、UI、文档模型、缓存目录或应用配置。

它借鉴 SoulsEngine 的接口纪律：抽象接口、后端隐藏、工厂创建、显式注入、
接口文档与实现文档分离。它不复制 SoulsEngine 的 Engine、IGame、ServiceLocator
或 ECS，也不继承 locvas 的会话与文档耦合。

## 2. 目标与非目标

### 目标

- 将渲染内核从宿主中剥离；
- 同一套 JS 渲染代码可运行在 thread 与 process 两种执行宿主；
- 并发、超时、取消、内存上限、崩溃恢复是库内建语义；
- core 不依赖 Qt、QuickJS、LunaSVG 或具体文档模型；
- runtime 与 raster 可替换，宿主显式装配；
- 进程与线程运行时共享同一协议与 fixtures，输出可对齐。

### 非目标

- 聊天、会话、消息、Provider、Settings；
- Markdown 解析与文档排版；
- 网络访问、远程渲染、插件系统；
- 完整 SVG 安全白名单；
- UI 主循环或平台窗口；
- 持久化缓存；缓存去重由宿主负责。

## 3. 分层与组件

```
Host
  -> Renderer facade
       -> RuntimeEnv (math)
       -> RuntimeEnv (mermaid)
       -> PostPipeline
            -> SVG normalization
            -> optional SvgRasterizer
       -> completion thread

RuntimeEnv
  -> thread backend: QuickJS-ng + renderer-js bundle
  -> process backend: qjs child process + NDJSON v1 + renderer-js bundle

renderer-js
  -> MathJax 3.2.2
  -> Mermaid 13.0.0-alpha.3
  -> render glue / validation / deterministic theme

SvgRasterizer
  -> LunaSVG
  -> QtSvg
  -> host-provided adapter
```

依赖方向：`host -> selected components -> core -> standard library`；
第三方只进入对应后端实现，不进入公开头。

CMake 组件：

```
renderloom::core            类型、错误、句柄、门面、后处理、SVG 规范化、线协议
renderloom::runtime-thread  内嵌 QuickJS-ng
renderloom::runtime-process qjs 子进程（POSIX）
renderloom::raster-lunasvg  LunaSVG 位图
renderloom::raster-qtsvg    QtSvg 位图
renderloom::renderer        core 的门面别名
```

## 4. 公共抽象

### Renderer

宿主门面，拥有两个 `RuntimeEnv`、后处理池和 completion 线程。

```cpp
class Renderer
{
public:
    virtual JobHandle submit(RenderRequest, RenderCompletion) = 0;
    virtual bool cancel(JobHandle) = 0;
    virtual void cancelAll() = 0;
    virtual void shutdown() = 0;
    virtual RendererStats stats() const = 0;
    RenderResult renderSync(RenderRequest);
};
```

`renderSync()` 是阻塞便利接口，不能在 completion 回调中调用。

### RuntimeEnv

一个 kind 的 JavaScript 执行环境。

```cpp
class RuntimeEnv
{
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

`RuntimeEnv` 不暴露 `QThread`、`QProcess`、`JSContext` 或 qjs CLI。

### SvgRasterizer

只消费规范化后的 SVG，不执行 JavaScript。

```cpp
class SvgRasterizer
{
public:
    virtual std::string_view name() const = 0;
    virtual bool rasterize(std::string_view svg,
                           double intrinsicWidth,
                           double intrinsicHeight,
                           const RasterOptions&,
                           Bitmap*, RenderError*) = 0;
};
```

每个后处理 worker 创建自己的 rasterizer 实例；实现不要求线程安全。

### JobHandle

```cpp
struct JobHandle
{
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
};
```

句柄是弱引用。任务完成、取消或槽位复用后 generation 递增；旧句柄不能误取消新任务。
句柄由 Renderer 分配，运行时不自行发号，避免两个 runtime 出现句柄域冲突。

### 装配

```cpp
struct RendererConfig
{
    std::unique_ptr<RuntimeEnv> mathRuntime;
    std::unique_ptr<RuntimeEnv> mermaidRuntime;
    std::function<std::unique_ptr<SvgRasterizer>()> rasterizerFactory;
    int postProcessWorkers = 0;
    std::size_t maxOutputBytes = 16 << 20;
    bool sanitizeSvg = true;
    LogCallback log;
};
```

宿主显式创建两个运行时并注入；库内没有全局注册表、ServiceLocator 或环境变量搜索。

## 5. 运行时拓扑与线程模型

```
Renderer (core)
  -> JobTable
  -> mathRuntime (N lanes)
  -> mermaidRuntime (M lanes)
  -> PostPipeline (N + M workers by default)
  -> completion queue + completion thread
  -> stats
```

三层并发：

1. runtime lanes：每 lane 一个引擎，串行执行 JS；
2. post-processing workers：并行 SVG 规范化与 raster；
3. completion thread：串行投递宿主回调。

一个任务：`submit -> validate -> runtime lane -> post-process -> completion`。

- runtime lane 与后处理池分离，避免 rasterizer 阻塞 JS 执行；
- 后处理失败不重跑 JS；
- `timing.queueMs/renderMs` 由运行时测量，`postProcessMs` 由后处理池测量，
  `totalMs` 从提交算到后处理完成（含执行宿主启动）。

## 6. 执行宿主

### process runtime

- POSIX；qjs 子进程；NDJSON v1；
- 崩溃、超时、内存上限可以丢弃进程并重建；
- `RLIMIT_AS` / `RLIMIT_CPU`；杀进程组；写管道时屏蔽并消费 SIGPIPE；
- 适合桌面隔离；
- Windows 需要新的 `CreateProcess` + Job Object 实现；
- Android 不把 QProcess 作为核心方案。

### thread runtime

- 嵌入 QuickJS-ng；每 lane 一个 `JSRuntime`/`JSContext`；
- QuickJS 堆上限与中断处理器；
- 中断/超时后销毁并重建 context，不复用不一致状态；
- Android/iOS 可行路径；
- 无线程级崩溃隔离：原生崩溃会杀死宿主；
- 回调线程和取消语义由接口文档明确。

`RuntimeCapabilities` 暴露 `isolation`、`hardCancel`、`memoryLimit`、
`maxConcurrentJobs`，不假装两种后端等价。

## 7. 后处理与 SVG 规范化

PostPipeline 按固定步骤处理：

1. 解析根 `<svg>` 的 `width`/`height`/`viewBox`；
2. 将 `ex`/`em`/`pt`/`pc`/`in`/`cm`/`mm`/无单位换算为 CSS 像素；
3. 百分比回退 `viewBox`；
4. 补齐缺失尺寸与 `viewBox`；
5. `#RRGGBBAA` 展开为颜色与 `fill-opacity`/`stroke-opacity`；
6. `currentColor` 替换为请求主题前景色；
7. 移除 `script`、`on*` 事件属性、`javascript:` 链接；
8. 其余内容按字节保留。

该层是嵌入兼容与基础清洗，不是安全白名单。

## 8. 光栅化

- 默认输出 SVG；bitmap 是可选输出；
- LunaSVG 与 QtSvg 是独立 adapter，不进入 core；
- raster 失败不丢弃已生成的 SVG，结果带错误码；
- QtSvg 需要宿主 `QGuiApplication`；CLI 在 `--raster qtsvg` 时自动 headless；
- LunaSVG 的文本质量依赖字体发现或宿主注册字体；
- 未装配 rasterizer 时位图请求返回 `raster_unavailable`，纯 SVG 请求照常。

## 9. 错误模型

| code | 语义 | 典型来源 |
|---|---|---|
| `invalid_request` | 请求不合法 | 门面校验、worker 校验 |
| `unsupported_kind` | 运行时服务错误 kind | RuntimeEnv |
| `source_too_large` | 源码超限 | 门面 / worker |
| `result_too_large` | 输出超限 | 门面 / worker |
| `js_startup_failed` | bundle/进程/context 初始化失败 | 执行宿主 |
| `render_failed` | 渲染器正常报告失败 | MathJax / Mermaid |
| `timeout` | 请求超时 | 执行宿主 |
| `cancelled` | 显式取消 | 调度层 |
| `shutdown` | 关闭导致取消 | 调度层 |
| `memory_limit` | JS 堆上限 | 线程运行时 |
| `runtime_crashed` | 子进程退出 | 进程运行时 |
| `protocol_error` | 版本/消息不匹配 | 运行时 |
| `raster_failed` / `raster_unavailable` | 位图失败/缺失 | adapter / 门面 |
| `internal` | 不变量破坏 | 任意 |

规则：`code` 是稳定契约，`message` 只用于诊断；`retryable` 是提示，库不自动重试；
异常不跨越接口。

## 10. 命名与构建目标

```
C++ namespace: renderloom
CMake package: RenderLoom
facade target: renderloom::renderer
component targets: renderloom::core / ::runtime-thread / ::runtime-process
                   / ::raster-lunasvg / ::raster-qtsvg
CLI: renderloom
Android module（预留）: renderloom-render
```

公开头：`include/renderloom/*.hpp`，CamelCase。内部头位于 `src/`，同样使用 `.hpp`。
不提前冻结 Android applicationId、仓库组织或命名空间别名。

## 11. 代码风格与接口纪律

- C++20；4 空格；行宽 100；`#pragma once`；
- 文件名 PascalCase；类/枚举 PascalCase；函数/变量 camelCase；
- 成员 `m_camelCase`；静态成员 `s_camelCase`；常量 `kPascalCase`；
- 公开接口不出现第三方类型，不出现宿主或 UI 概念；
- 接口是纯虚类，工厂返回 `std::unique_ptr`；实现放进 `src/`；
- 快照参数按值传递，只读字符串用 `std::string_view`；
- 错误码返回，异常不跨界；
- 注释解释职责、所有权、线程和失败行为。

项目提交 `.clangd`，让 clangd 使用 `build/dev/compile_commands.json`；
compile database 是 CMake 生成物，不进入源码树，也不作为接口契约。

## 12. 第三方依赖策略

- 同一库只有一个来源，不同时使用系统包、vendor 与 submodule；
- 小型单头库 vendor（`nlohmann/json`、`stb_image_write`）；
- 需要随源码固定 revision 的库由脚本获取（QuickJS-ng）；
- system / find_package 依赖（LunaSVG、Qt）只由对应 adapter 使用；
- MathJax / Mermaid / esbuild 由 npm lockfile 固定，Node 只在构建期存在；
- 版本、许可证、分发义务记录在 `THIRD_PARTY.md` 与 `third_party/README.md`；
- 第三方头文件不得进入公开接口。

## 13. 性能与资源包络

测量方法：单机、固定 fixtures、中位数采样；命令与数据见 `spikes/report.md`。

当前量级（桌面 Linux，12 vCPU）：

| 指标 | 量级 |
|---|---|
| MathJax 热渲染 | JS 6–10 ms/任务 |
| Mermaid 热渲染 | JS 2–3 ms/任务（worker 内解析缓存） |
| 冷启动 | math ≈ 0.10 s；mermaid ≈ 0.32 s |
| 吞吐（4 lanes，math） | ≈ 290–300 任务/s |
| 峰值 RSS（math 4 lanes） | ≈ 105–110 MiB |
| QtSvg vs LunaSVG（Mermaid） | ≈ 19 ms vs ≈ 265 ms |

这些是量级而非 SLA；改动执行宿主、bundle 或后处理池时需要重测。

## 14. 确定性与兼容性

- MathJax 对同一输入确定输出；
- Mermaid 固定 seed、字面颜色、关闭 CSS 变量输出；
- process 与 thread 对同一 fixtures 输出逐字节一致（13/13）；
- bundle 构建可复现，manifest 记录 SHA-256 与大小；
- API 0.x：允许破坏性变更，但必须先改 `docs/Interface/` 并说明迁移；
- 进程线协议 v1 是内部契约，不作为公共扩展承诺；
- 渲染器/bundle 版本进入宿主缓存键，升级需使旧缓存失效。

## 15. 安全边界

- JS bundle 是随包分发的受信任代码；源码是不可信输入；
- 进程运行时提供资源限制，不是 OS 沙箱；
- 线程运行时没有崩溃隔离；
- SVG 清洗是兼容层，不是完整白名单；
- 不提供网络、文件系统或宿主对象给 JS；
- 不把源码、SVG、用户内容或密钥写进持久日志。

## 16. 关键决策与被否方案

| 决策 | 选择 | 被否方案与原因 |
|---|---|---|
| 公开形态 | 抽象接口 + 工厂 | 具体类 + 枚举配置：后端不可替换，测试无法注入替代运行时 |
| 依赖注入 | 显式装配 | 全局注册表 / ServiceLocator：隐式全局状态，Android 裁剪困难 |
| 句柄 | `index + generation` | 单调 `uint64` id：无法表达槽位复用与失效，长期运行会无限增长 |
| 运行时数量 | 每 kind 一个 RuntimeEnv | 单 runtime 同时管 math/mermaid：bundle、lane 与内存策略无法独立 |
| 桌面默认 | process | thread 默认：失去崩溃隔离；实测线程并不显著更快 |
| 后处理位置 | 独立 worker 池 | 运行时内做 raster：执行宿主耦合光栅库；completion 线程做 raster：串行化 |
| 渲染器扩展 | JS bundle + 数据描述 | 每引擎一个 C++ 类：行为全在 JS，C++ 类会变成空壳并分散知识 |
| 公开类型 | 标准 C++ | Qt 类型：限制 Android、非 Qt 宿主与 ABI |
| 错误通道 | 错误码 | 异常跨 ABI：不稳定且宿主难以统一处理 |
| 协议 | 内部 v1 | 公共协议：在 API 冻结前承诺过重 |

> 2026-12-10 后续方向（已确认，待实施）：删除内置 process runtime，改为 thread-only；
> 需要硬隔离的宿主在独立进程中运行整个 `Renderer`，由宿主定义 IPC。表中的
> “桌面默认 process”、`runtime-process` 组件和 NDJSON v1 描述的是当前实现；
> R1/R2 验证后再更新本文与实现。

## 17. 开放问题

- Android NDK/JNI 构建、资产加载与 `isolatedProcess` 是否需要；
- Windows 进程运行时的实现与分发；
- 缓存接口是否进入库，还是只提供稳定 cache key；
- `install/export` 与 `find_package(RenderLoom)` 的包布局；
- SVG 完整白名单与 XML 解析依赖的取舍；
- idle worker 退出与进程池复用策略；
- 回调异常是否暴露为错误事件；
- 线程运行时 OOM 后的恢复质量；
- Mermaid 13 alpha 的 API 稳定性与升级策略。

## 18. 目录

```
include/renderloom/        公共头（CamelCase .hpp）
src/core/                  门面、JobTable、PostPipeline、SvgDocument、WorkerProtocol
src/runtime/               公共 lane 调度
src/runtime/thread/        QuickJS-ng 线程运行时
src/runtime/process/       qjs 进程运行时
src/raster/                LunaSVG / QtSvg adapter
js/                        bundle 构建输入与 dist（Node 仅构建时）
tools/                     CLI、依赖获取、bundle 构建、测量
tests/                     CTest 与 fixtures
docs/Interface/            接口契约
docs/Implement/            后端实现说明
```

## 19. 当前状态与缺口

已完成：

- 桌面 Linux 上 thread/process 双运行时；
- 13 个 fixtures 逐字节一致；
- 超时、取消、崩溃、内存上限、队列上限；
- LunaSVG/QtSvg 位图；
- 接口化重构与 CMake 组件拆分；
- CLI、bundle 构建、测试与基准。

缺口：

- Android NDK/JNI 证据缺失；
- 进程运行时仅 POSIX（计划随 thread-only 删除）；
- 没有 install/export 与 `find_package(RenderLoom)`；
- 线程运行时无崩溃隔离；
- 没有缓存、背压、空闲 worker 退出；
- SVG 不是完整安全白名单；
- Mermaid 13 为 alpha；
- 回调异常处理、字体环境、bundle 运行时校验仍需完善；
- 没有 CI。

## 20. 设计原则

- 依赖抽象，而不是第三方库接口；
- 后端实现不进入公开头；
- 只有真实多实现才抽象；QuickJS-ng 暂不插件化；
- 先让 process/thread 共享 conformance，再讨论优化；
- 不把应用级便利演变成库级耦合；
- 任何安全承诺必须与实现的隔离级别一致；
- 性能数据以可复现的测量方法为准，不用单次结果做承诺。

RenderLoom 是渲染内核；locvas、SoulsEngine 或其他应用是消费者。
