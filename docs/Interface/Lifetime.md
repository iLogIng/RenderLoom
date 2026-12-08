# 生命周期与线程

> 适用于 `Renderer`、`RuntimeEnv`、`SvgRasterizer`
> 相关：[`Renderer.md`](./Renderer.md)、[`Runtime.md`](./Runtime.md)

## 所有权

| 对象 | 创建者 | 所有者 | 释放 |
|---|---|---|---|
| `RuntimeEnv` | 宿主调用 `createThreadRuntime` / `createProcessRuntime` | 移交给 `Renderer` | `Renderer::shutdown` 与析构 |
| `Renderer` | 宿主调用 `createRenderer` | 宿主 | 宿主析构或 `shutdown` |
| `SvgRasterizer` | 后处理 worker 调用 `rasterizerFactory` | 该 worker | worker 退出 |
| 任务槽位 | `Renderer::submit` | `Renderer` | 结果投递后自动释放 |

`createRenderer` 取得两个 runtime 的所有权；宿主之后不应再使用它们。

## 线程

- `RuntimeEnv` 的 lane 线程归运行时所有；一个 lane 同时只执行一个任务。
- `Renderer` 额外拥有：
  - 一个后处理池（默认 worker 数 = 两个 runtime 的 lanes 之和）；
  - 一个 completion 线程，串行投递宿主的回调；
  - 每个 runtime 的 lane 线程。
- QuickJS 对象不跨线程；进程运行时只通过管道通信。
- 回调线程：**completion 线程**，不是提交线程，也不是 runtime lane 线程。

## 调用约束

| 操作 | 线程安全 | 可从回调调用 | 备注 |
|---|---|---|---|
| `submit` | 是 | 是 | 队列满返回无效句柄 |
| `cancel` | 是 | 是 | 完成后返回 false |
| `cancelAll` | 是 | 是 | |
| `stats` | 是 | 是 | 计数器可能落后于刚投递的回调 |
| `renderSync` | 是 | **否** | 会等待 completion 回调，死锁 |
| `shutdown` | 是 | **否** | 需要 join completion 线程 |
| `~Renderer` | — | 否 | 内部调用 `shutdown`，阻塞 |

## 关闭顺序

```
Renderer::shutdown
  -> 拒绝新提交
  -> mathRuntime->shutdown()      // 取消并 join 两个运行时
  -> mermaidRuntime->shutdown()
  -> PostPipeline::shutdown()     // 冲刷排队的后处理任务并 join worker
  -> 停止 completion 线程         // 投递已完成但未送出的结果
  -> 释放残留任务槽位
```

- 关闭期间未完成的任务以 `shutdown` 错误投递；取消中的任务可能报告 `cancelled`。
- `shutdown` 返回后不再有回调；之后析构是空操作。
- 重复调用 `shutdown` 会等待第一次完成后返回。
