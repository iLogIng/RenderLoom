# 渲染库 Spike 报告

- 状态：完成（桌面 Linux）；Android 证据缺失
- 日期：2026-12-08
- 版本：RenderLoom 0.1.0（spike + 接口化重构）
- 相关：[`docs/ARCHITECTURE.md`](../docs/ARCHITECTURE.md)、[`docs/Interface/README.md`](../docs/Interface/README.md)、[`docs/Implement/README.md`](../docs/Implement/README.md)、[`docs/STATUS.md`](../docs/STATUS.md)

## 1. 问题

从产品应用中剥离渲染内核后，需要回答：

1. MathJax 与 Mermaid 能否脱离宿主、DOM 和 Node 独立渲染？
2. 同一能力能否同时提供进程运行时与线程运行时？
3. SVG 到 bitmap 能否由可替换的 adapter 完成？
4. 没有 `QProcess` 的平台上，线程运行时是否可行？
5. 库能否以“接口 + 显式装配”的形式交付，而不是一个可执行程序？

## 2. 环境

| 项 | 值 |
|---|---|
| 发行版 | Fedora 44，Linux 7.3.7-200.fc44.x86_64 |
| CPU / 内存 | 12 vCPU / 15 GiB |
| 编译器 | GCC 16.2.1，C++20 |
| 构建 | CMake 4.3.0，Ninja |
| 运行时 | QuickJS-ng v0.18.0（commit `d7215b0`） |
| MathJax | 3.2.2（mathjax-full） |
| Mermaid | 13.0.0-alpha.3 |
| 位图 | LunaSVG 3.5.0；Qt 6.11.2（Gui + Svg） |
| 构建期工具 | Node.js 22.23.1，npm 11.18.0，esbuild 0.25.0 |

Android NDK：未安装（`~/Android` 下没有 `ndk-build`/`toolchains`），S4 未执行。

复测时系统负载约 2.8（1 分钟平均），吞吐数字与首轮 spike 不完全可比；
所有数字都是同一台机器、同一组 fixtures 的中位数。

## 3. 方法

- fixtures：7 个 TeX（含 CJK、cases、matrix、行内公式），6 个 Mermaid
  （flowchart、sequence、class、state、pie、gantt）；
- 吞吐：一次性提交 N 个任务，统计从第一次提交到最后一次回调的墙钟时间；
- 每个配置运行 3 次，取吞吐中位数；`serviceMs` = `render + postProcess`；
- `renderJsMs` = worker 自报的 JS 渲染耗时；
- 冷启动：单独进程渲染一次，取 5 次；
- 峰值 RSS：每 20ms 汇总 `renderloom` 与 `qjs` 进程 RSS；
- 对齐：同一 fixtures 在进程与线程运行时分别渲染，比较完整 SVG 字符串。

运行命令：

```bash
tools/fetch-deps.sh
tools/build-renderers.sh
cmake --preset dev && cmake --build --preset dev
ctest --preset dev

build/dev/renderloom bench --kind math    --count 300 --workers 4 --runtime thread
build/dev/renderloom bench --kind mermaid --count 120 --workers 2 --runtime process
tools/measure-peak-rss.sh -- build/dev/renderloom bench --kind math --count 300 --workers 4 --runtime process
```

## 4. 结果

### 4.1 MathJax 吞吐（300 任务，7 fixtures）

| 运行时 | lanes | 墙钟 ms | 吞吐 /s | service p50 | service p90 | JS p50 |
|---|---:|---:|---:|---:|---:|---:|
| 进程 | 1 | 2390 | 126 | 7.1 | 12.3 | 7.0 |
| 线程 | 1 | 2526 | 119 | 7.1 | 14.2 | 7.0 |
| 进程 | 2 | 1560 | 192 | 9.1 | 16.2 | 9.0 |
| 线程 | 2 | 1531 | 196 | 9.1 | 16.1 | 9.0 |
| 进程 | 4 | 1030 | 291 | 11.2 | 21.2 | 11.0 |
| 线程 | 4 | 1016 | 295 | 11.2 | 21.2 | 11.0 |

- 两种运行时的单任务 JS 耗时相同（同一 bundle）；差异在调度、传输与启动成本；
- 扩展性到 4 lanes 仍近似线性，但受宿主 CPU 与后处理池竞争影响；
- 接口化重构引入了独立的后处理池（默认 worker 数 = lanes 之和），
  吞吐与首轮 spike 的差异还包含机器负载因素，本轮未做性能优化。

### 4.2 Mermaid 吞吐（120 任务，6 fixtures）

