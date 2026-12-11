# ROADMAP

- Status: Draft
- Date: 2026-12-11
- Scope: 计划中的工程方向、里程碑、验收与决策门；不定义接口行为
- Related: `DESIGN.md`、`docs/STATUS.md`、`docs/THREAD_ONLY_REFACTOR.md`、`docs/Interface/`、`docs/Implement/`、`docs/FLOW.md`

> 本文件回答“接下来做什么、为什么、做到什么程度算完成”。
> 当前事实与缺口以 `docs/STATUS.md` 为准，设计取舍以 `DESIGN.md` 为准，
> 接口行为以 `docs/Interface/` 为准。ROADMAP 不是契约，方向和优先级可以调整。

## 0. 当前判断

- RenderLoom 本身是窄众基础设施；它的价值需要一个具体消费者来兑现。
- 消费者优先级：**Qt 富文本控件** > CLI/服务端渲染 > 跨语言 SDK。
- 因此顺序是：先让外部 Qt 消费者跑通，同时完成消费使能与 R2 安全策略；
  分发与平台随后，最后才考虑跨语言。
- 没有消费者验证的功能（C ABI、Android 全量应用、预编译字节码）不应提前投入。

### 0.1 范围边界

- 本仓库只维护无头内核、执行宿主、光栅、bundle 构建与分发、接口文档；
  **不包含 Markdown 解析、Qt 模型或控件实现**。
- Qt 消费者（M0/M1）代码放在 `rich-text-render`，作为本仓库的外部验证；
  RenderLoom 侧只负责“使它可被消费”，不跟随其 UI 设计。
- 因此 R1 在本仓库的完成标准是 **外部消费者使能**，不是交付 Qt 控件。

## 1. 工作流

| ID | 目标 | 优先级 | 依赖 | 完成标准 |
|---|---|---|---|---|
| R1 | Qt 消费者使能（外部实现）：thread 路径、install/export、bundle 注入 | P0 | 无 | RenderLoom 可被独立 CMake 工程消费；外部 M0/M1 有验证记录 |
| R2 | SVG 策略与安全清洗 | P0 | 无 | pugixml 策略 + 对抗测试；不宣称完整沙箱 |
| R3 | 分发与接入门槛：install/export、CI、预构建 bundle/CLI | P1 | R1 的消费方式确定 | `find_package(RenderLoom)` 可用；CI 构建测试；Release 产物带 SHA-256 |
| R4 | 性能与边界：Mermaid fixtures、QuickJS 字节码测量 | P1 | R1 的真实内容 | 边界用例通过；字节码收益有数据 |
| R5 | 平台：Android NDK 最小验证 → 外部 Qt for Android；Windows 走 thread | P2 | R1/R3 | 至少一个移动端真机证据；隔离由宿主进程负责 |
| R6 | 文档、示例与对比基准 | P2 | R1 使能完成、外部控件可展示 | RenderLoom C++ 示例、README 演示、可复现对照数据 |

## 2. 里程碑

### M0（外部，rich-text-render）：观察者替换

本里程碑不在 RenderLoom 仓库实现，只作为消费验证记录。在 `rich-text-render` 内
用 RenderLoom 替换 `RendererService` 与 `RendererWorker`，保持 `MainWindow`、
Markdown 预处理、文档构建和缓存路径不变。

验收：

- 同一批 Markdown 文档在旧实现与新实现下生成等价的 block 数量与 SVG；
- 深色/浅色、代码高亮、表格、列表、图片与链接行为不变；
- 取消、主题切换、文件切换不会留下挂起任务；
- 默认 thread；不依赖库内进程宿主；
- 现有测试全部通过，新增一条 RenderLoom 适配器回归测试。

### M1（外部，rich-text-render）：抽出 Qt 控件模块

先在 `rich-text-render` 内作为独立模块，再决定是否独立成库；不放进 RenderLoom
仓库，也不把 Qt 类型带入 `renderloom::core`。模块包含：

- `MarkdownRenderController`：预处理 → RenderLoom 提交 → 文档构建 → 对象注册 → 刷新；
- `MarkdownPreviewWidget`：`setMarkdown`、`appendMarkdown`、主题、base URL、取消；
- SVG 对象 handler、内容寻址缓存、主题映射。

验收：

- 一个最小 demo 只需 `widget->setMarkdown(...)` 即可看到公式与图表；
- 控件不依赖 `MainWindow`、文件历史、设置窗口；
- 回调线程正确切回 GUI 线程；
- 缓存键包含库版本、renderer 版本、kind、source、主题与 raster 参数；
- 控件可被另一个 Qt 工程通过 CMake 直接消费；
- 控件/继承与组合方式、bundle 的 qrc/外部文件选择，均在该仓库内决定。

### M2：安全与分发

验收：

- SVG 输出经过明确的元素/属性/URL 策略；
- 拒绝 `script`、事件属性、`javascript:`、外部 `href`、`foreignObject`（按策略）、
  `<!DOCTYPE>`/实体异常输入；
