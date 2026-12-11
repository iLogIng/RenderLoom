# 内部 JSON 桥接

- 版本：v1
- 状态：thread runtime 内部使用
- 相关：[`ARCHITECTURE.md`](ARCHITECTURE.md)、[`Interface/Runtime.md`](Interface/Runtime.md)、[`../src/core/WorkerProtocol.cpp`](../src/core/WorkerProtocol.cpp)

## 1. 范围

本文件描述 C++ 线程运行时与嵌入 QuickJS context 中的 renderer bundle 之间
传递的 JSON 数据结构。

它不是进程间协议，不是 NDJSON，也不是公共扩展接口：

- 没有行分隔、stdin/stdout 管道或子进程；
- 请求由宿主直接调用 `globalThis.__renderloomRequest(jsonString)`；
- 响应由 bundle 调用 `globalThis.__renderloomEmit(jsonString)` 返回；
- 实现仍复用 `WorkerProtocol` 的请求/响应编解码函数。

## 2. 请求

```json
{
  "type": "request",
  "id": "42",
  "op": "render",
  "params": {
    "source": "x^2",
    "display": true
  }
}
```

| 字段 | 必需 | 说明 |
|---|---|---|
| `id` | 是 | 宿主回显用的不透明字符串，最大 128 字节 |
| `op` | 是 | v1 只有 `render` |
| `params` | 是 | 按 kind 定义 |

MathJax 参数：

| 字段 | 类型 | 必需 | 说明 |
|---|---|---|---|
| `source` | string | 是 | TeX 源码 |
| `display` | boolean | 否 | 独立公式/行内公式，默认 true |
| `wrapTopLevelLineBreaks` | boolean | 否 | display 模式下把顶层 `\\`/`\newline` 包进多行环境；默认 false |

Mermaid 参数：

| 字段 | 类型 | 必需 | 说明 |
|---|---|---|---|
| `source` | string | 是 | 图源码 |
| `theme` | string | 否 | `default`/`dark`/`forest`/`neutral`/`base` |
| `themeVariables` | object | 否 | 允许的变量见下 |

## 3. 响应

成功：

```json
{
  "type": "response",
  "id": "42",
  "ok": true,
  "result": { "svg": "<svg ...>" },
  "elapsedMs": 7
}
```

失败：

```json
{
  "type": "response",
  "id": "42",
  "ok": false,
  "error": {
    "code": "render_failed",
    "message": "Misplaced \\\\",
    "retryable": false
  },
  "elapsedMs": 7
}
```

- `id` 必须与请求一致；
- `error.message` 截断到 4 KiB；
- 响应结构、id 或类型不匹配映射 `protocol_error`；
- 错误码映射见 `docs/Interface/Errors.md`。

## 4. 上限

| 项 | 上限 |
|---|---|
| 请求 JSON | 1 MiB |
| 响应 JSON | 16 MiB（宿主可配置更小） |
| 错误消息 | 4 KiB |
| 请求 id | 128 字节 |

协议只承载文本；不承载路径、二进制或资源引用。

## 5. 与进程时代的关系

曾经存在的 qjs 子进程 / NDJSON 线协议已删除。线程桥接保留 JSON 结构是为了：

- 复用现有 `WorkerProtocol` 编解码与测试；
- 保持请求/响应 schema 可调试；
- 避免一次重构同时改变 bridge 与 runtime。

后续若把 bridge 改为直接 QuickJS 值传递，需要另行设计，不在当前 v1 范围内。
