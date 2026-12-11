# third_party

本目录记录第三方依赖的来源、固定版本与封装方式。

## 库内第三方

| 目录/组件 | 版本 | 来源 | 说明 |
|---|---|---|---|
| `quickjs-ng/` | v0.18.0 (`d7215b0`) | `tools/fetch-deps.sh` 克隆，不提交 | 仅 `renderloom::runtime-thread` 链接 |
| `nlohmann/json.hpp` | 3.11.3 | 单头文件 vendor | 只在 `src/` 实现中使用 |
| `stb/stb_image_write.h` | v1.19 | 单头文件 vendor | 只在 CLI 中使用 |

## 系统/包管理器依赖

| 组件 | 版本 | 查找方式 |
|---|---|---|
| LunaSVG | ≥ 3.5 | `find_package(lunasvg CONFIG)` |
| Qt6 Gui + Svg | 6.11.2 | `find_package(Qt6 COMPONENTS Gui Svg)` |

## JS 依赖

MathJax / Mermaid / esbuild 由 `js/package.json` + `js/package-lock.json` 固定，
`tools/build-renderers.sh` 安装并打包到 `js/dist`。Node 只用于构建，运行时不需要。

## 规则

- 任何第三方头文件不得进入 `include/renderloom` 的公开接口；
- 同一库只有一个来源，避免 ABI/版本冲突；
- 更新版本需要单独提交，说明原因并重跑 `ctest --preset dev`。

- `pugixml/`：固定版本 1.14；MIT；仅由 `renderloom_core` 私有编译。
