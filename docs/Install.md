# 安装与外部消费

- 状态：R1 使能，当前在仓库内验证安装与最小外部 consumer
- 日期：2026-12-11
- 相关：[`../README.md`](../README.md)、[`ARCHITECTURE.md`](ARCHITECTURE.md)、[`Interface/README.md`](Interface/README.md)、[`perf-render.md`](perf-render.md)

## 1. 构建与安装

```bash
cmake --preset release
cmake --build --preset release
cmake --install build/release --prefix /path/to/renderloom
```

安装内容：

```text
include/renderloom/                 公开头
lib*/librenderloom_core.a
lib*/librenderloom_runtime_thread.a
lib*/librenderloom_raster_lunasvg.a     （可选）
lib*/librenderloom_raster_qtsvg.a       （可选）
lib*/cmake/RenderLoom/                  CMake package
share/renderloom/bundles/               js/dist（若存在）
share/doc/RenderLoom/                   LICENSE、THIRD_PARTY
bin/renderloom                           CLI（若构建）
```

库路径遵循 `GNUInstallDirs`，可能是 `lib/` 或 `lib64/`。

## 2. 外部消费

```cmake
cmake_minimum_required(VERSION 3.21)
project(MyRenderer LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)

find_package(RenderLoom CONFIG REQUIRED
    COMPONENTS core runtime-thread)

add_executable(my_renderer main.cpp)
target_link_libraries(my_renderer PRIVATE renderloom::runtime-thread)
```

可用 component：

| Component | Target | 依赖 |
|---|---|---|
| `core` | `renderloom::core` | Threads |
| `renderer` | `renderloom::renderer` | core 的 facade 别名 |
| `runtime-thread` | `renderloom::runtime-thread` | core；QuickJS 已合并 |
| `raster-lunasvg` | `renderloom::raster-lunasvg` | LunASVG |
| `raster-qtsvg` | `renderloom::raster-qtsvg` | Qt6 Gui/Svg |

未构建的可选 component 在 `find_package(... COMPONENTS ...)` 中会明确失败；
只请求 core/thread 时不会强制查找 Qt 或 LunaSVG。

## 3. QuickJS 与依赖边界

- QuickJS-ng 源码编译进 `renderloom_runtime_thread`；
- 安装不需要单独的 `qjs` 目标或 QuickJS 头；
- pugixml 编译进 `renderloom_core`；
- 公开头不包含 QuickJS、Qt、LunaSVG 或 pugixml 类型；
- `runtime-thread` 仍是静态库，QuickJS 符号已包含其中。

## 4. Bundle

库不读 bundle 路径。宿主读取安装包中的：

```text
share/renderloom/bundles/mathjax-embed.mjs
share/renderloom/bundles/mermaid-embed.mjs
share/renderloom/bundles/manifest.json
```

然后把文本填入：

```cpp
renderloom::ThreadRuntimeConfig config;
config.kind = renderloom::Kind::math;
config.embeddedBundle = readFile(".../mathjax-embed.mjs");
```

或者由宿主 qrc/资源系统嵌入。库不做文件系统发现，也不搜索环境变量。

## 5. 已验证的消费方式

仓库内已用独立 CMake 工程验证：

```text
install prefix
  -> find_package(RenderLoom CONFIG REQUIRED COMPONENTS core runtime-thread)
  -> renderloom::runtime-thread
  -> 读取安装后的 bundle
  -> createThreadRuntime ×2
  -> createRenderer
  -> renderSync
```

同时验证 `raster-lunasvg` component 可独立链接并完成 4×4 位图。

外部 `rich-text-render` 的 Qt M0/M1 验证仍由其仓库负责；本仓库只提供消费能力。

## 6. 批量 PNG 工具边界

批量 `MathJax/Mermaid -> PNG` 工具是**外部消费者**，不进入 RenderLoom 仓库。
它应使用安装后的包与 `raster-lunasvg`/`raster-qtsvg` component；库只负责：

```text
source -> runtime -> normalized SVG -> optional raster
```

## 7. 已知限制

- 目前只验证 Linux 安装与外部 consumer；
- Qt component 需要消费端自己的 Qt6 环境；
- 没有 install/export 的 Android/Windows 证据；
- 预构建 bundle 与完整分发由 R3 处理；
- 外部 Qt 控件验证不属于本仓库。
