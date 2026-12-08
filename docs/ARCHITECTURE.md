# 架构

- 状态：Spike 实现（0.1.0，API 未冻结）
- 相关：[`README.md`](../README.md)、[`PROTOCOL.md`](PROTOCOL.md)、[`STATUS.md`](STATUS.md)、[`../spikes/report.md`](../spikes/report.md)

## 1. 目标与非目标

目标：

- 从宿主中剥离渲染内核：宿主提交源码与参数，拿回 SVG 和可选位图；
- 同一套 JS 渲染代码可以跑在两种执行宿主上（独立进程 / 内嵌线程）；
- 并发、超时、取消、内存上限、崩溃恢复都是库内建语义；
- 核心不依赖 Qt，不依赖 DOM/Node，不绑定某个 UI 或文档模型。

非目标：

- 会话、消息、Provider、Settings、缓存目录；
- Markdown 解析与文档排版（`MarkdownPreprocessor` 与 QTextDocument 嵌入属于宿主）；
- 网络访问、远程渲染、插件系统；
- 完整 SVG 安全白名单。

## 2. 分层

| 层 | 实现 | 输入 | 输出 | 约束 |
|---|---|---|---|---|
| 公共 API | `include/renderloom` | `RenderRequest` | `RenderResult` | 不暴露 QuickJS、QProcess、QThread、Qt 类型（位图 adapter 除外） |
| 调度 | `Renderer` + `LanePool` | 请求队列 | 完成通知 | 每类渲染器固定 lanes；队列有上限；完成回调串行 |
| 执行宿主 | `ProcessEngine` / `ThreadEngine` | 单个请求 | `RawRender` | 一个 lane 同时只跑一个请求；崩溃/超时后丢弃并重建 |
| 渲染器 JS | `resource/renderer` | 源码 + 主题 | SVG 或错误 | 纯 JS，无 qjs:std（内嵌）/仅 qjs:std（进程 worker） |
| 后处理 | `DefaultPostProcessor` | 原始 SVG | 规范化 SVG + 位图 | 每 lane 一个实例，可持有有状态 rasterizer |

`Renderer` 持有两条 lane 池：`math` 与 `mermaid`。数量分别配置，互不阻塞。
同一 kind 的任务按提交顺序进入队列，由空闲 lane 领取。

## 3. 生命周期

### 3.1 进程运行时

```
fork/exec qjs --std <bundle>
  -> worker 加载 bundle
  -> worker 发送 ready（protocolVersion/worker/rendererVersion/runtimeVersion/capabilities）
  -> 宿主校验 protocolVersion、worker、render 能力
  -> 宿主写一行 request，读一行 response（超时/取消则 SIGKILL 进程组）
  -> 宿主 shutdown：写 shutdown、关 stdin、等待 1s，仍未退出则 SIGKILL
```

- 子进程设置 `RLIMIT_AS`（默认 192 MiB）与 `RLIMIT_CPU`（60s）；
- 子进程独立进程组，取消时杀整个组；
- 写失败、协议违规、异常退出都视为宿主持久状态损坏：丢弃进程，下一个任务重新拉起；
- POSIX 实现（`fork`/`poll`/`waitpid`）。Windows 需要新的执行宿主实现，当前不支持。

### 3.2 线程运行时

```
JS_NewRuntime -> JS_SetMemoryLimit / JS_SetMaxStackSize / JS_SetInterruptHandler
  -> JS_NewContext -> 注入 __renderloomEmit / __renderloomLog / console
  -> JS_Eval(embed bundle, JS_EVAL_TYPE_MODULE)
  -> 读取 __renderloomMeta 校验 worker 与 protocolVersion
  -> 每个请求：__renderloomRequest(json) -> 驱动 pending job 队列直到 emit
  -> 超时/取消：interrupt handler 中断 JS；失败后销毁整个 context
```

- 每个 lane 独占 `JSRuntime`/`JSContext`，QuickJS 对象不跨线程；
- 请求通过 NDJSON 字符串进入 JS，保持与进程运行时相同的 envelope 和错误码；
- `interrupt()` 只设置原子标志或被 JS 引擎检查的中断回调，不跨线程调用 QuickJS API；
- 任何中断/超时/异常都会销毁 context（避免复用被中断的运行时），下一个任务重建；
- bundle 文本由宿主提供，库不读资产、不解析安装布局。

### 3.3 空闲与退出

- worker 采用懒启动：lane 收到第一个任务才创建执行宿主；
- 任务完成后 worker 常驻，进程运行时不会自动空闲退出（当前版本）；
- `Renderer::shutdown()` 取消未完成队列、中断在跑任务、join 所有 lane 与 completion 线程，
  并回收子进程。此方法幂等，返回后不再有回调。

## 4. 并发与取消

- `submit()` 只在队列未满、渲染器未关闭、请求通过校验时接受；否则返回
  `kInvalidJobId` 且不调用回调。
- 完成回调在单一 completion 线程串行执行，因此宿主不需要额外串行化；回调内允许
  `cancel()`，不允许析构 `Renderer`。
- `cancel(id)`：
  - 排队中：从队列移除并立即返回 `cancelled` 结果；
  - 执行中：设置取消标志并调用执行宿主的 `interrupt()`；结果统一改写为 `cancelled`；
  - 已完成/未知：返回 false。
- `cancelAll()` 遍历当前任务并逐个取消。
- 取消/超时不会“软等待”旧任务：进程运行时直接杀进程，线程运行时销毁 context，
  避免 stale 任务阻塞新任务。
- 队列上限按 kind 独立计算；超限时 `submit` 返回 `kInvalidJobId`，由宿主决定丢弃或
  重试。队列压力不会反向阻塞调用方。

## 5. 错误分类

