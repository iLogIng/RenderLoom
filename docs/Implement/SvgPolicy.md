# SvgPolicy

> `src/core/SvgDocument.{hpp,cpp}`
> 私有依赖：`third_party/pugixml` 1.14（MIT）

## 职责

把 renderer 产出的 SVG 解析为 DOM，执行策略，再序列化为紧凑 SVG。它服务于
MathJax/Mermaid 的输出，不是通用 SVG 安全清洗器。

处理顺序：

```text
input size / DOCTYPE/ENTITY
  -> pugixml load_buffer
  -> depth/node/attribute limits
  -> root size / viewBox
  -> element/attribute/URL/style policy
  -> 8-digit hex + currentColor
  -> compact serialization
```

## 解析

- `pugi::parse_default | pugi::parse_ws_pcdata`；
- 不解析 comments/PI/declaration，因此自然丢弃；
- `PUGIXML_NO_EXCEPTIONS`；
- 失败返回 `svg_parse_failed`，message 只包含 offset/description；
- 预拒绝 DOCTYPE/ENTITY，避免外部实体。

## 策略

| 输入 | 行为 |
|---|---|
| `script`、`foreignObject`、未知元素 | 删除子树，继续兄弟 |
| `on*`、未知属性 | 删除属性 |
| `href`/`xlink:href` | 只允许 `#fragment` |
| `data:` / 外部 URL | 删除 URL 属性 |
| `style` 属性非白名单声明 / `url()` | 删除声明 |
| `<style>` 元素 | 不保留；当前策略只处理 `style` 属性 |
| comments/PI | 丢弃 |

`droppedElements` 统计被删子树中的所有元素；`droppedAttributes` 统计属性删除；
`droppedUrls` 统计 URL/策略值拒绝。计数只在内存中使用，宿主最多看到一行聚合日志。

## 错误与日志

- 解析、根、尺寸、结构限制失败 -> `svg_parse_failed`；
- 输入超过 `maxOutputBytes` -> `result_too_large`；
- 策略删除不失败；
- 聚合日志在 completion 线程输出，不包含内容。

## 边界

- `SvgRasterizer` 直接调用不经过本层；
- 不是完整 SVG 白名单；
- 不处理字体文件、网络或位图解码安全；
- 输出字节因 DOM 序列化会变化，golden 需要显式更新。
