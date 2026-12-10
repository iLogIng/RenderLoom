# AGENTS.md

> 本文件记录 AI 助手在 RenderLoom 仓库中的操作范围、工作区职责、协作流程与工程规范。
> 接口行为以 `docs/Interface/` 为准，后端实现说明以 `docs/Implement/` 为准，
> 设计理由与取舍以 `DESIGN.md` 为准，当前状态以 `docs/STATUS.md` 为准。

## 当前阶段

- 项目：RenderLoom，独立、可嵌入的 SVG 渲染运行时。
- 版本：0.1.0，spike 实现与接口化重构阶段；API 未冻结。
- 桌面 Linux 已有构建、测试与基准证据；Android 证据缺失；Windows 进程运行时未实现。
- RenderLoom 不是 locvas、SoulsEngine 或任何聊天客户端的一部分。
- 当前重点：thread-only 重构（见 `docs/THREAD_ONLY_REFACTOR.md`）；R1/R2 暂缓。
- 允许为了接口纪律重构，但不允许无说明地改变公开契约。

## 一、文档权威与变更流程

### 文档权威

冲突时按以下顺序取舍，并先报告冲突，不静默修改：

1. `docs/Interface/`：接口签名、所有权、线程、生命周期、错误与取消语义；
2. `docs/PROTOCOL.md`：内部线协议 v1；
3. `DESIGN.md`：架构理由、取舍、性能与安全边界；不得与 Interface 冲突；
4. `docs/Implement/`：后端实现说明，非规范；
5. `docs/FLOW.md`：运行顺序、状态机与失败路径；解释性，不定义字段；
6. `docs/STATUS.md`、`spikes/report.md`：当前状态、缺口与测量；
7. `docs/ROADMAP.md`：计划、优先级与验收；不定义接口行为；
8. `docs/THREAD_ONLY_REFACTOR.md`：阶段性重构记录、风险与实施顺序；
9. `README.md`：使用入口；不定义契约；
10. 本文件：协作与操作规则，不定义产品行为。

### 接口变更流程

任何公开接口变化按顺序执行：

1. 先说明动机、影响面与被否方案；
2. 更新 `docs/Interface/`（必要时同步 `DESIGN.md`）；
3. 更新代码与测试；
4. 更新 `docs/Implement/`、`docs/STATUS.md` 与 `README.md`；
5. 全量测试通过后提交。

不在测试未覆盖的情况下修改公开契约；不把未完成的 spike 结论写成已冻结 API。

### 沟通记录

设计讨论的结论必须落进正式文档或 commit message。仓库不保留会话稿、参与者信息或
对话过程；文档、注释与 commit 必须能脱离对话历史独立理解。

## 二、协同准则

- 缺失依赖或环境不满足时，先报告并提供获取方式，不伪造构建、测试或测量结果。
- 技术选型、公开接口、依赖版本、许可证策略的变化必须先讨论，再改代码。
- 不把聊天、会话、Provider、工具审批、UI、应用配置等宿主概念带回 RenderLoom。
- 不把 AI 会话元信息、阶段代号、构建机绝对路径写入程序、注释、文档或 commit。
- 任何新抽象都必须回答：解决了哪个真实问题，是否有第二个实现或明确演进路径。
- 只有真实多实现才抽象；QuickJS-ng 暂不插件化。
- 优先修复根因，不用临时开关掩盖问题；临时结构在不再适当时替换为目标结构。

## 三、操作范围

### 可以直接修改

- `include/renderloom/`：公共接口；
- `src/core/`、`src/runtime/`、`src/raster/`：实现；
- `tests/`：CTest、fixtures、协议与并发测试；
- `tools/`：依赖获取、bundle 构建、CLI、测量工具；
- `docs/Interface/`、`docs/Implement/`、`docs/ARCHITECTURE.md`、`docs/STATUS.md`、`docs/PROTOCOL.md`；
- `CMakeLists.txt`、`CMakePresets.json`、`README.md`、`AGENTS.md`、`DESIGN.md`、`.clangd`。

