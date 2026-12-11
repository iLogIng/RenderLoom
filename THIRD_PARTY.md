# 第三方组件

本文件记录 RenderLoom 的第三方依赖、许可证与分发义务。它不替代各组件上游的
许可证文本；对外分发时必须附带完整文本。

## 运行时与构建输入

| 组件 | 版本 | 许可证 | 交付形式 | 义务与备注 |
|---|---|---|---|---|
| QuickJS-ng | v0.18.0 (`d7215b0`) | MIT | 源码由 `tools/fetch-deps.sh` 获取，静态链接进库与 CLI | 附 MIT 文本与版权声明 |
| MathJax (`mathjax-full`) | 3.2.2 | Apache-2.0 | 打包进 `js/dist/mathjax-worker.mjs` / `mathjax-embed.mjs` | 附 Apache-2.0 文本与 NOTICE（如有）；bundle 保留 legal comments |
| Mermaid | 13.0.0-alpha.3 | MIT | 打包进 `js/dist/mermaid-worker.mjs` / `mermaid-embed.mjs` | 附 MIT 文本与版权声明 |
| nlohmann/json | 3.11.3 | MIT | 单头文件 `third_party/nlohmann/json.hpp`（已提交） | 文件头保留 SPDX 与版权 |
| stb_image_write | v1.19 | Public Domain / MIT | 单头文件 `third_party/stb/stb_image_write.h`（已提交，仅 CLI 使用） | 保留文件头声明 |
| pugixml | 1.14 | MIT | `third_party/pugixml`（源码已提交，私有编译） | 保留 LICENSE 与版本说明 |
| LunaSVG | 3.5.0 | MIT | 系统动态库（可选 adapter） | 运行时动态链接；分发时附 MIT 文本 |
| Qt 6 (Gui, Svg) | 6.11.2 | LGPL-3.0（本项目按动态链接使用） | 系统动态库（可选 adapter） | 允许替换 Qt 库；附 LGPL 文本与 Qt 源码获取方式 |
| Node.js / npm | 构建期 | 平台各自许可 | 不随产物分发 | 仅用于生成 bundle |
| esbuild | 0.25.0 | MIT | 构建期 | 不随产物分发 |

## 构建期与运行时边界

- Node.js、npm、esbuild **不进入运行时**，`renderloom` 与库都不加载 Node；
- 运行时只执行随包分发的 JS bundle（MathJax/Mermaid）与 QuickJS 字节码/源码；
- Qt 只由可选的 `renderloom::raster-qtsvg` 组件链接，核心库不依赖 Qt；
- LunaSVG 只由可选的 `renderloom::raster-lunasvg` 组件链接；
- JS bundle 由 `js/build.mjs` 构建，Node/npm/esbuild 只在构建期使用。

## 分发清单（尚未完成）

当前仓库是 spike，不含以下分发材料：

- 各组件完整许可证文本；
- MathJax NOTICE 与第三方字体声明；
- Qt LGPL 合规材料（动态链接说明、替换方式、源码获取地址）；
- 固化的 bundle manifest 与 SBOM。

在对外分发前必须补齐；本轮不作为 spike 验收项。
