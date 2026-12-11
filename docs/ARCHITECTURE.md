# 架构

- 状态：0.1.0，thread-only 运行时；API 未冻结
- 相关：[`Interface/README.md`](Interface/README.md)、[`Implement/README.md`](Implement/README.md)、[`FLOW.md`](FLOW.md)、[`PROTOCOL.md`](PROTOCOL.md)、[`STATUS.md`](STATUS.md)、[`ROADMAP.md`](ROADMAP.md)、[`spike-report.md`](spike-report.md)

## 1. 目标与非目标

目标：

- 从宿主中剥离渲染内核：宿主提交源码与参数，拿回 SVG 和可选位图；
- JS 渲染在内嵌线程中执行；需要硬隔离的宿主在独立进程中运行整个 Renderer；
- 并发、超时、取消、内存上限、崩溃恢复是库内建语义；
- 核心不依赖 Qt，不依赖 DOM/Node，不绑定某个 UI 或文档模型；
- 后端可替换：运行时、光栅化器、最终宿主文档系统互相独立。

非目标：

- 会话、消息、Provider、Settings、缓存目录；
- Markdown 解析与文档排版；
- 网络访问、远程渲染、插件系统；
- 完整 SVG 安全白名单；
- 跨平台 UI 或主循环。

## 2. 组件

| 组件 | 职责 | 不依赖 |
|---|---|---|
| `renderloom::core` | 类型、错误、句柄表、门面、后处理池、SVG 解析/策略/规范化、JSON bridge | JS 引擎、Qt、LunaSVG、公开 pugixml 头 |
| `renderloom::runtime-thread` | 每 lane 一个内嵌 QuickJS-ng 运行时 | 进程 API、Qt、raster |
| `renderloom::raster-lunasvg` | SVG → RGBA8 位图 | Qt |
| `renderloom::raster-qtsvg` | SVG → RGBA8 位图 | 其他 |
| `renderloom::renderer` | `core` 的别名（门面库） | 具体运行时 |

依赖方向：host → 所选组件 → core → 标准库/线程；第三方头文件只出现在对应
`src/` 实现文件或 adapter 组件中。

## 3. 运行时拓扑

```
Renderer (core)
├── JobTable                          {index, generation} 句柄
├── mathRuntime    : RuntimeEnv        lanes = N
├── mermaidRuntime : RuntimeEnv        lanes = M
├── PostPipeline                      workers = N + M（默认）
│    ├─ worker 0: SvgRasterizer 实例
│    └─ worker k: SvgRasterizer 实例
├── completion queue + completion 线程
└── stats
```

三层并发：

1. **执行宿主 lanes**：并行执行 JS 渲染（每 lane 一个引擎，串行处理任务）；
2. **后处理 workers**：并行做 SVG 规范化与位图光栅化；
3. **completion 线程**：串行投递宿主回调，保证回调不并发。

一个任务依次经过：提交 → 运行时 lane → 后处理 worker → completion 线程。

## 4. 数据流与计时

```
submit
  -> 校验 + JobHandle
  -> RuntimeEnv::submit
  -> lane 领取（queueMs）
  -> 渲染（renderMs，worker 自报）
  -> 规范化 + 可选光栅（postProcessMs）
  -> completion（totalMs，从提交到后处理完成）
```

- `RuntimeResult` 是未规范化的 SVG；只有门面把它变成 `RenderResult`；
- 规范化与光栅化不重跑 JS；位图失败不影响已生成的 SVG（结果带错误码，宿主可选择降级）。

## 5. 模块边界

- **core 不包含**任何 JS 引擎、Qt 或 raster 头文件；
- **runtime 组件不包含** SVG 规范化、光栅化或宿主文档类型；
- **raster adapter 不执行 JS**，只消费规范化后的 SVG；
- **公开头文件**只包含标准库类型；QuickJS/LunaSVG/Qt 类型只出现在实现文件；
- 依赖由宿主显式注入：两个 `RuntimeEnv` + 一个可选 rasterizer 工厂，没有全局注册表。