| 运行时 | lanes | 墙钟 ms | 吞吐 /s | service p50 | service p90 |
|---|---:|---:|---:|---:|---:|
| 进程 | 1 | 677 | 177 | 3.1 | 4.1 |
| 线程 | 1 | 591 | 203 | 2.1 | 3.9 |
| 进程 | 2 | 540 | 222 | 3.1 | 4.3 |
| 线程 | 2 | 529 | 227 | 3.1 | 4.1 |

Mermaid 的 `serviceMs` 很低，是因为同一 worker 内 Mermaid 会缓存解析结果；
首次渲染每个图种仍需加载插件，见冷启动。

### 4.3 冷启动

| 运行时 | math | mermaid |
|---|---|---|
| 进程 | 0.09–0.11 s | 0.32–0.34 s |
| 线程 | 0.10–0.11 s | 0.32–0.34 s |

冷启动包含 CLI 进程启动、运行时初始化、bundle 求值与一次渲染。两者接近；
线程运行时省掉 fork/exec 与管道，但同样要付 bundle 求值成本。

### 4.4 峰值内存

| 场景 | 进程运行时 | 线程运行时 |
|---|---:|---:|
| math 300 任务，4 lanes | 108.6 MiB | 105.2 MiB |
| mermaid 120 任务，2 lanes | 75.6 MiB | 76.8 MiB |

两者处于同一量级；线程运行时并没有显著更省内存（每个 context 都持有 bundle）。
未测长时间空闲后的内存回落与 GC 行为。

### 4.5 位图

| 场景 | 尺寸 | LunaSVG | QtSvg |
|---|---|---:|---:|
| 数学公式 @2x | 263×85 | ≈1 ms | ≈1.5 ms |
| Mermaid flowchart @2x | 1360×370 | ≈265 ms | 19 ms（热）/ 60 ms（冷） |

- 两者都能渲染 `<text>`（LunaSVG 依赖字体发现/注册；未显式注册字体）；
- 数值为 `postProcessMs`，包含规范化 + 光栅化；
- QtSvg 需要宿主 `QGuiApplication`；CLI 在 `--raster qtsvg` 时自动 headless 启动。

### 4.6 组件与产物尺寸

| 产物 | 大小 |
|---|---:|
| `librenderloom_core.a` | 13.2 MB |
| `librenderloom_runtime_thread.a` | 4.8 MB |
| `librenderloom_runtime_process.a` | 2.4 MB |
| `renderloom` CLI（静态核心，动态 Qt） | 21.1 MB |
| `qjs`（QuickJS-ng CLI） | 6.3 MB |
| `mathjax-worker.mjs` / `mathjax-embed.mjs` | 1.8 MB / 1.8 MB |
| `mermaid-worker.mjs` / `mermaid-embed.mjs` | 2.1 MB / 2.1 MB |

组件拆分后，Android 只需链接 `core + runtime-thread`，不必编入 POSIX 进程运行时。

## 5. 关键发现

### 5.1 Mermaid 13 可以无 DOM 渲染

`renderSync`/`render` 在 QuickJS 中可用，但需要先加载对应图种的插件
（`preload({types})` 或 `render()` 内部完成）。`output.cssVariables=false` 让输出
使用字面颜色，避免 CSS 变量与 `color(from ...)` 相对颜色，显著提高可移植性。

### 5.2 两条运行时输出完全一致

13 个 fixtures 的 SVG 逐字节相同；接口化重构没有改变任何渲染输出，
`test_parity` 继续保持 13/13。Mermaid 使用 `deterministicIds` + 固定 seed。

### 5.3 QtSvg 不支持 8 位十六进制颜色

Mermaid 输出 `fill="#e8e8e8cc"`（带 alpha）。QtSvg 将其回退为黑色，导致边标签
背景变成黑块；LunaSVG 正常。修复放在核心规范化层：`#RRGGBBAA` → `#RRGGBB` +
`fill-opacity`，已有 opacity 相乘。修复后两种 adapter 的视觉一致。

### 5.4 Qt 平台主题会写用户配置

在 KDE 会话中以默认平台启动 Qt 时，platform theme（KConfig）会尝试写
`~/.config/renderloomrc`；在只读/沙箱 HOME 下会弹出模态错误框并阻塞。CLI 已改为
纯离线渲染默认 `offscreen`，并在配置根不可写时回退到按 uid 的私有临时目录。
`~/.cache` 不可写时同样回退，否则 fontconfig 缓存每次重建，QtSvg 位图从 19ms
劣化到 267ms。

### 5.5 MathJax 错误是 SVG 输出而不是异常

`\notacommand{` 这类输入不会抛异常，而是返回带 `data-mjx-error` 的 `<merror>` SVG。
渲染器把该属性视为 `render_failed`，避免宿主把错误图当成功结果缓存。

### 5.6 线程运行时的恢复策略必须是“丢弃 context”

