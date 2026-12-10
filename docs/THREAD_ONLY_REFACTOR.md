# THREAD_ONLY_REFACTOR：阶段性重构记录

- Status: In progress（T0 完成，T1 待开始）
- Date: 2026-12-10
- Scope: 删除内置 process runtime，保留 `RuntimeEnv`，把硬隔离移到宿主进程
- Related: [`ROADMAP.md`](ROADMAP.md)、[`STATUS.md`](STATUS.md)、[`Interface/Runtime.md`](Interface/Runtime.md)、[`PROTOCOL.md`](PROTOCOL.md)、[`Implement/ProcessRuntime.md`](Implement/ProcessRuntime.md)

> 本文件记录 thread-only 重构的基线、改动面、测试策略、风险与实施顺序。
> 它不定义接口行为；接口以 `docs/Interface/` 为准，计划状态以 `docs/STATUS.md` 为准。

## 1. 目标与边界

目标：

- 仓库内只保留 `ThreadRuntime` 这一种内置执行宿主；
- 保留公开 `RuntimeEnv` 抽象，允许宿主注入自己的 RuntimeEnv 代理；
- 删除 `ProcessRuntime`、qjs 子进程、`runtime-process` 组件和 NDJSON 线协议；
- 线程内 JSON 请求/响应桥接保留，作为实现细节；
- 需要崩溃/硬超时隔离的宿主采用“方式 A”：在独立进程中运行整个 `Renderer`，
  由宿主定义 IPC、worker 生命周期与结果关联；
- 用 thread golden SVG 替代 process/thread parity，作为行为回归基线。

不做：

- 不实现 Qt 控件、Markdown 解析或宿主 worker 进程；
- 不在本轮引入新的进程库（reproc/libuv/QProcess）；
- 不改变 R2 的 SVG 白名单计划；
- 不把 `RuntimeEnv`、`LanePool`、`JsEngine` 一次性全部折叠。

成功标准：

- `ctest --preset dev` 全绿；
- thread golden 覆盖现有 fixtures；
- 不再构建或链接 process 组件；
- 不再生成 qjs worker bundle；
- 文档明确“线程无崩溃隔离，隔离由宿主负责”。

## 2. 当前基线

截至本文件创建时：

- `master` 已包含 font fallback、顶层换行容错和决策文档；
- 代码仍同时提供 thread 与 process 两种运行时；
- `ctest --preset dev` 为 7/7；
- T0 已建立 13 个 thread golden 与线程故障用例；此后测试为 8/8；
- 没有 install/export、CI、Android 证据；
- R1（Qt 消费者）与 R2（SVG 策略）已延后，等待 thread-only 稳定。

当前 process 实现是 Linux/POSIX 原生实现：

- `fork`/`exec`/`pipe2`/`poll`/`waitpid`；
- `setpgid` + 进程组 `SIGKILL`；
- `RLIMIT_AS`/`RLIMIT_CPU`；
- qjs 子进程 + NDJSON v1。

它不是跨平台进程抽象，也不是 OS 沙箱。

## 3. 分支与历史

- `master`：thread-only 重构的目标分支；后续开发在此推进。
- `archive/process-runtime`：重构前的双运行时快照，仅作备份/对照。
  - 不要向该分支提交；
  - 不要把它 merge 回 master；
  - thread-only 稳定并完成验证后删除；
  - 若需要永久保留该历史，删除前先创建 tag，而不是保留活动分支。
- `feat/font-fallback-linebreaks` 已合并，仅剩历史上的分支标签；可删除。

## 4. 目标结构

```text
Renderer
  └─ RuntimeEnv (public, retained)
       └─ ThreadRuntime
            └─ LanePool (lanes)
                 └─ QuickJsEngine
                      └─ JsBridge (JSON request/response, internal)

Host process A (optional, outside the library)
  └─ Renderer + thread runtime + raster
       └─ host-defined IPC
```

保留 `RuntimeEnv` 的原因：

- 宿主可以注入自己的隔离代理；
- 测试可以注入故障/慢速运行时；
- Renderer 不需要知道执行宿主是内嵌线程还是宿主代理。

需要同步调整的语义：

- `RuntimeEnv::name()` 不再限定 `"thread"`/`"process"`；
- `shutdown()` 的注释从“child process”改为通用执行宿主；
- `RuntimeCapabilities` 描述任意 RuntimeEnv；仓库内只提供 thread；
- `RuntimeIsolation::process` 建议先保留，表示宿主代理的隔离级别。

