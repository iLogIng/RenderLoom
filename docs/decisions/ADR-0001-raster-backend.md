# ADR-0001：是否收敛为 LunaSVG 单一光栅后端

- Status: Deferred（thread-only 收尾后再决策）
- Date: 2026-12-11
- Related: [`../ROADMAP.md`](../ROADMAP.md)、[`../STATUS.md`](../STATUS.md)、[`../Interface/Raster.md`](../Interface/Raster.md)、[`../Implement/LunaSvgRaster.md`](../Implement/LunaSvgRaster.md)、[`../Implement/QtSvgRaster.md`](../Implement/QtSvgRaster.md)

> 本文只记录待决策问题、选项与评估标准，不代表已采用某个方案。
> 结论必须等 thread-only（T1/T2）稳定后再做。

## 1. 要决定什么

当前仓库提供两个 `SvgRasterizer`：

- `raster-lunasvg`：纯 C++，无 Qt；TTF/OTF 可注册，不支持 TTC；
- `raster-qtsvg`：Qt6 Gui/Svg；系统字体回退更好，文本密集图更快。

待决策：

1. 是否只保留 LunaSVG，删除 QtSvg adapter 及其测试/依赖；
2. 如果只保留 LunaSVG，是否在 util/tools 中维护一个简单的 **TTC 字体提取器**，
   把 `.ttc` 中的单个 face 转成 LunaSVG 可注册的 TTF/OTF；
3. 如果保留单一后端，`SvgRasterizer` 抽象与工厂是否保留（宿主注入/测试 seam），
   还是直接绑定 LunaSVG。

## 2. 为什么现在不做

thread-only 重构还没收尾：

- T1 刚删除 process runtime；
- T2 还要收敛 JSON bridge/协议命名；
- 光栅后端决策会改变 CMake、CLI、测试矩阵与文档，和 T1/T2 混在一起会难以定位回归；
- 需要先用 thread-only 版本收集真实使用与性能数据。

## 3. 选项

### A. 保留两个后端（现状）

- 保持 `raster-lunasvg` 与 `raster-qtsvg`；
- 宿主按依赖/性能选择；
- 不增加 TTC 提取器；
- 代价是双后端维护、双套字体/性能测试。

### B. LunaSVG-only + TTC 提取器

- 删除 `raster-qtsvg`；
- 只保留 LunaSVG；
- 在 `tools/` 或 `util/` 中提供 TTC → 单 face TTF/OTF 提取器；
- 代价：QtSvg 的字体回退/文本性能不再可用；TTC 提取器需要正确性、
  许可证与维护投入。

### C. LunaSVG-only，不提供 TTC 提取器

- 删除 QtSvg；
- 明确要求宿主提供 TTF/OTF；`.ttc` 由宿主自行转换；
- 最小依赖，但 CJK 字体接入更麻烦。

### D. 保留两个后端，但增加 TTC 提取器

- 不删除 QtSvg；
- 为 LunaSVG 用户提供 TTC 转换工具；
- 工具是宿主辅助，不是核心 API。

## 4. 评估标准

| 标准 | 说明 |
|---|---|
| 真实使用 | 是否有宿主实际使用 `raster-qtsvg`，还是只用 QTextDocument/QSvgRenderer |
| 文本质量/性能 | Mermaid 文本、CJK、字体回退；QtSvg 热态约 19ms vs LunaSVG 约 265ms（历史测量） |
| 依赖与平台 | Qt 依赖、Android、无 Qt 桌面、打包体积 |
| 字体接入 | TTC 是否是主要 CJK 字体格式；TTF/OTF 是否足够 |
| 维护成本 | 双 adapter、双测试、双字体环境 vs 一个 TTC 解析器 |
| 安全边界 | 两个原生 SVG/font 解析器 vs 一个；二者都不是沙箱 |
| API 简洁性 | 单一实现是否意味着移除 `SvgRasterizer`；宿主注入是否仍有价值 |
| 许可证 | Qt LGPL 动态链接、字体许可证、提取字体再分发 |

## 5. 当前证据

- QtSvg adapter 是可选组件，依赖 Qt6 Gui/Svg；
- Qt 控件消费者主要用 `QTextDocument` + `QSvgRenderer` 嵌入 SVG，
  不一定使用 RenderLoom 的 raster adapter；
- LunaSVG 不读取系统字体配置；TTF/OTF 可注册，TTC 注册返回 false；
- 当前 Linux 上可用的 TTF 中文字体是 `DroidSansFallbackFull.ttf`；
  Noto CJK 主要提供 `.ttc`；
- 历史测量：QtSvg 对文本密集 Mermaid 明显快于 LunaSVG，但数学公式
  （纯 path）差异较小。

## 6. 暂定分析（非决定）

倾向于：

- **不要为了“单一后端”立即删除 QtSvg**；先确认它是否有真实消费者。
  如果 Qt 控件完全走 QTextDocument/QSvgRenderer，QtSvg raster adapter 只是
  CLI/测试用途，删除的收益才成立。
- 如果最终选择 LunaSVG-only，**TTC 提取器应放在 `tools/` 或宿主侧 util**，
  不进入 `renderloom::core`，也不承诺成为长期公共 API。
- TTC 提取器不能假设“复制字节”即可：需要解析 TTC header、face 的 table
  directory、重建 sfnt 偏移/校验和，并处理共享表、CFF/OTF、可变字体等边界。
  因此“简单”需要先做技术 spike，不能先承诺。
- 字体提取涉及字体许可证；工具只做格式转换，提取字体的分发由宿主负责。
- 即使只保留 LunaSVG，`SvgRasterizer` 仍可作为宿主注入/测试 seam；
  是否移除接口是第二个问题，不与后端删除捆绑。

## 7. 决策触发条件

满足以下条件后再决策：

1. thread-only T1/T2 完成，构建/测试稳定；
2. Qt 控件或其他真实宿主确认是否使用 `raster-qtsvg`；
3. 收集 QtSvg vs LunaSVG 的文本/CJK/性能数据；
4. 完成 TTC 提取 spike（若考虑 LunaSVG-only）；
5. 评估字体许可证与打包影响。

## 8. 待确认问题

- “util”是指 `tools/` 下的独立工具，还是库内的内部 util？
- TTC 提取器是否只支持 TTC v1/v2 的 TrueType/OTF 单 face？
- 可变字体（VF）TTC 是否需要支持？
- 提取后的字体是否允许随应用分发，还是只作为宿主本地资源？
- 如果只保留 LunaSVG，`raster-qtsvg` 的 CMake/CLI/测试/文档删除是否单独提交？

## 9. 不在本 ADR 中决定

- `SvgRasterizer` 接口是否删除；
- Qt 控件是否使用 RenderLoom raster；
- R2 SVG 白名单；
- 任何字体文件进入仓库或发布包。
