# RenderLoom

一个独立的、可嵌入的 SVG 渲染运行时：在进程内线程或独立子进程中执行
MathJax / Mermaid 的 JavaScript 渲染，输出规范化 SVG，可选栅格化为位图。

RenderLoom 是渲染内核，不是聊天客户端的一部分。它不知道会话、消息、主题设置、
缓存目录或文档模型；这些都属于宿主。宿主只提交源码和参数，拿回 SVG / Bitmap。

- 状态：spike 实现，桌面 Linux 已验证；Android 证据缺失，见
  [`docs/STATUS.md`](docs/STATUS.md) 与 [`spikes/report.md`](spikes/report.md)。
- 版本：0.1.0（未冻结 API）。
- 工作名：RenderLoom（命名冻结前不用于发布）。

## 管线

```
Host
  -> RenderRequest (kind, source, theme, limits, raster)
  -> Renderer facade (queue, generation, cancellation, completion thread)
  -> runtime lane (thread: embedded QuickJS-ng | process: qjs + NDJSON)
  -> renderer-js bundle (MathJax 3.2.2 | Mermaid 13.0.0-alpha.3)
  -> SVG normalization (size units, currentColor, 8-digit hex, active content)
  -> optional raster adapter (LunaSVG | QtSvg)
  -> RenderResult
```

- 进程运行时隔离崩溃与内存，桌面默认；
- 线程运行时无线程外进程，适合移动端和低延迟嵌入；
- 两条运行时输出逐字节一致（见 `tests/test_parity.cpp`）；
- SVG 是核心中间格式，位图只是可选 adapter。

## 目录

```
include/renderloom/       公共头文件（核心 + 可选 raster adapter）
src/                      核心实现（无 Qt 依赖）
  svg/                    SVG 规范化与清洗
  runtime/                队列、进程引擎、内嵌 QuickJS 引擎
  raster/                 光栅化注册表
resource/renderer/        MathJax/Mermaid bundle 构建输入（Node 仅构建时）
tools/                    CLI、依赖获取、内存测量
tests/                    CTest 用例与 fixtures
docs/                     架构、协议、状态
spikes/report.md          spike 结论与测量
```

## 依赖

必需：

- C++20 编译器、CMake ≥ 3.21、Ninja；
- 线程运行时：QuickJS-ng v0.18.0 源码（`tools/fetch-deps.sh` 固定 commit）；
- 进程运行时：一个 `qjs` 可执行文件。默认构建会把 QuickJS-ng 的 CLI 一起编出来；
- 渲染 bundle：Node.js 20+ 与 npm（仅构建时），见 `tools/build-renderers.sh`。

可选：

- LunaSVG ≥ 3.5（`find_package(lunasvg)`）启用 LunaSVG 位图 adapter；
- Qt6 Gui + Svg 启用 QtSvg 位图 adapter（仅 adapter 目标依赖 Qt，核心不依赖）。

版本固定：QuickJS-ng v0.18.0、MathJax 3.2.2、Mermaid 13.0.0-alpha.3、esbuild 0.25.0。

## 构建

```bash
tools/fetch-deps.sh          # 拉取 QuickJS-ng（固定 tag/commit）
tools/build-renderers.sh     # 生成 resource/renderer/dist 下的 bundle + manifest

cmake --preset default
cmake --build --preset default
ctest --preset default
```

预设有 `default`、`debug`、`release`、`no-qt`、`svg-only`；`svg-only` 不编入内嵌运行时
和位图 adapter，只保留进程运行时 + SVG。

没有网络或不想构建 bundle 时，`ctest` 会跳过依赖 bundle 的用例，而不是失败。

## 命令行

```bash
# SVG 输出到 stdout
build/default/renderloom render --kind math --source 'E = mc^2'

# Mermaid + 进程运行时
build/default/renderloom render --kind mermaid --runtime process \
  --file diagram.mmd

# 线程运行时 + LunaSVG 位图
build/default/renderloom render --kind mermaid --runtime thread \
  --raster lunasvg --scale 2 --background FFFFFFFF \
  --file diagram.mmd --png out.png --json

# 批量请求（每行一个 JSON）
build/default/renderloom batch --input requests.jsonl --runtime thread \
  --png-dir out/

# 吞吐基准
build/default/renderloom bench --kind math --count 300 --workers 4
```