## 5. 改动清单

### 5.1 公开接口

- 删除 `include/renderloom/ProcessRuntime.hpp`；
- `Runtime.hpp`：保留 `RuntimeEnv`，更新 name/shutdown 注释；
- `Capabilities.hpp`：更新“两个 shipped backend”的说明；
- `ThreadRuntime.hpp`：保持唯一内置工厂；
- `Errors.hpp`：`runtime_crashed`/`protocol_error` 是否保留给宿主代理，需要明确。

### 5.2 core / runtime

- 删除 `src/runtime/process/`；
- 保留 `src/runtime/LanePool.*`、`src/runtime/Engine.hpp`；
- 保留 `src/runtime/thread/ThreadRuntime.cpp`、`QuickJsEngine.*`；
- `src/core/WorkerProtocol.*` 改为内部 JSON 桥接，删除 NDJSON 行 framing、
  ready/shutdown 消息和进程专用字段；
- 不改变后处理、SVG 规范化、JobTable 的主体逻辑。

### 5.3 JS / bundle

- 删除 `js/src/worker-main.mjs`；
- 删除 `js/src/entry-mathjax-worker.mjs`、`entry-mermaid-worker.mjs`；
- 保留 `embed-main.mjs` 与 `handle-envelope.mjs`，去掉 shutdown/NDJSON 语义；
- `js/build.mjs` 只构建 `*-embed.mjs`，移除 `qjs:std` 与 process variant；
- 重新生成 `js/dist`；它仍是忽略产物。

### 5.4 CLI / tools

- 删除 `--runtime`、`--qjs` 与 process assembly；
- CLI 固定使用 thread；
- 删除 qjs 路径解析与“找不到 qjs”诊断；
- `tools/measure-peak-rss.sh` 去掉 qjs 子进程假设；
- QuickJS-ng 源码仍由 `fetch-deps` 拉取，但不再构建 qjs 可执行文件。

### 5.5 CMake / presets

- 删除 `renderloom_runtime_process` target 与 `RENDERLOOM_CLI_HAS_PROCESS_RUNTIME`；
- 删除测试对 process target/qjs 的依赖；
- 删除临时选项 `RENDERLOOM_ENABLE_PROCESS_RUNTIME`；
- `dev`/`release` 描述改为 thread runtime；
- `svg-only` 保持 thread runtime、无 raster；T1 删除 process 后 CLI 默认 thread，
  再恢复该 preset 的 CLI；
- `core-only` 保持无 runtime、无 raster、无 CLI；
- `test_cli_headless_qt` 的 target 条件改为 thread + qtsvg。

构建矩阵（确认目标）：

| Preset | Build type | Runtime | Raster | CLI | Tests |
|---|---|---|---|---|---|
| `dev` | RelWithDebInfo | thread + process（T1 前） | LunaSVG + QtSvg | ON | ON |
| `release` | Release | thread + process（T1 前） | LunaSVG + QtSvg | ON | OFF |
| `svg-only` | RelWithDebInfo | thread | OFF | OFF（T1 后 ON） | ON |
| `core-only` | RelWithDebInfo | OFF | OFF | OFF | ON（core only） |

### 5.6 tests

- 删除 `tests/test_process_runtime.cpp` 与 `tests/fixtures/workers/`；
- `tests/runtime_support.h` 删除 process helper；
- `tests/test_parity.cpp` 改为 thread vs golden；
- `tests/test_concurrency.cpp` 删除 process backend，补充 thread 故障用例；
- `tests/test_raster.cpp` 删除 process 分支；
- `tests/test_core.cpp` 更新/删除 ready 协议测试。

## 6. 测试策略

### 6.1 Golden 先行

删除 process 前：

1. 用当前 thread runtime 生成 13 个 fixtures 的 SVG；
2. 把 bundle 版本/hash 固定到 golden manifest；
3. 新增 thread vs golden 的精确比较；
4. 确认 process/thread parity 仍为 13/13；
5. 再删除 process。

Golden 建议保存完整 SVG，而不是只存 hash：出现差异时能直接定位尺寸、颜色、
文本或字体问题。更新 golden 必须是显式操作，不能由测试自动覆盖。

### 6.2 Thread 故障覆盖

删除 process 后需要补：

- JS 无限循环 → 超时/中断；
- 运行中取消；
- shutdown 时有排队/运行任务；
- bundle 启动失败、meta 不匹配、响应非法；
- QuickJS 堆上限/context 重置；
- 并发、队列满、句柄代际；
- 同一 lane 重启后的恢复。

