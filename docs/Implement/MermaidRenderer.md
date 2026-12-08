# MermaidRenderer

> `js/src/mermaid-renderer.mjs`、`js/src/entry-*.mjs`

## 输入与输出

- 输入：Mermaid 源码 + 主题名 + 允许的主题变量；
- 输出：Mermaid 13.0.0-alpha.3 SVG（无 DOM）；
- 依赖：`mermaid@13.0.0-alpha.3`，构建时打包，运行时只执行 bundle。

## 无 DOM 渲染

Mermaid 13 的 `renderSync`/`render` 通过 stream writer 输出 SVG，不需要 DOM。
每个图种是懒加载插件：

```js
await mermaid.preload({ types: [detectedType] });
const { svg } = await mermaid.render(`renderloom-${counter}`, source);
```

- `detectType()` 失败时不预加载，由 `render()` 返回 Mermaid 自己的错误；
- 每个图种首次请求加载插件并缓存于模块 registry；
- `initialize()` 在每次渲染前应用主题，worker 内串行执行，无并发竞争。

## 可移植输出

- `output: { cssVariables: false }`：颜色写成字面值，不输出 CSS 变量或
  `color(from ...)` 相对颜色；
- `deterministicIds: true` + 固定 seed：同一输入产生相同 id，便于比较与缓存；
- `securityLevel: 'strict'`：限制交互与链接能力。

## 校验

- 主题白名单：`default`、`dark`、`forest`、`neutral`、`base`；
- 主题变量白名单 8 个（`primaryColor`、`lineColor`、`textColor`、`mainBkg`、
  `nodeBorder`、`nodeTextColor`、`arrowheadColor`、`edgeLabelBackground`）；
- 未知主题/变量返回 `invalid_request`，不静默忽略。

## 错误处理

- 检测不到图种、语法错误、插件缺失 → `render_failed`，消息来自 Mermaid；
- 空 SVG 或非 `<svg` 根 → `render_failed`。

## 性能

- 冷启动 ≈ 0.30–0.34 s（bundle 求值 + 首次插件加载）；
- 热渲染 ≈ 2–3 ms（Mermaid 内部解析缓存生效）；
- 输出含 `<text>`，位图质量依赖 rasterizer 的字体处理。
