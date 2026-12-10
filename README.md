# RenderLoom

一个独立的、可嵌入的 SVG 渲染运行时：在进程内线程或独立子进程中执行
MathJax / Mermaid 的 JavaScript 渲染，输出规范化 SVG，可选栅格化为位图。

RenderLoom 是渲染内核，不是聊天客户端的一部分。它不知道会话、消息、主题设置、
缓存目录或文档模型；这些都属于宿主。宿主只提交源码和参数，拿回 SVG / Bitmap。

- 状态：spike 实现 + 接口化重构；桌面 Linux 已验证，Android 证据缺失，见
  [`docs/STATUS.md`](docs/STATUS.md) 与 [`spikes/report.md`](spikes/report.md)。
- 版本：0.1.0（API 未冻结）。
- 方向：thread-only + 宿主进程隔离（R1/R2 后实施）；当前仍保留 process 组件，
  见 [`docs/ROADMAP.md`](docs/ROADMAP.md) §6。
- 命名：RenderLoom（`renderloom` 命名空间、`RenderLoom` CMake package）。

## 设计纪律

本项目借鉴 SoulsEngine 的接口组织方式，但不复制它的引擎架构：

- 公开抽象接口、工厂创建、后端实现藏在 `src/`；
- 宿主显式装配：每个渲染 kind 一个 `RuntimeEnv`，光栅化通过工厂注入；
- 没有全局注册表、ServiceLocator、环境变量或配置文件搜索；
- 第三方类型不出现在公开头文件；
- 错误码跨越库边界，不使用 C++ 异常；
- `docs/Interface` 写契约，`docs/Implement` 写后端实现。

## 分层与组件

```
Host
  -> Renderer facade          (include/renderloom/Renderer.hpp)
       -> RuntimeEnv (math)      thread / process
       -> RuntimeEnv (mermaid)   thread / process
       -> PostPipeline           SVG normalize + optional raster
       -> completion thread      serialized callbacks
  -> RenderRequest -> RenderResult
```

CMake 组件：

| 组件 | 内容 | 依赖 |
|---|---|---|
| `renderloom::core` | 类型、错误、JobHandle、调度门面、SVG 规范化、后处理池 | 无 Qt / 无 JS 引擎 |
| `renderloom::runtime-thread` | 内嵌 QuickJS-ng，每 lane 一个 context | `core` + QuickJS-ng |
| `renderloom::runtime-process` | qjs 子进程，NDJSON v1 | `core`（POSIX） |
| `renderloom::raster-lunasvg` | LunaSVG 位图 adapter | `core` + LunaSVG |
| `renderloom::raster-qtsvg` | QtSvg 位图 adapter | `core` + Qt6 |
| `renderloom::renderer` | `core` 的门面别名（需自行链接 runtime 组件） | `core` |

宿主按平台选择组件：桌面通常 `core + runtime-process (+ runtime-thread) + raster`，
Android 只链接 `core + runtime-thread`。

## 目录

```
include/renderloom/       公共头文件（CamelCase .hpp）
src/core/                 门面、任务表、后处理、SVG 规范化、线协议
src/runtime/              公共 lane 调度
src/runtime/thread/       内嵌 QuickJS-ng 运行时
src/runtime/process/      qjs 进程运行时
src/raster/               位图 adapter
js/                       MathJax/Mermaid bundle 构建输入与 dist（Node 仅构建时）
tools/                    CLI、依赖获取、内存测量
tests/                    CTest 用例与 fixtures
docs/Interface/           接口契约
docs/Implement/           后端实现说明
docs/FLOW.md              运行顺序、状态机与失败路径
docs/ROADMAP.md           后续工程方向、里程碑与验收
docs/THREAD_ONLY_REFACTOR.md  thread-only 重构记录、风险与实施顺序
spikes/report.md          spike 结论与测量
```

## 依赖

必需：

- C++20 编译器、CMake ≥ 3.21、Ninja；
- 线程运行时：QuickJS-ng v0.18.0 源码（`tools/fetch-deps.sh` 固定 commit）；
- 进程运行时：一个 `qjs` 可执行文件（默认构建会一起编出 QuickJS-ng CLI）；
- 渲染 bundle：Node.js 20+ 与 npm（仅构建时），见 `tools/build-renderers.sh`。

