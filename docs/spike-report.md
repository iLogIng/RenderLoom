# 测量与 Spike 报告

- 状态：thread-only 当前基线；process runtime 已于 T1 删除
- 日期：2026-12-11
- 版本：RenderLoom 0.1.0（spike + 接口化重构）
- 相关：[`ARCHITECTURE.md`](ARCHITECTURE.md)、[`Interface/README.md`](Interface/README.md)、[`Implement/README.md`](Implement/README.md)、[`STATUS.md`](STATUS.md)、[`ROADMAP.md`](ROADMAP.md)

## 1. 结论

桌面 Linux 上的核心假设成立：

- MathJax 3.2.2 与 Mermaid 13.0.0-alpha.3 可以脱离 DOM/Node，在内嵌
  QuickJS-ng 线程运行时中渲染；
- 47 个 fixtures（15 Math + 32 Mermaid 类型）由 thread golden 精确回归；
- `Renderer`、`RuntimeEnv`、`SvgRasterizer` 三个抽象可以显式装配，不需要
  全局注册表或宿主框架；
- 线程运行时没有崩溃隔离；需要硬隔离的宿主应在独立进程中运行整个
  `Renderer`。

本报告保留 2026-12-08 spike 的环境与方法，但当前结果只描述 thread-only
实现；process 数据不再作为当前基线。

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

Android NDK：未安装；Android 构建与 JNI 证据仍然缺失。

## 3. 方法

- fixtures：7 个 TeX（含 CJK、cases、matrix、行内公式），6 个 Mermaid
  （flowchart、sequence、class、state、pie、gantt）；
- 吞吐：一次性提交 N 个任务，统计从第一次提交到最后一次回调的墙钟时间；
- `serviceMs` = `render + postProcess`；
- `renderJsMs` = renderer 自报的 JS 渲染耗时；
- 冷启动：单独进程渲染一次，取多次采样；
- 峰值 RSS：采样 `renderloom` 进程的 RSS；
- golden：与 `tests/golden/` 的 47 个 SVG 快照比较完整字符串。

运行命令：

```bash
tools/fetch-deps.sh
tools/build-renderers.sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev

build/dev/renderloom bench --kind math --count 300 --workers 4 --json
build/dev/renderloom bench --kind mermaid --count 120 --workers 2 --json
tools/measure-peak-rss.sh -- build/dev/renderloom bench --kind math --count 300 --workers 4
```

## 4. 结果

### 4.1 吞吐（2026-12-11，thread-only）

| 场景 | lanes | 墙钟 ms | 吞吐 /s | service p50 | service p90 | JS p50 |
|---|---:|---:|---:|---:|---:|---:|
| MathJax 300 任务 | 4 | 667 | 450.0 | 6.2 ms | 12.4 ms | 6 ms |
| Mermaid 120 任务 | 2 | 400 | 299.9 | 2.1 ms | 3.1 ms | 2 ms |

这是单次复测，不宣称中位数；系统负载与历史 spike 不同，跨日期数字只作量级参考。
本轮同时应用了 PostPipeline 请求移动与 ThreadRuntime bundle 共享。
T1/T2 删除了 process 路径并收窄 bridge；R2 只改变 post-processing（pugixml 解析/策略/序列化），thread 渲染逻辑未改变，golden 仍为 47/47。

### 4.2 冷启动与内存

以下 thread 数据来自 2026-12-10 的接口化重构基线，T1/T2 后未重新采样：

| 场景 | 结果 |
|---|---|
| 冷启动 math | ≈0.10–0.11 s |
| 冷启动 mermaid | ≈0.32–0.34 s |
| 峰值 RSS，math 300 / 4 lanes | 105.2 MiB |
| 峰值 RSS，mermaid 120 / 2 lanes | 76.8 MiB |

冷启动包含 CLI 启动、运行时初始化、bundle 求值与一次渲染；主要成本是 bundle 求值。
未测长时间空闲后的内存回落与 GC 行为。

### 4.3 位图

| 场景 | 尺寸 | LunaSVG | QtSvg |
|---|---|---:|---:|
| 数学公式 @2x | 263×85 | ≈1 ms | ≈1.5 ms |
| Mermaid flowchart @2x | 1360×370 | ≈265 ms | 19 ms（热）/ 60 ms（冷） |

- 数值为 `postProcessMs`，包含规范化 + 光栅化；
- LunaSVG 依赖字体发现/显式注册；QtSvg 需要宿主 `QGuiApplication`；
- QtSvg 对文本密集 Mermaid 明显更快，但是否保留双后端见
  [`decisions/ADR-0001-raster-backend.md`](decisions/ADR-0001-raster-backend.md)（Deferred）。

### 4.4 产物尺寸

