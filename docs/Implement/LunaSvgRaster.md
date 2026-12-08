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

- LunaSVG 不读取桌面字体配置；默认依赖内部字体发现/LunaSVG 自带支持；
- 需要确定性输出时，宿主调用：

```cpp
renderloom::addLunaSvgFontFromFile("DejaVu Sans", false, false, "/path/DejaVuSans.ttf");
```

- 字体缺失时文本可能为空或回退，形状与颜色不受影响。

## 性能与限制

- 数学公式（纯 path）≈ 1 ms；
- Mermaid 文本密集图 ≈ 265 ms（1360×370 @2x），明显慢于 QtSvg；
- 适合无 Qt 的宿主/移动端，或作为备用路径；
- 线程安全：每个后处理 worker 一个实例，实例不共享状态。
