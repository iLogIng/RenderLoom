# QtSvgRaster

> `src/raster/QtSvgRasterizer.cpp`、`include/renderloom/QtSvgRaster.hpp`

## 实现

```cpp
QSvgRenderer renderer(QByteArray(svg));
QImage image(width, height, QImage::Format_RGBA8888);
image.fill(background);
QPainter painter(&image);
renderer.render(&painter, QRectF(0, 0, width, height));
```

- 输入是规范化后的 SVG（核心已展开 8 位十六进制颜色，QtSvg 见不到 `#RRGGBBAA`）；
- 背景色支持 alpha；
- `QImage::bytesPerLine()` 作为 `Bitmap::stride`；
- 失败（`QSvgRenderer::isValid()` 为 false）返回 `raster_failed`。

## 宿主要求

- 宿主必须已有 `QGuiApplication`（字体数据库、字体引擎需要）；
- CLI 在 `--raster qtsvg` 时自动创建 headless Qt：
  - 默认 `QT_QPA_PLATFORM=offscreen`；
  - `XDG_CONFIG_HOME`/`XDG_CACHE_HOME` 不可写时回退到按 uid 的私有临时目录，
    避免 KDE platform theme 写 `~/.config/<app>rc` 失败弹出模态框；
  - 固定复用缓存目录，避免 fontconfig 每次重建（否则位图耗时从 19ms 劣化到 267ms）。

## 性能与限制

- 数学公式 ≈ 1.5 ms；
- Mermaid 文本密集图 ≈ 19 ms（热）/ 60 ms（冷）；
- 依赖 Qt 动态库（LGPL，动态链接）；
- 线程安全：每个后处理 worker 一个实例；`QImage`/`QPainter` 在非 GUI 线程使用，
  字体数据库在 `QGuiApplication` 创建后只读访问。