线程内 QuickJS 原生崩溃无法安全模拟，只能文档说明，不能伪造测试。

### 6.3 验收

- `ctest --preset dev` 全绿；
- golden 覆盖 math/mermaid fixtures；
- CLI headless Qt 测试通过（thread + qtsvg）；
- 不存在 process component 的编译/链接；
- 文档不再宣称库内硬隔离。

## 7. 实施顺序

### T0：基线（不改行为）——已完成

- `tests/test_golden.cpp` 生成/比较 13 个 fixtures 的 thread golden；
- `tests/golden/manifest.json` 固定 embed bundle SHA-256 与 renderer 版本；
- `tests/test_thread_runtime.cpp` 增加 bundle 启动失败、协议错误、运行中取消、
  shutdown 挂起任务等用例；原有 timeout/OOM/cancel 保留；
- process/thread parity 仍保留，golden 已通过。

验收：`ctest --preset dev` 8/8 通过。

### T1：移除 process 表面

- 删除 `ProcessRuntime` 头/实现、CMake target、CLI 运行时选项；
- 删除 process 测试与 worker fixtures；
- 保留 `RuntimeEnv` 和 ThreadRuntime；
- 删除临时 `RENDERLOOM_ENABLE_PROCESS_RUNTIME`；
- `svg-only` 恢复 CLI，`core-only` 保持 core-only。

验收：thread-only 构建与测试通过；无 process 符号/目标。

### T2：移除 NDJSON 与 worker bundle

- `WorkerProtocol` 改为内部 `JsBridge`；
- 删除 ready/shutdown/NDJSON framing；
- 删除 worker JS 入口与 process variant；
- 重建 embed bundle。

验收：thread 请求/响应、超时、取消、错误路径通过；bundle 只含 embed 变体。

### T3：文档与测量

- 更新 Interface/Implement/Architecture/FLOW/DESIGN/README/AGENTS/STATUS；
- 删除 `docs/PROTOCOL.md` 或替换为线程桥接说明；
- 更新 `spikes/report.md`：process 数据标注为历史，补 thread-only 基准；
- 删除 `archive/process-runtime` 前做最终验证。

验收：文档无 process 当前能力残留；thread-only 基准可复现。

## 8. 风险与注意事项

| 风险 | 处理 |
|---|---|
| 失去硬取消、崩溃隔离、RLIMIT | 文档明确；需要隔离的宿主用方式 A |
| 失去 process/thread parity oracle | 先建立 thread golden |
| golden 随版本漂移 | 固定 bundle/manifest；更新 golden 必须显式 |
| thread 故障覆盖不足 | 补 T0 的故障用例 |
| `PROTOCOL.md` 是文档权威第 2 位 | 删除时同步更新 AGENTS 权威列表 |
| `svg-only` 语义变化 | 保持 thread + 无 raster；`core-only` 独立验证 core |
| API/CLI 破坏性变化 | 0.1.0 未冻结；README/ROADMAP 记录 |
| `RuntimeEnv` 语义被误删 | 保留接口，只删内置 process |
| qjs 依赖混淆 | QuickJS-ng 库保留；qjs 可执行文件删除 |

## 9. 待定决策

- `RuntimeIsolation::process` 是否保留：建议保留给宿主代理，仓库内只报告 thread；
- `JsEngine`/`LanePool` 是否在后续折叠：本轮不做，保留测试缝；
- T1 后 `svg-only` 是否恢复 CLI（默认 thread）；
- golden 的存储格式与更新命令；
- 是否 bump 版本（0.1.0 未冻结，可暂不 bump）；
- 宿主 worker 进程示例放在哪个外部仓库/目录。

## 10. 后续项目路径

thread-only 稳定后：

1. **R1 使能**：install/export、`find_package(RenderLoom)`、bundle 安装规则；
2. **R2**：pugixml 白名单、对抗语料、聚合丢弃日志；
3. **外部 Qt 消费者**：在 `rich-text-render` 中做 M0 适配器与 M1 控件模块；
4. **R3**：基础 CI、预构建 bundle/CLI、Release manifest；
5. **R5**：Android NDK 最小验证；
6. 之后才评估 C ABI、Windows 进程宿主等扩展。

R1/R2 重启的前提是 thread-only 验收通过；`archive/process-runtime` 在此之前保持不动。
