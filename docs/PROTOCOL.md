# 渲染 worker 线协议

- 版本：v1
- 状态：Spike 实现；NDJSON 仅服务 `runtime-process`。已确认 thread-only 后删除
  该线协议；线程内 JSON envelope 作为内部桥接保留
- 相关：[`ARCHITECTURE.md`](ARCHITECTURE.md)、[`Interface/Runtime.md`](Interface/Runtime.md)、[`../src/core/WorkerProtocol.cpp`](../src/core/WorkerProtocol.cpp)

## 1. 范围

本协议定义宿主与 JavaScript 渲染器之间的数据交换，只用于 RenderLoom 自有的
MathJax / Mermaid bundle。它是 `runtime-process` 与 bundle 之间的**内部 v1 契约**：
有文档、有版本校验，但不是公共扩展协议，也不承诺 ABI/线格式冻结。

两种执行宿主共用同一套 envelope：

- 进程运行时：NDJSON 走 qjs 子进程的 stdin/stdout；
- 线程运行时：同一份 JSON 文本通过宿主函数进入内嵌 JS，响应通过宿主回调返回。

## 2. 帧与限制

- 一行一个 UTF-8 JSON 对象，行分隔符 LF；
- JSON 字符串内部换行必须转义；
- stdout 只承载协议；stderr 只承载诊断日志；
- 请求 ID 是不透明的十进制字符串（调度层使用 `JobId`），最大 128 字节；
- 协议只承载文本，不承载路径、二进制或资源引用。

| 项 | 上限 | 执行方 |
|---|---|---|
| 请求行 | 1 MiB | 宿主拒绝发送 |
| 响应行 | 16 MiB（宿主可配置更小） | 宿主终止并返回宿主持久错误 |
| 错误消息 | 4 KiB | worker 截断 |
| stderr 单行 | 4 KiB | 宿主截断 |

## 3. 消息

```json
{"type":"ready", ...}
{"type":"request", ...}
{"type":"response", ...}
{"type":"shutdown"}
```

未知字段忽略；未知 `type` 视为协议违规；`event` 在 v1 中不定义，收到即忽略并记录日志。

### 3.1 ready

worker 完成模块加载后发送第一条消息：

```json
{
  "type": "ready",
  "protocolVersion": 1,
  "worker": "mathjax",
  "rendererVersion": "3.2.2",
  "runtimeVersion": "quickjs-ng-0.18.0",
  "capabilities": ["render"]
}
```

| 字段 | 必需 | 说明 |
|---|---|---|
| `protocolVersion` | 是 | 当前为 1 |
| `worker` | 是 | `mathjax` / `mermaid-full` |
| `rendererVersion` | 是 | MathJax / Mermaid 版本 |
| `runtimeVersion` | 是 | `quickjs-ng-<version>` |
| `capabilities` | 是 | v1 渲染器为 `["render"]` |

宿主校验：

- `protocolVersion == 1`；
- `worker` 与配置的种类一致；
- `capabilities` 包含 `render`；
- 启动超时（默认 5s）内未收到 ready 则终止执行宿主；
- 不匹配时返回 `protocol_error`，不做静默降级。

### 3.2 request

```json
{"type":"request","id":"42","op":"render","params":{"source":"x^2","display":true}}
```

| 字段 | 必需 | 说明 |
|---|---|---|
| `id` | 是 | 宿主回显用的请求 ID |
| `op` | 是 | v1 只有 `render` |
| `params` | 是 | 按 kind 定义 |

MathJax 参数：

| 字段 | 类型 | 必需 | 说明 |
|---|---|---|---|
| `source` | string | 是 | TeX 源码 |
| `display` | boolean | 否 | 独立公式/行内公式，默认 true |
| `wrapTopLevelLineBreaks` | boolean | 否 | display 模式下把顶层 `\\`/`\newline` 包进多行环境；默认 false。仅当为 true 时发送 |

Mermaid 参数：

| 字段 | 类型 | 必需 | 说明 |
|---|---|---|---|
| `source` | string | 是 | 图源码 |
| `theme` | string | 否 | `default`/`dark`/`forest`/`neutral`/`base` |
| `themeVariables` | object | 否 | 允许的变量见下 |

允许的 Mermaid 主题变量（其余变量被拒绝，不静默忽略）：

