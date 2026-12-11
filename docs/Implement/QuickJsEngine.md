# QuickJsEngine

> `src/runtime/thread/QuickJsEngine.{hpp,cpp}`

## 创建

```
JS_NewRuntime
  JS_SetRuntimeInfo("RenderLoom embedded renderer")
  JS_SetMemoryLimit(config.memoryLimitBytes)
  JS_SetMaxStackSize(config.stackSizeBytes)
  JS_SetCanBlock(false)
  JS_SetInterruptHandler(...)
  JS_SetHostPromiseRejectionTracker(...)
JS_NewContext
JS_SetContextOpaque(this)
  注入全局函数：__renderloomEmit、__renderloomLog、console.*
JS_Eval(bundle, JS_EVAL_TYPE_MODULE)
  读取 __renderloomMeta 校验 worker / protocolVersion / rendererVersion
```

- bundle 文本来自 `QuickJsEngineConfig::bundleSource`；不提供文件、网络、定时器或
  `qjs:std` 模块加载器；
- `console.*` 映射到宿主 `LogCallback`；
- 启动失败映射 `js_startup_failed`，元数据不匹配映射 `protocol_error`。

## 渲染

- 请求按内部 JSON 请求 envelope 编码；线程桥接仍复用 `WorkerProtocol` 的编解码函数；
- 调用 `globalThis.__renderloomRequest(json)`，然后驱动 `JS_ExecutePendingJob`：
  - JS 通过 `__renderloomEmit(responseJson)` 返回响应；
  - 宿主循环直到 emit、超时或中断；
  - 无待处理 job 时每次让出 1ms，避免忙等；
- 超时/取消：中断处理器置位，JS 抛出中断异常，engine 随后销毁整个 context。

## 内存与错误

- `JS_SetMemoryLimit` 触发的分配失败表现为异常/启动失败；engine 映射为
  `memory_limit`（启动阶段可能是 `js_startup_failed`）；
- 渲染器正常返回的错误（MathJax merror、Mermaid 解析失败）映射为 `render_failed`；
- 响应结构/id 不匹配映射 `protocol_error`。

## 恢复策略

中断后的 context 可能处于不一致状态，因此任何中断、超时或异常都会：
1. 标记 engine 需要重建；
2. `reset()` 释放 context/runtime；
3. 下一个任务重新创建并求值 bundle。

不复用被中断的 QuickJS 运行时，也不跨线程共享 `JSValue`。