### 需要维护者确认

- 修改公开接口签名、所有权、线程契约或错误分类；
- 增加、移除或替换 runtime、raster 后端或 JS 引擎；
- 修改第三方依赖版本、许可证策略或 bundle 版本；
- 修改 `third_party/` 中的源码或固定 revision；
- 发布、打包、签名、CI secret、push、强推或重写历史。

### 禁止

- 让 core 依赖 Qt Widgets、QProcess、QuickJS、LunaSVG 或具体 raster；
- 让第三方头文件进入 `include/renderloom/`；
- 在公开 API 用 C++ 异常跨库边界；
- 把宿主配置、环境变量搜索、用户目录、会话状态放进库核心；
- 提交 `build/`、`js/dist/`、`js/node_modules/`、`.cache/` 或本机绝对路径；
- 为了让测试通过而删除断言、跳过失败用例或伪造输出。

## 四、工作区职责

| 工作区 | 职责 | 依赖方向 |
|---|---|---|
| `include/renderloom/` | 公开抽象、值类型、错误、句柄 | 标准库 |
| `src/core/` | 门面、JobTable、SVG 规范化、后处理、线协议 | 标准库 |
| `src/runtime/LanePool.*` | 两个运行时共享的 lane 调度 | core |
| `src/runtime/thread/` | QuickJS-ng 线程运行时 | core + QuickJS-ng |
| `src/runtime/process/` | qjs 子进程运行时 | core + POSIX |
| `src/raster/` | LunaSVG / QtSvg 位图 adapter | core + 对应库 |
| `js/` | MathJax/Mermaid bundle 与构建入口 | Node 仅构建时 |
| `tests/` | 契约、对齐、并发、CLI 回归 | 库与组件 |
| `docs/Interface/` | 签名、所有权、线程、错误、取消 | 正式契约 |
| `docs/Implement/` | QuickJS、进程、bundle、LunaSVG 细节 | 后端实现 |
| `third_party/` | 固定版本第三方源码 | 只读或脚本获取 |
| `tools/` | 依赖获取、bundle 构建、CLI、测量 | 构建与开发 |

依赖必须单向：`host -> 所选组件 -> core -> 标准库`；第三方只进入对应后端。
新增跨目录 include 前先确认依赖方向，不允许后端反向依赖宿主或 core 反向依赖后端。

## 五、设计约束

1. 三个正交抽象：`Renderer`、`RuntimeEnv`、`SvgRasterizer`。
2. 宿主显式装配：每个 kind 一个 `RuntimeEnv`，一个可选 rasterizer 工厂；
   没有全局注册表或 ServiceLocator。
3. core 不接触 JS 引擎、进程、Qt、LunaSVG。
4. 公开头只使用标准 C++ 类型；`JobHandle` 使用 `index + generation`。
5. `submit`/`cancel`/`shutdown` 的所有权与回调线程必须写进接口文档。
6. 取消、超时、崩溃、内存上限、队列上限必须有确定行为，并有测试。
7. 同一 fixtures 在 process 与 thread 运行时输出应对齐；差异必须有文档解释。
8. SVG 清洗是 QtSvg/嵌入兼容层，不是完整安全白名单；不得宣称完整沙箱。
9. 库不读环境变量、不读配置文件、不写用户目录；路径和资源由宿主注入。
10. 线程运行时是默认路径；内置 process runtime 计划在 R1/R2 后删除，
    需要硬隔离的宿主在独立进程中运行整个 Renderer。
11. renderer-js 由 bundle 承担，不新增按引擎划分的 C++ 类。
12. 后处理与执行宿主分离：规范化/光栅化不进入 `RuntimeEnv`。

## 六、接口与错误规范

- 公开类为纯虚接口，实例由工厂返回；实现类只出现在 `src/`，不进入安装头。
- 错误使用 `RenderError` / `RenderErrorCode`；不抛异常跨越接口。
  `message` 面向诊断，程序逻辑只依赖 `code`。
