# MathJaxRenderer

> `js/src/mathjax-core.mjs`、`js/src/mathjax-renderer.mjs`、`js/src/entry-*.mjs`

## 输入与输出

- 输入：TeX 源码字符串 + `display` 布尔值；
- 输出：MathJax 3.2.2 SVG（`liteAdaptor`，无 DOM）；
- 依赖：`mathjax-full@3.2.2`，构建时由 esbuild 打包，运行时只执行 bundle。

## 实现

```js
const adaptor = liteAdaptor();
RegisterHTMLHandler(adaptor);
const tex = new TeX({ packages: AllPackages });
const svg = new SVG({ fontCache: 'local' });
const document = mathjax.document('', { InputJax: tex, OutputJax: svg });

renderMath(source, display) -> adaptor.innerHTML(document.convert(source, {...}))
```

- `fontCache: 'local'`：字形 path 进入每个 SVG 的 `<defs>`，输出自包含；
- 尺寸单位是 `ex`，由 C++ 规范化层换算成 CSS 像素；
- 所有字形使用 `currentColor`，由规范化层按请求主题替换。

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
- 字体是 path，不依赖宿主字体环境。
