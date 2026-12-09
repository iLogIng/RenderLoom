# ROADMAP

- Status: Draft
- Date: 2026-12-09
- Scope: 计划中的工程方向、里程碑、验收与决策门；不定义接口行为
- Related: `DESIGN.md`、`docs/STATUS.md`、`docs/Interface/`、`docs/Implement/`、`docs/FLOW.md`

> 本文件回答“接下来做什么、为什么、做到什么程度算完成”。
> 当前事实与缺口以 `docs/STATUS.md` 为准，设计取舍以 `DESIGN.md` 为准，
> 接口行为以 `docs/Interface/` 为准。ROADMAP 不是契约，方向和优先级可以调整。

## 0. 当前判断

- RenderLoom 本身是窄众基础设施；它的价值需要一个具体消费者来兑现。
- 消费者优先级：**Qt 富文本控件** > CLI/服务端渲染 > 跨语言 SDK。
- 因此顺序是：先让 Qt 消费者跑通，再补分发与安全，最后才考虑跨语言与更多平台。
- 没有消费者验证的功能（C ABI、Android 全量应用、预编译字节码）不应提前投入。

## 1. 工作流

| ID | 目标 | 优先级 | 依赖 | 完成标准 |
|---|---|---|---|---|
| R1 | Qt 消费者：`renderloom-qt` + `MarkdownPreviewWidget` | P0 | 现有 `rich-text-render` 模块 | 独立 Qt 工程可通过 CMake 使用控件渲染 Markdown |
| R2 | SVG 策略与安全清洗（评估 pugixml） | P0 | 无 | 白名单策略 + 对抗测试；不宣称完整沙箱 |
| R3 | 分发与接入门槛：install/export、CI、预构建 bundle/CLI | P1 | R1 的消费方式确定 | `find_package(RenderLoom)` 可用；CI 构建测试；Release 产物带 SHA-256 |
| R4 | 性能与边界：Mermaid fixtures、qjs 字节码测量 | P1 | R1 的真实内容 | 边界用例通过；字节码收益有数据 |
| R5 | 平台：Android NDK 最小验证 → Qt for Android；Windows 执行宿主 | P2 | R1/R3 | 至少一个移动端真机证据；Windows 另行评估 |
| R6 | 文档、示例与对比基准 | P2 | R1 有可展示控件 | README 演示图、Qt 示例、可复现对照数据 |

## 2. 里程碑

### M0：观察者替换（不改 UI）

在 `rich-text-render` 内用 RenderLoom 替换 `RendererService` 与 `RendererWorker`，
保持 `MainWindow`、Markdown 预处理、文档构建和缓存路径不变。

验收：

- 同一批 Markdown 文档在旧实现与新实现下生成等价的 block 数量与 SVG；
- 深色/浅色、代码高亮、表格、列表、图片与链接行为不变；
- 取消、主题切换、文件切换不会留下挂起任务；
- 桌面默认 process，thread 可通过配置切换；
- 现有测试全部通过，新增一条 RenderLoom 适配器回归测试。

### M1：抽出 Qt 控件库

新建 `renderloom-qt`（或等价命名的独立库），包含：

- `MarkdownRenderController`：预处理 → RenderLoom 提交 → 文档构建 → 对象注册 → 刷新；
- `MarkdownPreviewWidget`：`setMarkdown`、`appendMarkdown`、主题、base URL、取消；
- SVG 对象 handler、内容寻址缓存、主题映射。

验收：

- 一个最小 demo 只需 `widget->setMarkdown(...)` 即可看到公式与图表；
- 控件不依赖 `MainWindow`、文件历史、设置窗口；
- 回调线程正确切回 GUI 线程；
- 缓存键包含库版本、renderer 版本、kind、source、主题与 raster 参数；
- 控件可被另一个 Qt 工程通过 CMake 直接消费。

### M2：安全与分发

验收：

- SVG 输出经过明确的元素/属性/URL 策略；
- 拒绝 `script`、事件属性、`javascript:`、外部 `href`、`foreignObject`（按策略）、
  `<!DOCTYPE>`/实体异常输入；
- 对抗语料与回归测试入库；
- `install/export` + `find_package(RenderLoom)`；
- CI 构建与测试；Release 附带 CLI、`js/dist`、manifest 与 SHA-256。

### M3：Android 最小验证

验收：

- NDK 交叉编译 `core + runtime-thread`；
- 资产形式的 embed bundle 可加载；
- 不启动 qjs 子进程即可渲染 MathJax/Mermaid；
- 记录真机/模拟器冷启动、耗时与峰值内存；
- 再评估 Qt for Android 控件集成。

### M4：按数据决策的优化

- qjs 预编译字节码：只有在测量显示 bundle 解析占冷启动显著比例时实施；
- C ABI：只有在出现 Qt 以外的真实消费者时实施；
- Windows 执行宿主：按需求评估，不与 Android 抢资源。

