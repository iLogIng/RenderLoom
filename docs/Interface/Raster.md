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

bool addLunaSvgFontFromFile(std::string_view family, bool bold, bool italic,
                            std::string_view path);
bool addLunaSvgFontFromData(std::string_view family, bool bold, bool italic,
                            std::string_view data);
bool addQtSvgFontFromFile(std::string_view path);
bool addQtSvgFontFromData(std::string_view data);
```

## 契约

- 输入是**已经规范化**的 SVG：`width`/`height` 为 CSS 像素，`viewBox` 存在，
  `currentColor` 与 8 位十六进制颜色已展开；adapter 不再执行 JS。
- `Renderer` 的 post-pipeline 会执行 SVG 策略；宿主直接调用 `rasterize()` 时
  不经过该策略，输入安全由宿主负责。
- `intrinsicWidth`/`intrinsicHeight` 与 SVG 根尺寸一致；adapter 可据此推导目标像素。
- `RasterOptions`：`scale`（1.0 = 原始像素）、显式 `width`/`height`、背景色。
- 输出 `Bitmap` 为非预乘 RGBA8，`stride` 为每行字节数，允许行尾填充。
- 失败返回 false 并填写 `error`，错误码使用 `raster_failed`。
- rasterizer 不要求线程安全：`Renderer` 为每个后处理 worker 创建一个实例。

## 字体

- 字体注册是**进程级**的，必须在光栅化之前完成；同一进程内所有 rasterizer
  共享已注册字体。
- LunaSVG 不读取系统字体配置。`addLunaSvgFontFromFile/Data` 的 `family` 为空时
  注册为 fallback，供缺失字形使用；非空时必须与 SVG 的 `font-family` 匹配。
- LunaSVG 接受 TTF/OTF；TTC 集合不由该 API 支持。
- QtSvg 使用 Qt 字体数据库；`addQtSvgFontFromFile/Data` 注册应用字体。
  调用者必须已有 `QGuiApplication`。
- 字体数据由库复制，调用返回后可以释放输入 buffer。
- 库不内置 CJK 字体；字体是宿主部署资源。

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

- LunaSVG：纯 C++，动态库；不读取系统字体，文本必须由宿主显式注册
  （`addLunaSvgFontFromFile/Data`）；同一 SVG 的文本渲染结果取决于已注册字体。
- QtSvg：需要宿主已有 `QGuiApplication`；文本走 Qt 字体栈；Mermaid 文本密集图更快。
- 两者对规范化后的 SVG 输出尺寸/颜色一致；差异集中在文本字体与排版。