- 取消是独立结果：`cancelled` 表示显式取消，`shutdown` 表示关闭导致；
  两者都保证恰好一次回调。
- 回调在单一 completion 线程上串行执行；回调内可以 `cancel`，
  不能销毁 `Renderer`，不能调用 `renderSync` 或 `shutdown`。
- 新增错误码必须说明来源、是否可重试，以及宿主应采取的动作。
- 公开 API 的 bool getter 使用 `is`/`has`/`can` 前缀。

## 七、命名与代码规范

### 命名

- 命名空间：`renderloom`；内部实现使用 `renderloom::detail`；
  头文件禁止 `using namespace`。
- 文件：PascalCase，例如 `Renderer.hpp`、`QuickJsEngine.cpp`；
  公开头扩展名 `.hpp`，内部头同样 `.hpp`。
- 类/结构体/枚举：PascalCase；枚举值 camelCase（与现有 `RenderErrorCode` 一致，
  新增枚举保持统一，不混用两种风格）。
- 函数/局部变量/参数：camelCase；成员：`m_camelCase`；静态成员：`s_camelCase`。
- 常量：`kPascalCase`；宏：`RENDERLOOM_` + SCREAMING_SNAKE_CASE。
- include guard：`#pragma once`。
- `RENDERLOOM_API` 只用于公开声明；内部符号不加导出宏。
- 第三方类型不进入公开头；QuickJS/LunaSVG/Qt 头只出现在对应实现文件或 adapter 源文件。

### 代码风格

- C++20；4 空格缩进；不使用 Tab；行宽目标 100 列。
- 左花括号同层；单行 `if` 必须带花括号；`nullptr` 优先于 `NULL`。
- include 顺序：对应头文件 → 标准库 → 项目头 → 第三方头，空行分组。
- 传值参数用于快照/所有权转移；只读字符串用 `std::string_view`；
  返回错误用 `RenderError*` 或结果类型，不用输出引用堆叠。
- 注释说明职责、所有权、线程与失败行为，不写会话过程、不写显而易见的代码。

## 八、构建与测试

- 工具链：C++20、CMake ≥ 3.21、Ninja。
- 依赖：QuickJS-ng v0.18.0、MathJax 3.2.2、Mermaid 13.0.0-alpha.3、esbuild 0.25.0。
- 首次构建：`tools/fetch-deps.sh`、`tools/build-renderers.sh`。
- 常用命令：

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

- 主预设：`dev`、`release`、`svg-only`、`core-only`。
  Debug 用 `dev` + `-DCMAKE_BUILD_TYPE=Debug`；LunaSVG-only 用 `dev` +
  `-DRENDERLOOM_RASTER_QT=OFF`。
- 每个 bug 修复必须有回归测试；接口变化必须同时更新对齐/并发/错误用例。
- 不允许为了通过测试而跳过失败用例、伪造输出或删除断言；
  没有 bundle 或网络时，测试以 `SKIP_RETURN_CODE` 明确跳过，而不是误报 PASS。
- 构建不得新增 warning；提交前至少跑一次 `ctest --preset dev`。
- 性能相关改动需重跑 `renderloom bench` 并在 `spikes/report.md` 更新方法与数据。

## 九、第三方依赖与许可证

- 同一库只有一个来源：单头文件 vendor、源码脚本获取或系统 `find_package`，不混用。
- 版本固定并记录在 `THIRD_PARTY.md` 与 `third_party/README.md`；
  升级版本需要单独提交说明原因并跑全量测试。
- MathJax/Mermaid 由 `js/package.json` + lockfile 固定，bundle hash 记录在 manifest。
- 新增或升级依赖必须检查许可证、分发义务与 Android/Windows 可用性；
  不把 GPL/AGPL 依赖引入核心。
- 第三方头文件不得进入公开接口；Qt/LunaSVG 只允许出现在对应 adapter 目标。

## 十、安全边界

