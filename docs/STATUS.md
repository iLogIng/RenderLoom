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

测试：`ctest --preset dev` 7/7 通过（约 4 s）；`svg-only` 预设也能构建并通过可用用例。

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
- **进程运行时仅 POSIX**：Windows 需要新的执行宿主。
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

优先级、里程碑与验收见 [`ROADMAP.md`](ROADMAP.md)；以下为摘要。

1. 在具备 NDK 的环境执行 Android 证明（交叉编译 `libqjs.a`、JNI、资产 bundle、线程渲染）；
2. 补 install/export 与 `find_package(RenderLoom)`；
3. 评估 Windows 执行宿主（CreateProcess + 管道 + Job Object）；
4. 可选缓存接口与 single-flight；
5. 空闲 worker 退出与进程池复用；
6. 完整 SVG 白名单与对抗语料。
