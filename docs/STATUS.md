# 状态

- 版本：0.1.0（spike，API 未冻结）
- 日期：2026-12-08
- 相关：[`ARCHITECTURE.md`](ARCHITECTURE.md)、[`PROTOCOL.md`](PROTOCOL.md)、[`../spikes/report.md`](../spikes/report.md)

## 1. 结论

桌面 Linux 上，spike 的核心假设成立：

- MathJax 3.2.2 与 Mermaid 13.0.0-alpha.3 都能脱离 DOM/Node，在内嵌 QuickJS-ng 与
  qjs 子进程中渲染；
- 两条运行时对 13 个 fixtures 输出逐字节一致；
- 超时、取消、崩溃、内存上限、队列上限都有确定行为；
- LunaSVG 与 QtSvg 都能产出位图，QtSvg 需要 8 位十六进制颜色归一化；
- Android 证据缺失（本机没有 NDK），因此“移动端不依赖 QProcess”仍是待验证项。

## 2. 已完成

| 阶段 | 内容 | 证据 |
|---|---|---|
| S0 | 独立 CMake 工程、公共 API、SVG 归一化、13 个 fixtures | `tests/test_core.cpp` |
| S1 | 进程运行时（qjs + NDJSON v1）、超时、崩溃重启、协议校验 | `tests/test_process_runtime.cpp` |
| S2 | 线程运行时（内嵌 QuickJS-ng）、中断、堆上限、恢复 | `tests/test_thread_runtime.cpp` |
| S2 | 双运行时输出对齐 | `tests/test_parity.cpp`，13/13 逐字节一致 |
| S3 | LunaSVG / QtSvg 位图 adapter、8 位 hex 归一化 | `tests/test_raster.cpp` |
| 调度 | 多 lane 并发、取消、队列上限、shutdown | `tests/test_concurrency.cpp` |
| CLI | `render` / `batch` / `bench`，headless Qt 回归 | `test_cli_headless_qt` |
| 工具 | 依赖获取、bundle 构建、内存采样、CMake presets | `tools/`、`CMakePresets.json` |

测试：`ctest --preset default` 7/7 通过（约 3.5s）。

## 3. 测量摘要

| 场景 | 结果 |
|---|---|
| MathJax 300 任务，4 lanes | 进程 390/s，线程 404/s；单任务 render+post p50 ≈ 8ms |
| Mermaid 120 任务，2 lanes | 进程 271/s，线程 281/s；p50 ≈ 2–3ms（worker 内解析缓存生效） |
| 冷启动单次渲染 | math ≈ 0.08–0.12s；mermaid ≈ 0.28–0.34s（两种运行时接近） |
| 峰值 RSS（math 4 lanes） | 进程 108.1 MiB；线程 106.8 MiB |
| 峰值 RSS（mermaid 2 lanes） | 进程 75.1 MiB；线程 80.2 MiB |
| 位图（mermaid 1360×370 @2x） | QtSvg 19ms 热/60ms 冷；LunaSVG ≈265ms |

完整表格与命令见 [`../spikes/report.md`](../spikes/report.md)。

## 4. 已知缺口

### P0（继续产品化前）

- **Android 无证据**：未安装 NDK，未验证 QuickJS-ng 交叉编译、JNI、资产加载、无 fork 运行。
- **进程运行时仅 POSIX**：Windows 需要新的执行宿主。
- **SVG 清洗不是安全白名单**：只移除脚本、事件属性与 `javascript:`；没有 XML 白名单、
  `foreignObject`/外部资源策略。
- **线程运行时无崩溃隔离**：QuickJS C 代码或 bundle 原生崩溃会杀死宿主；中断只能打断
  JS 执行，不能打断 C 代码或阻塞分配。
- **没有 install/export**：只支持源码内构建，没有 `find_package(RenderLoom)`。

### P1（可用性）

- worker 常驻，没有空闲退出；空闲时进程运行时会保留 qjs 子进程与内存。
- 没有请求缓存或 single-flight；重复输入由宿主去重。
- `submit` 队列满时只返回 `kInvalidJobId`，没有背压回调。
- LunaSVG 文本依赖字体发现/注册，跨机器输出不一致；QtSvg 需要宿主 `QGuiApplication`。
- 回调抛异常会被吞掉并记录日志，没有错误回调。
- 没有 bundle SHA-256 的运行时校验（校验由打包脚本/宿主负责）。
- Mermaid 13 为 alpha，API 可能变化；bundle 体积约 2MB。

## 5. 下一步

1. 在具备 NDK 的环境执行 Android 证明（交叉编译 `libqjs.a`、JNI、资产 bundle、线程渲染）；
2. 评估 Windows 执行宿主（CreateProcess + 管道 + Job Object）；
3. 引入可选缓存接口与 single-flight，保持宿主可关闭；
4. 增加子进程空闲退出与进程池复用策略；
5. 完整 SVG 白名单与对抗语料；
6. 冻结第一版公共 API 并补 install/export。