- 对抗语料与回归测试入库；
- `install/export` + `find_package(RenderLoom)`；这是 R1 使能的前置，
  可以在 M2 之前先完成；
- CI 构建与测试；Release 附带 CLI、`js/dist`、manifest 与 SHA-256。

### M3：Android 最小验证

验收：

- NDK 交叉编译 `core + runtime-thread`；
- 资产形式的 embed bundle 可加载；
- 不依赖进程宿主即可渲染 MathJax/Mermaid；
- 记录真机/模拟器冷启动、耗时与峰值内存；
- 再评估外部 Qt for Android 控件集成。

### M4：按数据决策的优化

- QuickJS 预编译字节码：只有在测量显示 bundle 解析占冷启动显著比例时实施；
- C ABI：只有在出现 Qt 以外的真实消费者时实施；
- Windows 执行宿主：按需求评估，不与 Android 抢资源。

## 3. 工作流说明

### R1 Qt 消费者使能（外部实现）

动机：RenderLoom 需要真实消费者验证 API；但 Qt/控件实现属于 `rich-text-render`，
本仓库只负责让外部消费者能够接入。

本仓库范围：

- `runtime-thread` 的公开 API、文档与测试（已具备）；
- `install/export` 与组件包已实现；`find_package(RenderLoom)` 与最小外部
  consumer 已验证；
- bundle 安装到 `share/renderloom/bundles`，库只接收宿主传入的 bundle 字符串，
  不读路径；
- 字体 fallback、顶层换行选项（已具备）；
- 最小 C++ 宿主示例可作为 R6，不作为 R1 验收。

外部 `rich-text-render` 范围：

- M0：`RendererService` 适配器替换，默认 thread；
- M1：在 `rich-text-render` 内先作为独立模块，再决定是否独立成库；
- 控件可调用 `setMarkdown`、主题、取消；流式与缓存属于外部实现。

已确认的消费决策：

- Qt 控件默认 **thread runtime**；
- 控件 request builder 默认 `wrapTopLevelLineBreaks = true`；
  RenderLoom 的 `RenderRequest` 默认仍为 `false`；
- 控件继承 `QTextBrowser` 还是组合 `QWidget`，以及 bundle 用 qrc 还是外部
  文件，均推迟到外部实践时决定。

不做：

- 在本仓库加入 Qt 类型、Markdown 解析或控件；
- 为尚未完成的控件提前增加 `renderloom::qt` 目标；
- 把外部 UI 需求变成 RenderLoom 的公开 API。

### R2 SVG 策略与安全清洗（已完成）

动机：当前清洗是字符串扫描，不是白名单；这与 `DESIGN.md` 的安全边界承诺不符。
XML DOM 解析把“格式归一化”和“元素/属性策略”分开，为安全审计提供基础。

解析器：

- 采用 `pugixml`，固定版本 vendor 在 `third_party/pugixml`；
- 只出现在 `src/core`，不进入公开头；MIT；
- 以 `PUGIXML_NO_EXCEPTIONS` 编译，解析错误走 `xml_parse_result`；
- 解析前拒绝 `<!DOCTYPE`/`<!ENTITY`，限制输入大小；解析后限制深度/节点数/属性长度；
- 使用 `parse_default | parse_ws_pcdata`，保留纯空白文本节点；
- 序列化用 `format_raw | format_no_declaration`；输出字节会变化，需更新 golden。

策略：

- 未知元素：删除元素及其子树，**继续处理兄弟节点**，不让整份 SVG 失败；
- 未知/危险属性：删除属性，保留元素；
- `xlink:href`：只允许 `#fragment`；拒绝 `javascript:`、`http(s):`、`file:`；
- `data:` 与 `foreignObject`：严格拒绝；`foreignObject` 删除子树，
  `data:` URL 删除属性；当前 fixtures 不依赖它们；
- `style`：只允许排版相关声明（保留 MathJax 的 `vertical-align`、Mermaid 的
  `max-width`），拒绝 `url()`、`@import`、`expression`；
- 禁止 `script`、事件属性、SMIL 动画；丢弃注释/PI；
- 清理后仍通过 47 个 thread golden；解析失败映射 `svg_parse_failed`。

丢弃记录（已确认）：

- 宿主未配置 `LogCallback` 时静默；
- 配置后，每次渲染最多输出一行聚合计数，例如：
  `svg policy: dropped 3 elements, 1 attribute, 2 unsafe URLs`
- 不记录元素名、属性值、SVG 内容或用户文本；没有丢弃时不输出；
- 计数保持简单，不增加逐节点或逐属性日志。

验收：

- 解析失败、超限、深层嵌套、实体/DOCTYPE、外部引用都有确定行为；
- 对抗语料与回归测试入库；
- 现有 fixtures、光栅对比与 thread golden 通过；
- 不把“白名单”宣传成完整沙箱。

状态：已完成。实现为 `SvgDocument` + pugixml 1.14；测试见
`tests/test_svg_policy.cpp`，聚合日志在 completion 线程；fixtures 覆盖 15 Math 与
32 个 Mermaid 类型。

### R3 分发与接入

