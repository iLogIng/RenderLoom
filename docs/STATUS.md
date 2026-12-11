# 状态

- 版本：0.1.0（spike + 接口化重构，API 未冻结）
- 日期：2026-12-11
- 相关：[`ARCHITECTURE.md`](ARCHITECTURE.md)、[`Interface/README.md`](Interface/README.md)、[`Implement/README.md`](Implement/README.md)、[`spike-report.md`](spike-report.md)、[`perf-render.md`](perf-render.md)、[`Install.md`](Install.md)

## 1. 结论

桌面 Linux 上，spike 的核心假设成立，并且已经按接口纪律完成组件化：

- MathJax 3.2.2 与 Mermaid 13.0.0-alpha.3 都能脱离 DOM/Node，在内嵌
  QuickJS-ng 线程运行时中渲染；
- 47 个 fixtures 有 thread golden（15 Math + 32 Mermaid 类型）；
- 超时、取消、内存上限、队列上限都有确定行为；线程运行时没有崩溃隔离。
- SVG 输出经过 pugixml 有界解析与严格元素/属性/URL 策略；
- LunaSVG 与 QtSvg 都能产出位图，QtSvg 需要 8 位十六进制颜色归一化；
- 公开 API 是三个正交抽象（`Renderer`、`RuntimeEnv`、`SvgRasterizer`），
  宿主显式装配，没有全局注册表；
- CMake 已拆为 `core` / `runtime-thread` / `raster-lunasvg` / `raster-qtsvg` 组件；
- Android 证据缺失（本机没有 NDK），因此“移动端不依赖进程宿主”仍是待验证项。
- Qt 控件（`MarkdownPreviewWidget`）属于 `rich-text-render` 的外部消费者；本仓库只提供
  thread runtime、字体/换行、install/export 与 bundle 注入，不实现 Qt/Markdown 层。
- 运行时已收敛为 thread-only；需要硬隔离的宿主在独立进程中运行整个 `Renderer`。
- 公开 `RuntimeEnv` 保留为宿主注入点，但仓库内只提供 ThreadRuntime。

## 2. 已完成

| 阶段 | 内容 | 证据 |
|---|---|---|
| S0 | 独立 CMake 工程、公共 API、SVG 归一化、初始 13 个 fixtures | `tests/test_core.cpp` |
| S2 | 线程运行时（内嵌 QuickJS-ng）、中断、堆上限、恢复 | `tests/test_thread_runtime.cpp` |
| S3 | LunaSVG / QtSvg 位图 adapter、8 位 hex 归一化 | `tests/test_raster.cpp` |
| 调度 | 多 lane 并发、取消、队列上限、shutdown、句柄代际 | `tests/test_concurrency.cpp` |
| 接口化 | 抽象接口 + 工厂 + 显式注入、`JobHandle`、组件拆分、文档分层 | `docs/Interface`、`docs/Implement` |
| CLI | `render` / `batch` / `bench`，headless Qt 回归 | `test_cli_headless_qt` |
| 工具 | 依赖获取、bundle 构建、内存采样、CMake presets | `tools/`、`CMakePresets.json` |
| 字体/换行 | LunaSVG/QtSvg 显式字体注册（文件/内存）；顶层 `\\`/`\newline` 容错选项 | `test_raster.cpp`、`test_thread_runtime.cpp` |
| T0 | thread golden（初始 13 fixtures）与线程故障用例 | `test_golden.cpp`、`tests/golden/`、`test_thread_runtime.cpp` |
| T1 | 删除 process runtime/CLI/CMake/测试；thread-only 文档；保留 JSON bridge | `CMakePresets.json`、`tools/renderloom_cli.cpp` |
| T2 | `WorkerProtocol` 收敛为 `JsBridge`，删除 ready/shutdown 残留 | `src/core/JsBridge.*`、`js/src/handle-request.mjs` |
| T3 | 文档与 thread-only 测量收尾；spike 报告迁入 `docs/` | `docs/spike-report.md` |
| R1 | install/export、`find_package`、外部 consumer smoke test；Qt 外部验证待外部仓库 | `docs/Install.md` |
| R2 | pugixml 有界解析、SVG 策略、`svg_parse_failed`、聚合日志；fixtures 扩至 47 | `tests/test_svg_policy.cpp`、`tests/fixtures/`、`src/core/SvgDocument.cpp` |

测试：`ctest --preset dev` 7/7 通过；`svg-only` 5/5；
`core-only` 2/2；`release` 构建通过。

## 3. 测量摘要

thread-only 测量（2026-12-11；吞吐为单次复测，冷启动/RSS 为 2026-12-10 基线）：

| 场景 | 结果 |
|---|---|
| MathJax 300 任务，4 lanes | 线程 450.0/s；service p50 ≈ 6.2ms |
| Mermaid 120 任务，2 lanes | 线程 299.9/s；service p50 ≈ 2.1ms |
| 冷启动单次渲染 | math ≈ 0.10s；mermaid ≈ 0.32–0.34s |
| 峰值 RSS（math 4 lanes） | 105.2 MiB |
| 峰值 RSS（mermaid 2 lanes） | 76.8 MiB |
| 位图（mermaid 1360×370 @2x） | QtSvg 19ms 热/60ms 冷；LunaSVG ≈265ms |

完整表格与命令见 [`spike-report.md`](spike-report.md)、[`perf-render.md`](perf-render.md)、[`Install.md`](Install.md)。

## 4. 已知缺口

### P0（继续产品化前）

- **Android 无证据**：未安装 NDK，未验证 QuickJS-ng 交叉编译、JNI、资产加载、无 fork 运行。
- **线程运行时无崩溃隔离**：QuickJS C 代码或 bundle 原生崩溃会杀死宿主。

### P1（可用性）

- worker 常驻，没有空闲退出；QuickJS context 在 lane 生命周期内常驻。
- 没有请求缓存或 single-flight；重复输入由宿主去重。
- `submit` 队列满时只返回无效句柄，没有背压回调。
- LunaSVG 文本依赖显式字体注册；QtSvg 需要宿主 `QGuiApplication`。库不内置 CJK
  字体，LunaSVG 的字体 API 不接受 `.ttc`。
- `wrapTopLevelLineBreaks` 是容错选项，默认关闭；它不替代 Markdown 解析或规范
  LaTeX 写作。
- 请求级 `memoryBytes` 未生效；内存上限在 `RuntimeConfig` 启动时固定。
  `maxOutputBytes` 只能收紧 `RendererConfig` 的全局上限。
- 回调抛异常会被吞掉并记录日志，没有错误回调。
- 没有 bundle SHA-256 的运行时校验（由打包脚本/宿主负责）。
- Mermaid 13 为 alpha，API 可能变化；bundle 体积约 2MB。

## 5. 下一步

当前优先级、里程碑与验收见 [`ROADMAP.md`](ROADMAP.md)；
thread-only 的改动面、测试策略与实施顺序见 [`THREAD_ONLY_REFACTOR.md`](THREAD_ONLY_REFACTOR.md)。

1. **R1 外部验证**：内部 install/export 已完成；等待 `rich-text-render` 的 M0/M1 验证；
2. R3：首次运行并稳定 Linux CI；预构建 bundle/CLI 与 manifest；
3. R5：具备 NDK 后执行 Android 最小验证（交叉编译、资产 bundle、线程渲染）；
4. 可选缓存接口、空闲 worker 退出。