## 6. 调度与取消

- 每个 kind 的运行时拥有独立 lanes 与有界队列；队列满时 `submit` 返回无效句柄；
- 取消排队任务：从队列移除并立即完成；取消执行中任务：中断执行宿主；
- 取消后处理中的任务：结果在投递前被改写为 `cancelled`，位图被丢弃；
- 超时/内存上限会丢弃当前 QuickJS context，下一个任务重建；
  原生崩溃没有隔离，会终止宿主；
- 完成即句柄失效：槽位 generation 递增，旧句柄无法误取消新任务。

## 7. SVG 规范化

在 `PostPipeline` 中按固定步骤处理（`src/core/SvgDocument.cpp`）：

1. 用 pugixml 有界解析 XML；
2. 拒绝 DOCTYPE/ENTITY，检查深度、节点数、属性数与属性长度；
3. 解析根 `<svg>` 的尺寸与 `viewBox`；
4. `ex`/`em`/`pt`/`pc`/`in`/`cm`/`mm`/无单位换算为 CSS 像素；百分比回退 `viewBox`；
5. 补齐缺失的 `width`/`height`/`viewBox`；
6. 执行元素/属性/URL/style 策略：未知元素删除子树，`foreignObject`/`data:`
   严格拒绝，`href` 只允许 `#fragment`；
7. `#RRGGBBAA` → `#RRGGBB` + `fill-opacity`/`stroke-opacity`（QtSvg 兼容）；
8. `currentColor` → 请求主题前景色；
9. 紧凑序列化。

策略针对 MathJax/Mermaid 的 renderer 输出，不是通用 SVG 安全白名单；
`SvgRasterizer` 直接调用不经过这一层。解析失败返回 `svg_parse_failed`。

## 8. 构建

| CMake 选项 | 默认 | 作用 |
|---|---|---|
| `RENDERLOOM_ENABLE_THREAD_RUNTIME` | ON | 构建 `runtime-thread` |
| `RENDERLOOM_RASTER_LUNASVG` | ON | 构建 `raster-lunasvg` |
| `RENDERLOOM_RASTER_QT` | ON | 构建 `raster-qtsvg` |
| `RENDERLOOM_BUILD_TESTS` | ON | CTest 用例 |
| `RENDERLOOM_BUILD_CLI` | ON | `renderloom` 命令行 |

主预设：`dev`、`release`、`svg-only`、`core-only`。`svg-only` 使用 thread runtime、
不构建 raster；`core-only` 不构建 runtime/raster/CLI。

`third_party/quickjs-ng` 不提交，由 `tools/fetch-deps.sh` 按固定 commit 获取；
`third_party/pugixml` 固定 vendored，仅私有编译进 core。
`js/dist` 由 `tools/build-renderers.sh` 生成并带 SHA-256 manifest。

## 9. 平台与限制

- 线程运行时没有崩溃隔离，也没有 OS 级 CPU/内存限制；需要硬隔离的宿主必须在
  独立进程中运行整个 Renderer。
- Android：内嵌运行时理论上可用（无 fork 依赖），但本轮未构建 NDK 证据。
- 字体：MathJax SVG 是 path；Mermaid SVG 含 `<text>`，位图质量取决于字体环境。
- 没有缓存层：去重与持久化缓存由宿主负责。
- 没有 install/export：`find_package(RenderLoom)` 待补。

## 10. 确定性

- MathJax 输出对同一输入确定；
- Mermaid 使用固定 seed 与字面颜色，关闭 CSS 变量输出；
- 同一 fixtures 由 thread golden 精确回归；
- bundle 可复现构建，manifest 记录 SHA-256 与大小。

## 11. 后续方向

1. Android NDK 构建与 JNI 封装；
2. 可选缓存接口与 single-flight；
3. 空闲 worker 退出；
4. 通用 SVG 白名单（当前仅覆盖 renderer 产物）；
5. install/export 与 API 冻结。
