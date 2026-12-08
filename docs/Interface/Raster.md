# Raster

> `include/renderloom/Raster.hpp`
> `include/renderloom/LunaSvgRaster.hpp`、`include/renderloom/QtSvgRaster.hpp`
> `namespace renderloom`

## 结构

```cpp
class SvgRasterizer {
public:
    virtual ~SvgRasterizer();
    virtual std::string_view name() const = 0;
    virtual bool rasterize(std::string_view svg,
                           double intrinsicWidth,
                           double intrinsicHeight,
                           const RasterOptions& options,
                           Bitmap* bitmap,
                           RenderError* error) = 0;
};

std::unique_ptr<SvgRasterizer> createLunaSvgRasterizer();
std::unique_ptr<SvgRasterizer> createQtSvgRasterizer();
```

## 契约

- 输入是**已经规范化**的 SVG：`width`/`height` 为 CSS 像素，`viewBox` 存在，
  `currentColor` 与 8 位十六进制颜色已展开；adapter 不再执行 JS。
- `intrinsicWidth`/`intrinsicHeight` 与 SVG 根尺寸一致；adapter 可据此推导目标像素。
- `RasterOptions`：`scale`（1.0 = 原始像素）、显式 `width`/`height`、背景色。
- 输出 `Bitmap` 为非预乘 RGBA8，`stride` 为每行字节数，允许行尾填充。
- 失败返回 false 并填写 `error`，错误码使用 `raster_failed`。
- rasterizer 不要求线程安全：`Renderer` 为每个后处理 worker 创建一个实例。

## 工厂与装配

`RendererConfig::rasterizerFactory` 为空时：
- 纯 SVG 请求正常；
- `request.raster.enabled = true` 的请求返回 `raster_unavailable`。

宿主/CLI 负责选择后端并注入工厂，例如：

```cpp
config.rasterizerFactory = [] {
    return renderloom::createLunaSvgRasterizer();
};
```

## 后端要点

- LunaSVG：纯 C++，动态库；文本依赖字体注册（`addLunaSvgFontFromFile`）或系统发现；
  同一 SVG 的文本渲染结果可能随字体环境变化。
- QtSvg：需要宿主已有 `QGuiApplication`；文本走 Qt 字体栈；Mermaid 文本密集图更快。
- 两者对规范化后的 SVG 输出尺寸/颜色一致；差异集中在文本字体与排版。