- `install/export` 是独立仓库消费 RenderLoom 的前提；
- CI 初始 workflow 已加入（`.github/workflows/ci.yml`）；首次远端运行后固定为 required checks；
- Release 产物：CLI、`js/dist`、manifest、许可证材料；
- 预构建 bundle 让 C++ 用户无需 Node.js；
- C ABI 暂缓，避免在 API 冻结前承诺跨语言 ABI。

### R4 性能与边界

- Mermaid 边界 fixtures：中英文混排、长标签、换行、嵌套 subgraph、边标签、
  特殊字符、空/错误输入、34 类图中的实际子集；
- 同时验证 SVG 尺寸与位图文字是否截断；
- QuickJS 字节码：先测量 `JS_Eval` 占比；字节码与 QuickJS 版本绑定，
  需要重建流程、manifest 与 Android 交叉生成；
- 性能改动必须更新 `spike-report.md` 的方法与数据；冷启动/热路径方向见 `perf-render.md`。

### R5 平台

- Android：先最小 NDK 可执行程序，再外部 Qt for Android 控件；不先做完整 App；
- 字体、APK 体积、冷启动、内存是验收项；
- thread-only 已实施；Windows/macOS 不需要库内进程宿主；
- 需要硬隔离的宿主在独立进程中运行整个 `Renderer`，由宿主定义 IPC。

### R6 文档与示例

- RenderLoom 侧补最小 C++ 宿主示例；外部控件示例由 `rich-text-render` 维护；
- 外部控件完成后，再补 README 演示图与对比数据；
- 对比 mermaid-cli 时只写可复现的冷启动、体积、内存数据；
- 示例要能独立构建，不依赖本机路径或私有资源。

## 4. 决策门

| 门 | 条件 | 不满足时 |
|---|---|---|
| 进入 R3 分发 | R1 使能完成，且外部 M0/M1 有验证记录 | 继续完善使能与外部验证，不发布 SDK |
| 进入 C ABI | 出现 Qt 之外的真实消费者或明确需求 | 暂缓 |
| 进入字节码 | 测量显示解析占冷启动显著比例，且 Android 是目标 | 保持源码加载 |
| 进入完整 Android App | 最小 NDK 验证通过，外部 Qt Android 工具链就绪 | 只保留 NDK 证据 |
| 宣称通用 SVG 安全 | 通用白名单与更广泛对抗测试完成 | 只宣称 renderer 产物策略，不宣称沙箱 |

## 5. 暂缓与非目标

- 跨语言 SDK、C ABI、包管理器分发（vcpkg/Conan）；
- iOS；
- 完整 Markdown 阅读器或编辑器；
- 库内缓存、流式 API 的通用抽象；
- 远程渲染服务；
- 以 RenderLoom 独立获取广泛外部采用为目标。

## 6. 当前阶段：R1 外部验证 / R3 分发

状态：

- T0 已完成：thread golden（初始 13 fixtures，后续扩展到 47）与线程故障测试；
- T1 已完成：删除 process 公开接口/实现、CLI 选项、CMake target、process 测试；
  删除 process worker JS；保留 `RuntimeEnv` 与线程 JSON bridge；
- T2 已完成：`WorkerProtocol` 收敛为 `JsBridge`，删除 ready/shutdown/messageType
  与 shutdown 分支；线程 JSON bridge 保留；
- T3 已完成：文档与测量收尾，spike 报告迁入 `docs/spike-report.md`；
- R2 已完成：pugixml 策略、`svg_parse_failed`、47 个 golden；
- R1 仓库内部分已完成：install/export、`find_package`、独立 consumer、
  LunaSVG/QtSvg component 与安装后 CLI 已验证；
- R1 外部 Qt M0/M1 仍由 `rich-text-render` 规划；
- `archive/process-runtime` 已在 T3 删除；对应快照 commit 仍在历史中。

约束：

- `master`：当前开发分支；
- R3/R4 已解除阻塞；R1 只等待外部 Qt 消费验证。

详细记录见 [`THREAD_ONLY_REFACTOR.md`](THREAD_ONLY_REFACTOR.md)。

后置决策：

- 是否收敛为 LunaSVG 单一光栅后端、是否增加 TTC 提取器，见
  [`decisions/ADR-0001-raster-backend.md`](decisions/ADR-0001-raster-backend.md)（Deferred）。

## 7. 文档分工

| 文档 | 回答的问题 |
|---|---|
| `docs/STATUS.md` | 现在是什么状态，哪些缺口还在 |
| `docs/ROADMAP.md` | 接下来做什么，优先级与验收是什么 |
| `DESIGN.md` | 为什么这样设计，否掉了什么 |
| `docs/Interface/` | 接口行为、所有权、线程、错误 |
| `docs/Implement/` | 后端怎么实现 |
| `docs/FLOW.md` | 运行时顺序、状态机与失败路径 |
| `docs/spike-report.md` | 环境、测量方法与当前 thread-only 数据 |
| `docs/decisions/` | 后置决策的背景、选项与触发条件 |
| `AGENTS.md` | 如何修改、提交与协作 |
