# SVG 归一化与策略

> `include/renderloom/Renderer.hpp` 中的 `RendererConfig::sanitizeSvg`
> 实现：`src/core/SvgDocument.*`
> `namespace renderloom`

## 范围

RenderLoom 接收的 SVG 是 **renderer bundle 的输出**，不是任意外部 SVG：

```text
MathJax/Mermaid source -> trusted bundle -> SVG -> normalize/policy -> optional raster
```

因此本契约定义的是“渲染器产物加固”，不是通用 SVG 安全白名单，也不是
通用 `SvgRasterizer` 的输入清洗器。

宿主直接调用 `SvgRasterizer::rasterize()` 时，输入由宿主负责；该路径不经过
本文的解析、策略或规范化。

## 默认行为

```cpp
struct RendererConfig {
    bool sanitizeSvg = true;
};
```

默认 `true`：

1. 用有界 XML 解析器解析；
2. 执行元素/属性/URL/style 策略；
3. 归一化尺寸、`currentColor`、8 位十六进制颜色；
4. 序列化为紧凑 SVG。

`sanitizeSvg = false` 只关闭第 2 步策略；解析、尺寸归一化和序列化仍然执行，
因此不保证原始字节不变。

## 归一化

- 根必须是 `<svg>`；
- `width`/`height` 换算为 CSS 像素；缺失时使用 `viewBox` 或默认尺寸；
- 缺失 `viewBox` 时补充 `width`/`height` 对应的 `0 0 w h`；
- `#RRGGBBAA` 展开为 `#RRGGBB` + `*-opacity`；
- `currentColor` 替换为请求主题前景色。

## 解析边界

- 拒绝 `<!DOCTYPE>` 与 `<!ENTITY>`；
- 输入大小、嵌套深度、元素数量、属性数量、单属性长度均有上限；
- 解析失败或超限返回 `svg_parse_failed`；
- 输入超过 `maxOutputBytes` 时返回 `result_too_large`（门面在解析前检查）。

## 策略

默认严格策略：

| 内容 | 行为 |
|---|---|
| `<script>` | 删除整个子树 |
| `foreignObject` | 删除整个子树 |
| 未知元素 | 删除整个子树，继续处理兄弟节点 |
| `on*` 事件属性 | 删除属性 |
| 未知属性 | 删除属性，保留元素 |
| `href`/`xlink:href` | 只允许 `#fragment` |
| `data:` URL | 删除 URL 属性 |
| `javascript:`/`http(s):`/`file:` URL | 删除 URL 属性 |
| `style` 属性 | 只允许排版相关声明；拒绝 `url()`、`@import`、`expression` |
| `<style>` 元素 | 不保留（当前策略只处理 `style` 属性） |
| 注释/PI | 不保留 |
| SMIL 动画元素/属性 | 删除 |

策略删除不会让整份 SVG 失败；未删除内容继续渲染。

### 输出契约

当前 Mermaid 配置与 MathJax 输出不应包含 `foreignObject` 或 `data:` URL。
测试 `test_svg_policy` 覆盖严格策略；如果未来 renderer 输出开始使用这些特性，
测试和决策必须重新评估，而不是静默接受。

## 日志

宿主配置 `LogCallback` 且发生删除时，**每次渲染最多输出一行**：

```text
svg policy: dropped 3 elements, 1 attributes, 2 unsafe URLs
```

- 在 completion 线程输出；
- 不包含元素名、属性值、SVG 内容或用户文本；
- 没有删除时不输出；
- 计数是诊断信息，不是稳定 API。

## 错误

- `svg_parse_failed`：XML 不合法、根不是 `<svg>`、DOCTYPE/ENTITY、
  超限或根尺寸无法确定；
- `result_too_large`：输入/输出超过限制；
- 策略删除：成功，不返回错误。

## 非目标

- 不是完整 SVG 安全白名单；
- 不是任意 SVG 的沙箱；
- 不保证外部引用、字体文件或位图解码安全；
- 不替代宿主对不可信输入的处理。