可选：

- LunaSVG ≥ 3.5（`find_package(lunasvg)`）；
- Qt6 Gui + Svg（仅 `raster-qtsvg` 组件依赖 Qt）。

版本固定：QuickJS-ng v0.18.0、MathJax 3.2.2、Mermaid 13.0.0-alpha.3、esbuild 0.25.0。

## 构建

```bash
tools/fetch-deps.sh          # 拉取 QuickJS-ng（固定 tag/commit）
tools/build-renderers.sh     # 生成 js/dist 下的 bundle + SHA-256 manifest

cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

主构建预设：

| Preset | 内容 |
|---|---|
| `dev` | 全量开发：thread + process、LunaSVG + QtSvg、CLI、测试 |
| `release` | 全量发布：同 `dev`，Release，测试关闭 |
| `svg-only` | thread runtime，无 raster、无 CLI；只输出 SVG 的库/测试配置 |
| `core-only` | 无 runtime、无 raster、无 CLI；只验证 core |

需要 Debug 符号或去掉 Qt 时，不必新增主预设，直接在 `dev` 上覆盖缓存变量：

```bash
cmake --preset dev -DCMAKE_BUILD_TYPE=Debug
cmake --preset dev -DRENDERLOOM_RASTER_QT=OFF   # LunaSVG-only
```

`svg-only` 暂不启用 CLI：当前 CLI 默认 process，thread-only 删除 process 后会把
默认改为 thread，再恢复 CLI。`core-only` 只构建 `test_core`，其余 runtime 用例
按预期跳过。

没有网络或不想构建 bundle 时，`ctest` 会跳过依赖 bundle 的用例，而不是失败。

## 命令行

```bash
# SVG 输出到 stdout
build/dev/renderloom render --kind math --source 'E = mc^2'

# Mermaid + 进程运行时
build/dev/renderloom render --kind mermaid --runtime process --file diagram.mmd

# 注册 fallback 字体（LunaSVG 需要 TTF/OTF）并渲染中文公式
build/dev/renderloom render --kind math \
    --file formula.tex \
    --raster lunasvg \
    --font /path/DroidSansFallbackFull.ttf \
    --png out.png

# 允许顶层 \\ 换行（常见输入；默认仍保持 LaTeX 语义）
build/dev/renderloom render --kind math \
    --wrap-linebreaks \
    --file formula.tex

# 线程运行时 + LunaSVG 位图
build/dev/renderloom render --kind mermaid \
    --runtime thread \
    --raster lunasvg \
    --scale 2 \
    --background FFFFFFFF \
    --file diagram.mmd \
    --png out.png \
    --json

build/dev/renderloom render --kind math \
    --runtime thread \
    --raster lunasvg \
    --scale 2 \
    --background FFFFFFFF \
    --wrap-linebreaks \
    --file formula.tex \
    --png out.png \
    --json

# 批量请求（每行一个 JSON）
build/dev/renderloom batch \
    --input requests.jsonl \
    --runtime thread \
    --png-dir out/

# 吞吐基准
build/dev/renderloom bench --kind math --count 300 --workers 4
```

`--file` 读取的是原始渲染源码（TeX 或 Mermaid），不做 Markdown 解析；
从 Markdown 中提取公式或图块属于宿主职责。

`--font` 注册进程级 fallback 字体：LunaSVG 接受 TTF/OTF（显式传空 family 即
fallback），QtSvg 通过 `QFontDatabase` 注册。库不内置 CJK 字体；没有可用字体时
`\\text{}` 中的中文仍会显示方框。`--wrap-linebreaks` 只影响 display 模式，
把顶层 `\\`/`\newline` 包进多行环境。

CLI 不把构建机路径编译进二进制：`--qjs`/`--bundle-dir` 未提供时依次检查
`RENDERLOOM_QJS`/`RENDERLOOM_BUNDLE_DIR`、可执行文件旁的构建树布局、`PATH`。
`--raster qtsvg` 自动进入 headless 模式（`QT_QPA_PLATFORM=offscreen`），
并在配置根不可写时回退到按 uid 的私有临时目录，不会弹出 Qt 错误框。

## 嵌入 API

宿主显式装配两个运行时和一个可选光栅工厂：

```cpp
#include <renderloom/LunaSvgRaster.hpp>
#include <renderloom/ProcessRuntime.hpp>
#include <renderloom/Renderer.hpp>