| `ErrorCode` | 来源 | 含义 |
|---|---|---|
| `invalid_request` | 库校验 / worker | 缺字段、未知主题、非法参数 |
| `source_too_large` | 库校验 / worker | 源码超过请求上限 |
| `render_failed` | MathJax/Mermaid | 语法或渲染失败，可展示给用户 |
| `result_too_large` | 宿主 / worker | 输出超过协议或配置上限 |
| `timeout` | 执行宿主 | 超过请求超时 |
| `cancelled` | 调度层 | 显式取消或关闭 |
| `worker_crashed` | 进程运行时 | 子进程异常退出/管道关闭 |
| `resource_limit` | 线程运行时 | JS 堆上限或中断 |
| `protocol_error` | 协议层 | 版本/worker/能力/消息结构不匹配 |
| `runtime_unavailable` | 执行宿主 | qjs 路径、bundle、raster adapter 缺失 |
| `internal` | 其他 | 不变量破坏，需记录诊断 |

错误对象包含 `code`、`message`、`retryable`。`retryable` 只是提示，库不会自动重试
渲染请求。

## 6. SVG 规范化

渲染器输出在交给宿主前经过固定步骤（`src/svg/svg_document.cpp`）：

1. 解析根 `<svg>` 的 `width`/`height`/`viewBox`；
2. 将 `ex`/`em`/`pt`/`pc`/`in`/`cm`/`mm`/无单位换算为 CSS 像素（96 DPI，16px 字号下
   1ex = 8px）；百分比回退到 `viewBox`；缺失尺寸由 `viewBox` 推导；
3. 保证存在 `viewBox`（缺失时按像素尺寸合成）；
4. `#RRGGBBAA` 展开为 `#RRGGBB` + `fill-opacity`/`stroke-opacity`，已有 opacity
   会被相乘（QtSvg 对 8 位十六进制回退为黑色，Mermaid 会用这种颜色）；
5. 请求带前景色时把属性值里的 `currentColor` 替换为前景色（MathJax 全部字形使用它）；
6. 移除 `<script>`、`on*` 事件属性、`href/src="javascript:"`；
7. 其他内容按字节保留，不重新排版。

该步骤不修改字体族、字号、CSS 变量或文本布局；需要 CSS 变量解析的渲染器应输出
字面值（Mermaid bundle 已用 `output.cssVariables=false` 固定这一点）。

## 7. 光栅化

- `SvgRasterizer` 是可选 adapter，通过 `registerRasterizer()` 注册；核心只持有注册表。
- LunaSVG：纯 C++，`renderToBitmap()` + `convertToRGBA()`；文本依赖已注册/可发现的字体，
  宿主可用 `addLunaSvgFontFromFile()` 固定字体。
- QtSvg：`QSvgRenderer` + `QImage`/`QPainter`，文本走 Qt 字体栈；宿主必须已有
  `QGuiApplication`。
- 每个 lane 创建独立实例，避免共享状态；位图输出为非预乘 RGBA8。
- 未安装 adapter 时，带位图的请求返回 `runtime_unavailable`，纯 SVG 请求不受影响。

## 8. 构建与可选组件

| CMake 选项 | 默认 | 作用 |
|---|---|---|
| `RENDERLOOM_ENABLE_THREAD_RUNTIME` | ON | 编入 QuickJS-ng 与线程执行宿主 |
| `RENDERLOOM_RASTER_LUNASVG` | ON | LunaSVG adapter（需要 `find_package(lunasvg)`） |
| `RENDERLOOM_RASTER_QT` | ON | QtSvg adapter（需要 Qt6 Gui + Svg） |
| `RENDERLOOM_BUILD_TESTS` | ON | 构建 CTest 用例 |
| `RENDERLOOM_BUILD_CLI` | ON | 构建 `renderloom` 命令行 |

- `third_party/quickjs-ng` 不提交，由 `tools/fetch-deps.sh` 按固定 commit 获取；
- `resource/renderer/dist` 由 `tools/build-renderers.sh` 生成，带 SHA-256 manifest；
- 核心目标不链接 Qt；Qt adapter 是独立静态库，只有显式链接它的宿主才付 Qt 依赖代价。

## 9. 平台与限制

- 进程运行时当前只有 POSIX 实现；Windows 需要新增执行宿主（`CreateProcess`/管道/作业对象）。
- Android：内嵌运行时理论上可用（无 `fork` 依赖），但本轮未构建 NDK 证据，见 STATUS。
- 字体：MathJax SVG 是路径，不依赖字体；Mermaid SVG 含 `<text>`，位图质量取决于宿主/系统字体。
- 没有缓存层：相同输入的去重与持久化缓存由宿主负责（cache key 应包含库版本、
  renderer 版本、kind、source、主题、raster 参数）。
- 没有 install/export 规则；spike 阶段只支持源码内构建。

## 10. 确定性

- MathJax 输出对同一输入确定；
- Mermaid 使用 `deterministicIds` 与固定 seed，且 bundle 强制 `themeVariables` 字面输出；
- 同一 fixtures 在进程与线程运行时输出逐字节一致（`tests/test_parity.cpp`）；
- bundle 构建产物可复现，`manifest.json` 记录每个文件的 SHA-256 与大小。

## 11. 后续方向

1. Android NDK 构建与 JNI 封装（先验证 `libqjs.a` + bundle 资产）；
2. 进程运行时 Windows 执行宿主；
3. 可选请求级缓存与 single-flight（保持宿主可关闭）；
4. Linux seccomp/namespace 与 Windows job object 级别的子进程沙箱；
5. 完整 SVG 白名单（XML 解析 + 元素/属性允许列表）；
6. bundle 版本与 manifest 的运行时校验（当前由宿主/打包脚本负责）。