| 产物 | 大小 |
|---|---:|
| `librenderloom_core.a` | 12.4 MiB |
| `librenderloom_runtime_thread.a` | 4.7 MiB |
| `renderloom` CLI（静态核心，动态 Qt） | 19.5 MiB |
| `mathjax-embed.mjs` | 1.7 MiB |
| `mermaid-embed.mjs` | 2.1 MiB |

只构建 thread runtime 时，Android 只需链接 `core + runtime-thread`。

## 5. 关键发现

### 5.1 Mermaid 13 可以无 DOM 渲染

`render` 在 QuickJS 中可用，但需要先加载对应图种的插件。`output.cssVariables=false`
让输出使用字面颜色，避免 CSS 变量与相对颜色，提高可移植性。

### 5.2 thread golden 取代双运行时对齐

47 个 fixtures 的 SVG 由 `test_golden` 与快照逐字节比较。Mermaid 使用
`deterministicIds` + 固定 seed；更新 golden 必须显式执行 `test_golden --update`。

### 5.3 QtSvg 不支持 8 位十六进制颜色

Mermaid 输出 `fill="#e8e8e8cc"`。QtSvg 会把它回退为黑色；LunaSVG 正常。
核心规范化层将 `#RRGGBBAA` 转为 `#RRGGBB` + `fill-opacity`，并保留已有 opacity。

### 5.4 Qt 平台主题会写用户配置

KDE 会话下 Qt platform theme 会尝试写 `~/.config/renderloomrc`；只读 HOME 会弹出
模态错误框并阻塞。CLI 现在默认 offscreen，并在配置根不可写时回退到按 uid 的私有
临时目录。

### 5.5 MathJax 错误是 SVG 输出而不是异常

`\notacommand{` 这类输入返回带 `data-mjx-error` 的 `<merror>` SVG；renderer 将其
视为 `render_failed`，避免宿主把错误图当成功结果缓存。

### 5.6 线程运行时必须丢弃 context

超时/取消通过 interrupt handler 打断 JS 后，context 可能处于不一致状态；实现销毁并
重建 QuickJS runtime/context，不复用被中断的状态。线程运行时没有崩溃隔离。

### 5.7 接口化重构没有改变渲染输出

抽象接口 + 工厂、显式 rasterizer 工厂、`{index, generation}` 句柄替换完成后，
thread golden、并发、超时、取消和位图测试仍通过。

## 6. 验收对照

| 验收条件 | 状态 | 证据 |
|---|---|---|
| ≥5 MathJax fixtures 成功 | 通过（7） | `test_thread_runtime`、`test_golden` |
| ≥5 Mermaid fixtures 成功 | 通过（6） | 同上 |
| 47 个 fixtures 输出稳定 | 通过 | `test_golden` 47/47 |
| 超时、取消不会永久挂起 | 通过 | `test_thread_runtime`、`test_concurrency` |
| shutdown 不遗留回调 | 通过 | `test_thread_runtime` |
| 内存上限可触发 | 通过（2 MiB 上限用例） | `test_thread_runtime` |
| 无 process/worker 残留 | 通过 | CMake/CLI/源码审查 |
| 至少一条 raster 可用 | 通过（LunaSVG、QtSvg 均可选） | `test_raster` |
| 依赖版本与 bundle hash 可追溯 | 通过 | `js/dist/manifest.json`、`THIRD_PARTY.md` |
| Android 不依赖进程宿主 | 未验证 | 无 NDK |
| 公开接口可独立替换 | 通过 | `docs/Interface`、CMake 组件 |

## 7. 结论与建议

1. **thread-only 作为库内唯一执行宿主**；需要硬隔离的宿主在独立进程中运行整个
   `Renderer`，由宿主定义 IPC。
2. **不再把进程运行时作为默认路径**；相关实现、CLI 选项和测试已删除。
3. **位图后端保持可替换**；当前保留 LunaSVG 与 QtSvg，LunaSVG-only/TTC 决策见 ADR。
4. **SVG 规范化留在 core**：尺寸单位、`currentColor`、8 位 hex 是渲染器输出的
   可移植性问题，与具体 raster 无关。
5. **继续保留接口纪律**：显式装配、无全局注册表，便于裁剪和替换后端。

## 8. 风险与未决问题

- Android/iOS：NDK、JNI、资产打包、字体、APK 体积均未验证；
- 线程运行时没有崩溃隔离；QuickJS 原生崩溃会杀死宿主；
- Mermaid 13 为 alpha，API 可能变化；
- SVG 策略只覆盖 renderer 产物，不是通用白名单；
- 没有缓存与 single-flight，宿主重复输入会重复渲染；
- LunaSVG 不接受 `.ttc`，CJK 字体接入依赖宿主提供 TTF/OTF 或后续 TTC 工具；
- 长时运行的空闲内存、GC 行为、worker 空闲退出未测；
- 没有 CI；构建、测试和基准仍在本机执行。