- JS bundle 是随包分发的受信任代码；MathJax/Mermaid 源码是不可信输入。
- 进程运行时只提供进程级资源限制，不是 OS 沙箱；
  线程运行时没有崩溃隔离，QuickJS 原生崩溃会杀死宿主。
- SVG 清洗只做尺寸/颜色/基础 active-content 处理，不是完整白名单。
- 不记录源码、SVG、用户内容、stderr 原文或密钥到持久日志。
- 新增外部输入字段必须同时有长度、类型、枚举校验与测试。

## 十一、编辑器与工具链

- C++ 文件应为 `filetype=cpp`，CMake 为 `cmake`，JS/MJS 为 `javascript`，
  Markdown 为 `markdown`。
- nvim 的 `syntax` 为空不一定是错误：启用 Tree-sitter 后 `syntax` 可能为空。
  用 `:set ft?` 与
  `:lua print(vim.treesitter.highlighter.active[vim.api.nvim_get_current_buf()] ~= nil)`
  判断；未启用时执行 `:lua vim.treesitter.start()`，确认 cpp/cmake/markdown parser 已安装。
- 项目提交 `.clangd`，将 clangd 指向 `build/dev` 的 `compile_commands.json`。
  CMake 只把编译数据库写进预设构建目录；没有 `.clangd` 时 clangd 会使用 fallback
  flags，表现为找不到 `renderloom/*.hpp`、`std::uint64_t` 等错误。
  切换预设时同步修改 `.clangd`，或用 `clangd --compile-commands-dir=build/<preset>` 验证。
- 快速自检：

```bash
clangd --check=include/renderloom/Renderer.hpp
```

  期望输出 `All checks completed, 0 errors` 且日志包含
  `Loaded compilation database from .../build/dev/compile_commands.json`。
- nvim state 目录不可写（沙箱、只读 `HOME`）时，LSP 日志打开失败会让
  `FileType`/`BufReadPost` autocmd 报错，可能中断后续 Tree-sitter 启动。
  确保 `XDG_STATE_HOME` 可写，或把 LSP 日志级别关闭/重定向。
- `~/.local/state/nvim/lsp.log` 可能因 LSP stderr 持续增长；检查大小并按需清理。
- 项目不附带 nvim 插件配置；编辑器行为由用户配置负责，只提供 `.clangd` 与文档说明。

## 十二、版本控制与提交

- 分支：`main`、`dev`、`feat/*`、`fix/*`、`refactor/*`、`docs/*`。
- commit：`<type>(scope): <subject>`，type 取
  `feat`、`fix`、`refactor`、`docs`、`test`、`build`、`perf`、`chore`。
- 一个 commit 只做一件事；重构与行为变化分开；文档与代码可以同 commit，
  但必须能说明因果关系。
- commit message 写动机、影响面与验证方式，不写会话元信息。
- 提交前：构建通过、相关 CTest 通过、`git status` 无未预期产物、无本机绝对路径。
- 不修改已推送历史；需要回滚时新增 revert commit。

## 十三、完成定义

一个变更只有在以下条件满足时才算完成：

- 构建通过，无新增 warning；
- 相关 CTest 通过（`ctest --preset dev`）；
- 公共接口、错误、线程、取消语义已写入 `docs/Interface/`；
- 后端实现变化已写入 `docs/Implement/`；
- 没有第三方类型泄漏到公开头；
- 没有引入宿主概念；
- 变更范围、已知限制与缺口已更新到 `docs/STATUS.md`；
- 影响性能时更新测量方法与 `spikes/report.md`；
- 工作区无构建产物或本机路径进入提交。

## 十四、当前缺口

- Android NDK/JNI 证据缺失。
- 进程运行时仅 POSIX；已计划在 R1/R2 后随 thread-only 删除。
- 没有 install/export 和 `find_package(RenderLoom)`。
- 线程运行时无崩溃隔离。
- 没有缓存、背压、空闲 worker 退出。
- SVG 不是完整安全白名单。
- 没有 CI；测试与基准目前在本地执行。
