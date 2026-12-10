# 状态

- 版本：0.1.0（spike + 接口化重构，API 未冻结）
- 日期：2026-12-10
- 相关：[`ARCHITECTURE.md`](ARCHITECTURE.md)、[`Interface/README.md`](Interface/README.md)、[`Implement/README.md`](Implement/README.md)、[`../spikes/report.md`](../spikes/report.md)

## 1. 结论

桌面 Linux 上，spike 的核心假设成立，并且已经按接口纪律完成组件化：

- MathJax 3.2.2 与 Mermaid 13.0.0-alpha.3 都能脱离 DOM/Node，在内嵌 QuickJS-ng 与
  qjs 子进程中渲染；
- 两条运行时对 13 个 fixtures 输出逐字节一致；
- 超时、取消、崩溃、内存上限、队列上限都有确定行为；
- LunaSVG 与 QtSvg 都能产出位图，QtSvg 需要 8 位十六进制颜色归一化；
- 公开 API 是三个正交抽象（`Renderer`、`RuntimeEnv`、`SvgRasterizer`），
  宿主显式装配，没有全局注册表；
- CMake 已拆为 `core` / `runtime-thread` / `runtime-process` / `raster-lunasvg` /
  `raster-qtsvg` 组件；
- Android 证据缺失（本机没有 NDK），因此“移动端不依赖 QProcess”仍是待验证项。
- Qt 控件（`MarkdownPreviewWidget`）属于 `rich-text-render` 的外部消费者；本仓库只提供
  thread runtime、字体/换行、install/export 与 bundle 注入，不实现 Qt/Markdown 层。
- 当前仍同时提供 thread 与 process；**已确认的未来方向是 thread-only**：R1/R2 后删除
  内置 process，硬隔离由宿主在独立进程中运行整个 `Renderer` 负责（见 ROADMAP §6）。

## 2. 已完成

| 阶段 | 内容 | 证据 |
|---|---|---|
| S0 | 独立 CMake 工程、公共 API、SVG 归一化、13 个 fixtures | `tests/test_core.cpp` |
| S1 | 进程运行时（qjs + NDJSON v1）、超时、崩溃重启、协议校验 | `tests/test_process_runtime.cpp` |
| S2 | 线程运行时（内嵌 QuickJS-ng）、中断、堆上限、恢复 | `tests/test_thread_runtime.cpp` |
| S2 | 双运行时输出对齐 | `tests/test_parity.cpp`，13/13 逐字节一致 |
| S3 | LunaSVG / QtSvg 位图 adapter、8 位 hex 归一化 | `tests/test_raster.cpp` |
| 调度 | 多 lane 并发、取消、队列上限、shutdown、句柄代际 | `tests/test_concurrency.cpp` |
| 接口化 | 抽象接口 + 工厂 + 显式注入、`JobHandle`、组件拆分、文档分层 | `docs/Interface`、`docs/Implement` |
| CLI | `render` / `batch` / `bench`，headless Qt 回归 | `test_cli_headless_qt` |
| 工具 | 依赖获取、bundle 构建、内存采样、CMake presets | `tools/`、`CMakePresets.json` |
| 字体/换行 | LunaSVG/QtSvg 显式字体注册（文件/内存）；顶层 `\\`/`\newline` 容错选项 | `test_raster.cpp`、`test_process_runtime.cpp`、`test_thread_runtime.cpp` |
| T0 | thread golden（13 fixtures）与线程故障用例 | `test_golden.cpp`、`tests/golden/`、`test_thread_runtime.cpp` |

测试：`ctest --preset dev` 8/8 通过（约 5 s）；`svg-only` 6 个用例中 2 个跳过，
`core-only` 只运行 core 用例；`release` 构建通过。

## 3. 测量摘要

接口化重构后复测（单机、中位数、系统负载约 2.8）：

| 场景 | 结果 |
|---|---|
| MathJax 300 任务，4 lanes | 进程 291/s，线程 295/s；service p50 ≈ 11ms |
| MathJax 300 任务，1 lane | 进程 126/s，线程 119/s；p50 ≈ 7ms |
| Mermaid 120 任务，2 lanes | 进程 222/s，线程 227/s |
| 冷启动单次渲染 | math ≈ 0.10s；mermaid ≈ 0.32–0.34s（两种运行时接近） |
| 峰值 RSS（math 4 lanes） | 进程 108.6 MiB；线程 105.2 MiB |
| 峰值 RSS（mermaid 2 lanes） | 进程 75.6 MiB；线程 76.8 MiB |
| 位图（mermaid 1360×370 @2x） | QtSvg 19ms 热/60ms 冷；LunaSVG ≈265ms |

完整表格与命令见 [`../spikes/report.md`](../spikes/report.md)。

## 4. 已知缺口

### P0（继续产品化前）

- **Android 无证据**：未安装 NDK，未验证 QuickJS-ng 交叉编译、JNI、资产加载、无 fork 运行。
- **进程运行时仅 POSIX**：当前仍存在；已计划在 R1/R2 后随 thread-only 删除，
  不再补 Windows process 宿主。
- **SVG 清洗不是安全白名单**：只移除脚本、事件属性与 `javascript:`。
- **线程运行时无崩溃隔离**：QuickJS C 代码或 bundle 原生崩溃会杀死宿主。
- **没有 install/export**：没有 `find_package(RenderLoom)` 与安装包规则。

### P1（可用性）

- worker 常驻，没有空闲退出；空闲时进程运行时会保留 qjs 子进程与内存。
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

1. **thread-only 重构**（当前阶段）：T0 已完成（golden + 线程故障测试），
   T1 删除 process/NDJSON/qjs worker；保留 `RuntimeEnv`；
2. R1 使能：install/export、`find_package(RenderLoom)` 与 bundle 安装规则；
   外部 Qt 控件在 `rich-text-render` 中验证；
3. R2：以 `third_party/pugixml` 做 DOM 解析与白名单；未知元素删除并继续；
4. R3：基础 Linux CI、预构建 bundle/CLI 与 manifest；
5. R5：具备 NDK 后执行 Android 最小验证（交叉编译、资产 bundle、线程渲染）；
6. 可选缓存接口、空闲 worker 退出与进程池复用。
