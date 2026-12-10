# MathJaxRenderer

> `js/src/mathjax-core.mjs`、`js/src/mathjax-renderer.mjs`、`js/src/entry-*.mjs`

## 输入与输出

- 输入：TeX 源码字符串 + `display` 布尔值 + 可选的顶层换行容错开关；
- 输出：MathJax 3.2.2 SVG（`liteAdaptor`，无 DOM）；
- 依赖：`mathjax-full@3.2.2`，构建时由 esbuild 打包，运行时只执行 bundle。

## 实现

```js
const adaptor = liteAdaptor();
RegisterHTMLHandler(adaptor);
const tex = new TeX({ packages: AllPackages });
const svg = new SVG({ fontCache: 'local' });
const document = mathjax.document('', { InputJax: tex, OutputJax: svg });

renderMath(source, display, options) ->
  adaptor.innerHTML(document.convert(preparedSource, {...}))
```

- `fontCache: 'local'`：字形 path 进入每个 SVG 的 `<defs>`，输出自包含；
- 尺寸单位是 `ex`，由 C++ 规范化层换算成 CSS 像素；
- 所有字形使用 `currentColor`，由规范化层按请求主题替换。

## 顶层换行

MathJax 只把 `\\`/`\newline` 当作 array 环境中的行结束；在顶层它们只会生成
一个 mspace，SVG 输出不会换行。`RenderRequest::wrapTopLevelLineBreaks = true` 时，
renderer 会在满足以下条件时包裹源码：

- `display == true`；
- 没有顶层 `\begin{...}`；
- 存在顶层 `\\` 或 `\newline`（不在 `\text{}`、矩阵等嵌套花括号内）；
- 顶层没有 `&` 时使用 `gathered`，有 `&` 时使用 `aligned`；
- 花括号必须平衡；
- 顶层没有 `\tag`/`\notag`/`\nonumber`（编号公式保持原样，避免环境包裹改变编号语义）。

包裹后会在末尾补一个换行，避免源码末尾的 `%` 注释吞掉 `\end{...}`。
行内公式、已有环境、嵌套环境、编号公式与不平衡输入保持原样。默认关闭；CLI 用
`--wrap-linebreaks` 开启。

## 错误处理

MathJax 对非法输入不抛异常，而是返回带 `data-mjx-error` 的 `<merror>` SVG。
渲染器检测该属性并抛出 `render_failed`，避免宿主把错误图当成成功结果缓存。

## 校验

- `source` 必须是非空字符串，UTF-8 字节数不超过 256 KiB；
- `display` 必须是布尔值（缺省 true）；
- bundle 侧与门面侧做同样的校验，worker 不信任宿主。

## 性能

- 冷启动 ≈ 0.10–0.12 s（bundle 求值 + 首次渲染）；
- 热渲染（同一 context）≈ 6–10 ms；
- 数学字形是 path，不依赖宿主字体环境；
- `\text{}` 仍然是 `<text>`，字体由宿主提供（见 Raster 文档）。
