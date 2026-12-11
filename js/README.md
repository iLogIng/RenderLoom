# js

MathJax / Mermaid 渲染 bundle 的构建输入。Node.js 与 npm 只在构建时使用，
运行时由 QuickJS 执行 `dist/` 下的产物。

- `src/`：渲染器实现与 embed 入口；
- `build.mjs`：esbuild 打包，生成两个 embed bundle 与 `manifest.json`；
- `dist/`：构建产物（不提交）；
- `package.json` / `package-lock.json`：固定 MathJax 3.2.2、Mermaid 13.0.0-alpha.3、
  esbuild 0.25.0。

```bash
tools/build-renderers.sh
```

产物：

| 文件 | 用途 |
|---|---|
| `mathjax-embed.mjs` / `mermaid-embed.mjs` | 线程运行时（无 qjs:std） |
| `manifest.json` | 版本、SHA-256、字节数 |