## 3. 工作流说明

### R1 Qt 消费者

动机：RenderLoom 需要真实消费者来验证 API、线程与缓存边界；Qt 控件同时是
最直接的可展示产品。

范围：

- 复用 `rich-text-render` 的 `MarkdownPreprocessor`、`MarkdownDocumentBuilder`、
  `SvgObjectHandler`、`SvgCache`、`PreviewStyle`；
- 删除或替换 `RendererWorker` 与 `RendererService` 的 qjs 进程调度；
- `MainWindow` 保留为示例应用，不进入控件库。

不做：

- 把 Markdown 解析或 Qt 类型放进 `renderloom::core`；
- 第一版就做增量 block diff、可见区域优先、跨消息选区；
- 把示例应用的设置、历史、文件导航塞进控件。

### R2 SVG 策略与安全清洗

动机：当前清洗是字符串扫描，不是白名单；这与 `DESIGN.md` 的安全边界承诺不符。
引入 XML DOM 解析可以把“格式归一化”和“元素/属性策略”分开，并为后续安全审计提供基础。

候选：`pugixml`（MIT，DOM，单头文件 + 单实现文件，可无异常编译）。
评估结论与集成方式见当次决策记录；本文件只约定验收：

- 解析失败、超限、深层嵌套、实体/DOCTYPE、外部引用都有确定行为；
- 保留 MathJax 根 `style` 中影响排版的属性（例如 `vertical-align`），
  不采用“一律剥 style”的粗暴策略；
- SVG 输出仍通过现有 fixtures 与 process/thread parity；
- 光栅化对比无明显回归；
- 不把“白名单”宣传成完整沙箱。

### R3 分发与接入

- `install/export` 是独立仓库消费 RenderLoom 的前提；
- CI 至少覆盖 Linux 构建、测试与 bundle 构建；
- Release 产物：CLI、`js/dist`、manifest、许可证材料；
- 预构建 bundle 让 C++ 用户无需 Node.js；
- C ABI 暂缓，避免在 API 冻结前承诺跨语言 ABI。

### R4 性能与边界

- Mermaid 边界 fixtures：中英文混排、长标签、换行、嵌套 subgraph、边标签、
  特殊字符、空/错误输入、34 类图中的实际子集；
- 同时验证 SVG 尺寸与位图文字是否截断；
- qjs 字节码：先测量 `JS_Eval` 占比；字节码与 QuickJS 版本绑定，
  需要重建流程、manifest 与 Android 交叉生成；
- 性能改动必须更新 `spikes/report.md` 的方法与数据。

### R5 平台

- Android：先最小 NDK 可执行程序，再 Qt for Android；不先做完整 App；
- 字体、APK 体积、冷启动、内存是验收项；
- Windows 进程运行时需要独立实现（CreateProcess + 管道 + Job Object），
  不假定 POSIX 代码可移植。

### R6 文档与示例

- 控件完成后补 README 演示图与 `examples/qt-widget`；
- 对比 mermaid-cli 时只写可复现的冷启动、体积、内存数据；
- 示例要能独立构建，不依赖本机路径或私有资源。

## 4. 决策门

| 门 | 条件 | 不满足时 |
|---|---|---|
| 进入 R3 分发 | R1 控件能在独立工程中构建并使用 | 继续打磨控件，不发布 SDK |
| 进入 C ABI | 出现 Qt 之外的真实消费者或明确需求 | 暂缓 |
| 进入字节码 | 测量显示解析占冷启动显著比例，且 Android 是目标 | 保持源码加载 |
| 进入完整 Android App | 最小 NDK 验证通过，Qt Android 工具链就绪 | 只保留 NDK 证据 |
| 宣称 SVG 安全 | R2 白名单与对抗测试完成 | 保持“兼容层，不是安全白名单”的表述 |

## 5. 暂缓与非目标

- 跨语言 SDK、C ABI、包管理器分发（vcpkg/Conan）；
- iOS；
- 完整 Markdown 阅读器或编辑器；
- 库内缓存、流式 API 的通用抽象；
- 远程渲染服务；
- 以 RenderLoom 独立获取广泛外部采用为目标。

## 6. 文档分工

| 文档 | 回答的问题 |
|---|---|
| `docs/STATUS.md` | 现在是什么状态，哪些缺口还在 |
| `docs/ROADMAP.md` | 接下来做什么，优先级与验收是什么 |
| `DESIGN.md` | 为什么这样设计，否掉了什么 |
| `docs/Interface/` | 接口行为、所有权、线程、错误 |
| `docs/Implement/` | 后端怎么实现 |
| `docs/FLOW.md` | 运行时顺序、状态机与失败路径 |
| `AGENTS.md` | 如何修改、提交与协作 |
