# ThreadRuntime

> `src/runtime/thread/ThreadRuntime.cpp`、`src/runtime/LanePool.cpp`

## 结构

```
ThreadRuntime (RuntimeEnv)
  └─ LanePool (lanes)
       └─ QuickJsEngine (每 lane 一个 JSRuntime/JSContext)
```

- `createThreadRuntime` 校验 kind、lane 数、队列上限与 `embeddedBundle` 非空；
- 构造时创建并启动 `LanePool`，engine 在 lane 首次取到任务时懒创建；
- `embeddedBundle` 在构造时移入一个只读 `shared_ptr`，所有 lane 共享，不按 lane 复制；
- `submit` 检查 `request.kind == config.kind` 后交给 LanePool；LanePool 拥有任务副本，
  runtime 完成后 Renderer 将同一 request move 给 PostPipeline；
- `cancel`/`cancelAll`/`shutdown` 直接转发；`capabilities()` 报告
  `isolation=thread`、`hardCancel=false`、`memoryLimit=true`。

## LanePool

- 固定 lane 线程，每个 lane 一个 `JsEngine` 实例；
- 队列有界（`maxQueue`），满时 `submit` 返回 false；
- 排队任务取消：从队列移除并立即完成 `cancelled`；
- 执行中取消：设置原子取消标志并调用 `engine->interrupt()`；
- 完成回调在 lane 线程上同步调用，`RuntimeResult` 带上 `queueMs`/`renderMs`；
- 引擎启动失败按 `js_startup_failed`（或 start 返回的具体错误）投递；
- 超时/崩溃/内存上限后调用 `engine->reset()`，下一个任务重建 context；
- `shutdown` 幂等：取消排队、中断运行、join 全部 lane，且保证所有已接受任务在返回前完成。

## 与其他组件的关系

- 不接触 SVG 规范化或光栅化；这些在 `PostPipeline` 中进行；
- 不读文件/资产：bundle 文本由宿主通过 `ThreadRuntimeConfig::embeddedBundle` 提供；
- 不依赖 Qt，可在 Android NDK 下编译（本轮未验证）。
