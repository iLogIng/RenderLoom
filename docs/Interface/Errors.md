# Errors

> `include/renderloom/Errors.hpp`
> `namespace renderloom`

## 结构

```cpp
enum class RenderErrorCode {
    none, invalid_request, unsupported_kind, source_too_large, result_too_large,
    js_startup_failed, render_failed, timeout, cancelled, shutdown, memory_limit,
    runtime_crashed, protocol_error, raster_failed, raster_unavailable, internal,
    svg_parse_failed,
};

struct RenderError {
    RenderErrorCode code;
    std::string message;
    bool retryable;
    bool ok() const;
    explicit operator bool() const;   // true = 有错误
};
```

## 分类

| code | 来源 | 含义 | 重试 |
|---|---|---|---|
| `invalid_request` | 门面校验 / worker | 空源码、未知主题、非法参数 | 否 |
| `unsupported_kind` | 运行时 | runtime 不服务该 kind | 否 |
| `source_too_large` | 门面 / worker | 源码超过上限 | 否 |
| `result_too_large` | 门面 / worker | SVG 超过上限 | 否 |
| `js_startup_failed` | 运行时 | bundle 求值、context 创建失败 | 视环境 |
| `render_failed` | 渲染器 | MathJax/Mermaid 正常报告渲染失败（含 `<merror>`） | 否 |
| `timeout` | 运行时 | 超过请求超时 | 否 |
| `cancelled` | 门面 | 显式取消 | 否 |
| `shutdown` | 门面 | 关闭过程中被取消 | 否 |
| `memory_limit` | 线程运行时 | JS 堆上限触发 | 否 |
| `protocol_error` | 运行时 | bundle meta/响应版本、worker、能力或结构不匹配 | 否 |
| `raster_failed` | adapter | SVG 解析或位图生成失败 | 否 |
| `raster_unavailable` | 门面 | 请求位图但未装配 rasterizer | 否 |
| `svg_parse_failed` | post-pipeline | renderer 产出的 SVG 无法解析、包含 DOCTYPE/ENTITY 或超过结构限制 | 否 |
| `internal` | 任意 | 不变量破坏、非 SVG 归一化失败等 | 视情况 |

## 规则

- 不抛异常跨越接口；adapter 与运行时用返回值 + `RenderError` 报告失败。
- `retryable` 只是提示，库不会自动重试。
- `message` 面向诊断，不保证稳定；程序逻辑只依赖 `code`。
- `svg_parse_failed` 表示 renderer/bundle 输出违反约定，不是用户输入错误；
  不得把它用作“拒绝危险 SVG 内容”的结果，策略删除仍返回成功。
- 取消与关闭是独立结果：宿主可区分“用户取消”和“渲染器关闭导致的取消”。
