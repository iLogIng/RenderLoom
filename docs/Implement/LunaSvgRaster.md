# LunaSvgRaster

> `src/raster/LunaSvgRasterizer.cpp`、`include/renderloom/LunaSvgRaster.hpp`

## 实现

```cpp
auto document = lunasvg::Document::loadFromData(svgString);
auto rendered = document->renderToBitmap(width, height, backgroundRGBA);
rendered.convertToRGBA();
```

- 输入是规范化后的 SVG；`width`/`height` 由 `RasterOptions` 与 intrinsic size 推导，
  上限 16384；
- 背景色按 `0xRRGGBBAA` 传给 LunaSVG；
- `convertToRGBA()` 把预乘 ARGB 转成非预乘 RGBA，再拷贝到 `Bitmap`；
- 失败（解析失败/空位图）返回 `raster_failed`。

## 字体

- LunaSVG 不读取桌面字体配置；宿主必须显式注册字体；
- `family` 传空字符串时注册为 **fallback**，只用于主字体缺失的字形。这是 CJK
  文本最直接的修复方式，不改变西文字体选择：

```cpp
renderloom::addLunaSvgFontFromFile("", false, false,
                                   "/path/DroidSansFallbackFull.ttf");
```

- 如果 `family` 非空，必须与 SVG 的 `font-family` 一致；MathJax 的 `\text{}`
  使用 `serif`，因此也可以注册为 `"serif"`；
- `addLunaSvgFontFromData` 用于 Android assets 等内存来源；库复制数据并接管释放；
- 只接受 TTF/OTF。实测 `NotoSerifCJK-VF.ttc` 注册返回 false，仍是方框；
  需要 TTC 时先抽出单个 face。
- 字体缺失时文本可能为空或回退，形状与颜色不受影响；
- 未注册字体时，数学字形（path）仍正常，只有 `<text>` 文本受影响。

## 性能与限制

- 数学公式（纯 path）≈ 1 ms；
- Mermaid 文本密集图 ≈ 265 ms（1360×370 @2x），明显慢于 QtSvg；
- 适合无 Qt 的宿主/移动端，或作为备用路径；
- 线程安全：每个后处理 worker 一个实例，实例不共享状态。