`render` 的 stdout 默认是 SVG；`--json` 输出包含 `rendererVersion`、`timingMs`、
错误码的 JSON。`--raster qtsvg` 会自动进入 headless 模式（`QT_QPA_PLATFORM=offscreen`），
不会打开窗口或写入用户配置。

CLI 不把构建机路径编译进二进制：`--qjs`/`--bundle-dir` 未提供时依次检查
`RENDERLOOM_QJS`/`RENDERLOOM_BUNDLE_DIR`、可执行文件旁的构建树布局、`PATH`。

## 嵌入 API

进程运行时：

```cpp
#include <renderloom/renderer.h>

renderloom::RendererOptions options;
options.runtime = renderloom::RuntimeKind::process;
options.qjsPath = "/usr/local/bin/qjs";
options.workerBundleDirectory = "/usr/share/renderloom";

std::string error;
auto renderer = renderloom::Renderer::create(options, &error);
if (!renderer) {
    // error 说明缺少哪个路径或配置
}

renderloom::RenderRequest request;
request.kind = renderloom::Kind::math;
request.source = "E = mc^2";
request.display = true;

const renderloom::RenderResult result = renderer->renderSync(std::move(request));
if (result.ok) {
    // result.svg（已规范化），可选 result.bitmap
}
renderer->shutdown();
```

线程运行时把 bundle 文本交给库，库不读文件：

```cpp
options.runtime = renderloom::RuntimeKind::thread;
options.mathEmbeddedBundle = readFile("mathjax-embed.mjs");
options.mermaidEmbeddedBundle = readFile("mermaid-embed.mjs");
```

异步提交：

```cpp
const auto id = renderer->submit(std::move(request), [](renderloom::JobId job,
                                                        renderloom::RenderResult result) {
    // 在渲染器的 completion 线程上串行调用
});
renderer->cancel(id);
```

位图：

```cpp
#include <renderloom/raster_lunasvg.h>

renderloom::installLunaSvgRasterizer();
request.raster.enabled = true;
request.raster.scale = 2.0;
request.raster.background = renderloom::Color{255, 255, 255, 255};
```

Qt 宿主用 `renderloom::installQtSvgRasterizer()`，并保证宿主已有
`QGuiApplication`。未安装任何 adapter 时，纯 SVG 请求照常工作，位图请求返回
`runtime_unavailable`。

## 行为约定

- 每个请求都由库校验：空源码、超长源码、未知 Mermaid 主题/主题变量、非法光栅参数
  在提交阶段被拒绝（`submit` 返回 `kInvalidJobId`，`renderSync` 返回错误）。
- 超时、取消、崩溃、内存上限都会使执行宿主被丢弃并在下一个任务重建；不会把卡死的
  worker 复用给后续请求。
- 渲染结果中的 `width`/`height` 统一换算为 CSS 像素，保留 `viewBox`；
  `currentColor` 按请求主题替换；`#RRGGBBAA` 展开为 `#RRGGBB` + `fill-opacity`
  （QtSvg 不认识 8 位十六进制，否则会画成黑色）；脚本、事件属性和
  `javascript:` 链接会被移除。
- `Renderer::shutdown()` 会取消未完成任务、回收线程与子进程；之后不再有任何回调。
- 回调在 completion 线程执行；回调内可以调用 `cancel()`，但不能销毁 `Renderer`。

## 测试

```bash
ctest --preset default
```

覆盖：核心归一化/协议/校验、进程运行时、线程运行时、双运行时逐字节对齐、
并发/取消/队列上限/shutdown、两种光栅 adapter，以及 CLI headless 回归。

## 安全边界

- JS bundle 是随包分发的受信任代码，MathJax/Mermaid 源码是不可信数据；
- SVG 清洗是嵌入兼容层，不是安全白名单；宿主渲染第三方 SVG 前仍需自己的策略；
- 进程运行时通过 `RLIMIT_AS`/`RLIMIT_CPU` 限制子进程；线程运行时用 QuickJS 堆上限和
  中断处理器限制；两者都不提供网络/文件系统隔离；
- 库不读环境变量、不读配置文件、不写用户目录；路径与资源全部由宿主注入。

## 许可与第三方

见 [`THIRD_PARTY.md`](THIRD_PARTY.md)。核心库为 MIT；QuickJS-ng (MIT)、MathJax
(Apache-2.0)、Mermaid (MIT) 随分发包附带各自许可证文本。