std::string error;

renderloom::ProcessRuntimeConfig mathConfig;
mathConfig.kind = renderloom::Kind::math;
mathConfig.qjsPath = "/usr/local/bin/qjs";
mathConfig.workerScriptPath = "/usr/share/renderloom/mathjax-worker.mjs";
mathConfig.lanes = 2;

auto mathRuntime = renderloom::createProcessRuntime(mathConfig, &error);

renderloom::ProcessRuntimeConfig mermaidConfig = mathConfig;
mermaidConfig.kind = renderloom::Kind::mermaid;
mermaidConfig.workerScriptPath = "/usr/share/renderloom/mermaid-worker.mjs";
auto mermaidRuntime = renderloom::createProcessRuntime(mermaidConfig, &error);

renderloom::RendererConfig config;
config.mathRuntime = std::move(mathRuntime);
config.mermaidRuntime = std::move(mermaidRuntime);
config.rasterizerFactory = [] {
    return renderloom::createLunaSvgRasterizer();
};

auto renderer = renderloom::createRenderer(std::move(config), &error);

renderloom::RenderRequest request;
request.kind = renderloom::Kind::math;
request.source = "E = mc^2";

const renderloom::RenderResult result = renderer->renderSync(std::move(request));
renderer->shutdown();
```

线程运行时把 bundle 文本交给库，库不读文件：

```cpp
#include <renderloom/ThreadRuntime.hpp>

renderloom::ThreadRuntimeConfig mathConfig;
mathConfig.kind = renderloom::Kind::math;
mathConfig.embeddedBundle = readFile("mathjax-embed.mjs");
mathConfig.lanes = 2;
```

异步提交与取消：

```cpp
const renderloom::JobHandle handle = renderer->submit(
    std::move(request), [](renderloom::JobHandle job, renderloom::RenderResult result) {
        // completion 线程上串行调用；完成后 job 句柄失效
    });
renderer->cancel(handle);   // 排队中移除；执行中中断；结果仍回调一次
```

`JobHandle` 是 `{index, generation}` 弱引用：任务完成或取消后 generation 递增，
旧句柄不会误取消复用了同一槽位的新任务。

## 行为约定

- 每个请求都在提交阶段校验：空源码、超长源码、未知 Mermaid 主题/主题变量、
  非法光栅参数会被拒绝（`submit` 返回无效句柄，`renderSync` 返回错误）。
- 超时、取消、崩溃、内存上限都会丢弃执行宿主，下一个任务重建；不会复用卡死的 worker。
- 渲染结果中的 `width`/`height` 统一换算为 CSS 像素并保留 `viewBox`；
  `currentColor` 按请求主题替换；`#RRGGBBAA` 展开为 `#RRGGBB` + `fill-opacity`；
  脚本、事件属性和 `javascript:` 链接会被移除。
- 回调在单一 completion 线程上串行执行；`shutdown()` 会取消未完成任务、回收线程与
  子进程，返回后不再有回调，可重复调用。
- 回调内可以 `cancel()`，但不能销毁 `Renderer`，也不能调用 `renderSync()`/`shutdown()`。

## 测试

```bash
ctest --preset dev
```

覆盖：核心归一化/协议/校验/句柄、进程运行时、线程运行时、双运行时逐字节对齐、
并发/取消/队列上限/shutdown、两种光栅 adapter，以及 CLI headless 回归。

## 安全边界

- JS bundle 是随包分发的受信任代码；MathJax/Mermaid 源码是不可信数据；
- SVG 清洗是嵌入兼容层，不是安全白名单；
- 进程运行时用 `RLIMIT_AS`/`RLIMIT_CPU` 限制子进程；线程运行时用 QuickJS 堆上限和
  中断处理器；两者都不提供网络/文件系统隔离；
- 库不读环境变量、不读配置文件、不写用户目录；路径与资源全部由宿主注入。

## 许可

核心库 MIT，见 [`LICENSE`](LICENSE)；第三方组件与分发义务见
[`THIRD_PARTY.md`](THIRD_PARTY.md)。