超时/取消通过 interrupt handler 打断 JS 后，context 可能处于不一致状态；实现选择
销毁并重建 runtime/context，而不是清理后复用。进程运行时同理，直接杀进程组。
两条路径都不会把卡死的 worker 留给下一个任务。

### 5.7 接口化重构没有改变行为

把具体 `Renderer` 换成抽象接口 + 工厂、把全局 raster 注册表换成显式工厂、
把 `uint64 JobId` 换成 `{index, generation}` 之后，parity、并发、超时、取消、
位图测试全部保持通过；句柄代际测试覆盖了“已完成句柄不会误取消复用槽位的新任务”。

## 6. 验收对照

| 验收条件 | 状态 | 证据 |
|---|---|---|
| ≥5 MathJax fixtures 进程渲染成功 | 通过（7） | `test_process_runtime`、`test_parity` |
| ≥5 Mermaid fixtures 进程渲染成功 | 通过（6） | 同上 |
| 同一 fixtures 线程运行时成功 | 通过 | `test_thread_runtime`、`test_parity` |
| 两者 SVG 差异可解释 | 通过（差异为 0） | `test_parity` 逐字节比较 |
| 超时、取消不会永久挂起 | 通过 | `testTimeout`、`testCancel`、`testCancelAll` |
| 无遗留子进程/线程 | 部分 | `testShutdownWithRunningJob` 验证 5s 内退出；未做 `/proc` 僵尸扫描 |
| 内存上限可触发 | 通过（线程运行时 2 MiB 上限） | `testMemoryLimit` |
| Android 不依赖 QProcess | 未验证 | 无 NDK；S4 未执行 |
| LunaSVG 或 QtSvg 至少一条 raster 可用 | 通过（两条都可用） | `test_raster`、位图对比 |
| 依赖版本、许可证、bundle hash 可追溯 | 通过 | `js/dist/manifest.json`、`THIRD_PARTY.md` |
| 报告给出平台推荐 | 通过 | 第 7 节 |
| 公开接口 / 后端 / 适配器可独立替换 | 通过 | `docs/Interface`、CMake 组件、`test_concurrency`（kind 不匹配拒绝） |

## 7. 结论与建议

1. **继续做独立库**。核心假设成立：JS 渲染可以完全脱离宿主，进程与线程两种执行宿主
   共享同一套 bundle 和协议，输出一致。
2. **桌面默认进程运行时**。崩溃与内存隔离仍是桌面最有价值的属性；线程运行时在本次
   测量中与进程持平，不足以抵消宿主进程被 JS/原生崩溃带走的代价。
3. **移动端用线程运行时**。它不依赖 `fork/exec`，并且现在可以只链接
   `core + runtime-thread`；但仍需 Android 证据，且必须接受“QuickJS 原生崩溃会杀死宿主”。
4. **位图默认 QtSvg（Qt 宿主），LunaSVG 作为无 Qt 方案**。QtSvg 在 Mermaid 文本
   渲染上快一个数量级；LunaSVG 可用但更慢，字体依赖运行环境。
5. **SVG 规范化放在核心里**。尺寸单位、`currentColor`、8 位 hex 都属于渲染器输出的
   可移植性问题，与具体 raster 无关。
6. **接口纪律保留**。抽象接口 + 显式装配让宿主可以选择后端、裁剪二进制、替换光栅器，
   同时没有引入 ServiceLocator 或全局状态。

## 8. 风险与未决问题

- Android/iOS：NDK 构建、JNI、资产打包、字体、APK 体积均未验证；
- 线程运行时的内存上限只验证了启动期触发，未验证渲染中 OOM 的恢复质量；
- Mermaid 13 为 alpha，`preload`/`render` API 可能变化；
- 进程运行时的 POSIX 实现依赖 `fork`，Windows 需要独立实现；
- SVG 清洗不是安全边界，完整白名单未实现；
- 没有缓存与 single-flight，宿主重复输入会重复渲染；
- 长时运行的空闲内存、GC 行为、worker 空闲退出未测；
- 回调异常被吞掉，宿主无法感知自身回调失败；
- 后处理池与运行时 lane 数默认耦合（lanes 之和），极端配置下可能竞争 CPU。

## 9. 复现性

- QuickJS-ng 固定 tag `v0.18.0`、commit `d7215b0ad3fc2c562e8317fd9bca058fd4863804`；
- MathJax / Mermaid / esbuild 版本固定在 `js/package.json`；
- bundle 构建产物记录在 `js/dist/manifest.json`（SHA-256 + 字节数）；
- 本报告的测量命令与 fixtures 都在仓库内，可直接重跑；
- 测量数据为单机、中位数采样，绝对值会随机器与系统负载变化，趋势与量级可复现。