`primaryColor`、`lineColor`、`textColor`、`mainBkg`、`nodeBorder`、`nodeTextColor`、
`arrowheadColor`、`edgeLabelBackground`。

### 3.3 response

成功：

```json
{"type":"response","id":"42","ok":true,"result":{"svg":"<svg ...>"},"elapsedMs":7}
```

失败：

```json
{"type":"response","id":"42","ok":false,
 "error":{"code":"render_failed","message":"...","retryable":false},"elapsedMs":3}
```

规则：

- `ok` 必须是布尔值；成功必须带 `result.svg`，失败必须带 `error`；
- 成功与失败字段不得混用；
- `id` 必须与请求一致；
- `elapsedMs` 为 worker 内非负毫秒，可省略。

### 3.4 shutdown

```json
{"type":"shutdown"}
```

宿主发送后关闭 stdin；worker 尽快退出；宿主等待 1s 后强制终止。

## 4. 错误码

| 线协议 code | 含义 | 映射到 `RenderErrorCode` |
|---|---|---|
| `invalid_json` | 请求不是合法 JSON | `invalid_request` |
| `invalid_request` | 缺字段/类型错误/未知主题 | `invalid_request` |
| `unsupported_op` | 不支持的 `op` | `invalid_request` |
| `unsupported_renderer` | bundle 种类错误 | `protocol_error` |
| `source_too_large` | 源码超过 worker 上限 | `source_too_large` |
| `result_too_large` | SVG 超过响应上限 | `result_too_large` |
| `render_failed` | MathJax/Mermaid 渲染失败 | `render_failed` |
| `internal` | 未分类内部错误 | `internal` |

宿主侧错误不写入 worker stdout，由运行时/门面产生：
`timeout`、`cancelled`、`shutdown`、`memory_limit`、`runtime_crashed`、
`protocol_error`、`js_startup_failed`、`raster_failed`、`raster_unavailable`。

## 5. 时序与恢复

```
start host
  -> 等待 ready（≤ readyTimeout）
  -> 发送 request
  -> 等待 response（≤ 请求超时）
  -> 空闲，等待下一个 request
  -> shutdown
```

- 每个执行宿主同一时间只处理一个请求；
- 超时、取消、崩溃、协议违规都会丢弃执行宿主；下一个请求重新启动；
- 请求 ID 由运行时内部生成，与宿主的 `JobHandle` 无关（handle 只在门面层可见）；
- 不在协议内取消（v1 不定义 `cancel` 消息）；取消通过终止进程或销毁 context 实现；
- 协议只允许串行请求，并发由多个 lane 提供。

## 6. 内嵌运行时桥

线程运行时把同一份 envelope 文本交给 bundle：

| 全局名 | 方向 | 说明 |
|---|---|---|
| `__renderloomEmit(json)` | JS → 宿主 | 宿主注入；每个请求调用一次，参数是 response 对象 |
| `__renderloomRequest(line)` | 宿主 → JS | bundle 注入；参数是一行 request JSON |
| `__renderloomMeta` | JS → 宿主 | 启动后读取，内容与 ready 消息一致（JSON 字符串） |
| `__renderloomLog(text)` | JS → 宿主 | 可选诊断；宿主可忽略 |

- 请求是异步处理的：宿主调用 `__renderloomRequest` 后必须驱动 JS 任务队列；
- 宿主用 interrupt handler 实现超时/取消；中断后整个 context 被销毁；
- 没有文件、网络、定时器、`qjs:std` 或 DOM 暴露给 bundle。

## 7. 版本与兼容

- `protocolVersion` 变化：新增/删除必需字段、改变语义、改变 `ok`/`error` 结构时递增；
- v1 内只允许新增可选字段与可选能力；
- `rendererVersion` 变化必须使宿主缓存失效；
- bundle 的 SHA-256 记录在 `js/dist/manifest.json`，由打包/宿主校验；
- 协议不是公共稳定性承诺。

## 8. 安全性

- 只运行随包分发的受信任 bundle；
- `source`、`theme`、`themeVariables` 是不可信数据，worker 侧做类型、枚举与长度校验；
- 协议不提供路径、命令、环境变量、网络或任意脚本执行；
- 协议层不替代 SVG 清洗、资源限制或子进程沙箱。
