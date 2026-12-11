# 渲染性能方向：冷启动与热路径

- 状态：方向记录，未实现
- 日期：2026-12-11
- 范围：单次首次渲染的启动成本、持续渲染的热路径、诊断与后续优化
- 相关：[`spike-report.md`](spike-report.md)、[`ROADMAP.md`](ROADMAP.md)、[`STATUS.md`](STATUS.md)、[`Implement/ThreadRuntime.md`](Implement/ThreadRuntime.md)

## 1. 现象

单次 Mermaid 渲染出现：

```json
{"timingMs":{"post":24.3,"queue":0.03,"render":2.0,"total":263.7}}
```

`render` 只有 2 ms，但 `total` 为 263.7 ms。用户看到的是“渲染 263 ms”，
实际主要成本是**首次 QuickJS 启动与 Mermaid bundle 求值**。

## 2. 时间拆解

当前 `Timing` 字段：

```text
queueMs + renderMs + postProcessMs + 未单独统计的 startup
```

同一进程连续提交两个相同 Mermaid 请求：

| 请求 | total | queue | render | post | 推算 startup |
|---|---:|---:|---:|---:|---:|
| 第 1 个 | 302.35 ms | 0.04 ms | 2 ms | 25.08 ms | **≈275.2 ms** |
| 第 2 个 | 305.98 ms | 277.13 ms | 1 ms | 27.58 ms | **≈0.3 ms** |

第 2 个请求的总时长主要被 queue 占用；减去 queue 后：

```text
热路径 service ≈ 1 ms render + 27.6 ms post ≈ 28.6 ms
```

因此：

- 263.7 ms 的例子中，startup ≈ 237 ms；
- 不同运行 237–275 ms 的差异来自系统负载和文件缓存；
- `--wrap-linebreaks` 对 Mermaid 无效，不是原因；
- PNG 后处理约 24 ms，也不是主因。

## 3. 启动发生在哪里

`LanePool::laneMain()` 在 lane 第一次取到任务时才启动 engine：

```cpp
if (!started) {
    engine->start(config_.readyTimeout, &startError);
    started = true;
}
```

`QuickJsEngine::start()` 包含：

1. 创建 `JSRuntime` / `JSContext`；
2. `JS_Eval` 约 2.18 MB 的 `mermaid-embed.mjs`；
3. 驱动 pending jobs；
4. 校验 bundle metadata。

这段位于 `queueMs` 记录之后、`renderMs` 开始之前，因此：

```text
total 包含 startup
queueMs 只表示排队
renderMs 只表示 bundle 已启动后的 JS 渲染
```

这是当前计时模型的结构性缺口。

## 4. 短期方向

### 4.1 复用 Renderer，而不是每次新建

单次 CLI 进程每次都要支付：

```text
240–280 ms startup + render + post
```

UI、批处理、服务端应复用同一个 `Renderer`：

- 第一次请求预热；
- 后续请求走热路径，约 29 ms service；
- CLI 的 `batch` / `bench` 已在同一进程内复用。

短期目标不是让单次 CLI 立刻变快，而是明确：

```text
冷启动是可摊销成本，不是每次渲染成本。
```

### 4.2 启动阶段预热

应用可在进入首帧前创建 Renderer，并提交一个轻量预热请求：

```text
createRenderer()
  -> submit(warmup request)
  -> 等待完成
  -> 再接受用户请求
```

注意：

- 不把预热放进库核心的全局初始化；
- 不引入全局注册表；
- 预热策略由宿主决定；
- 如果未来提供 `warmup()`，需要先定义是否启动所有 lane、是否计费、取消语义。

### 4.3 增加 `startupMs` 诊断

建议先在内部/日志中记录：

```text
startupMs
```

来源：

- `LanePool` 记录 `engine->start()` 前后时间；
- 或 `RuntimeResult` 增加内部 startup 字段；
- 汇总到 `RenderResult` 的 timing 之前，先确认是否要公开。

短期可以先在 `--verbose` 或 `--json` 的可选字段中输出，避免公开 API 立刻变化。

### 4.4 不需要 PNG 时不要请求 PNG

`--raster lunasvg --png` 会带来约 24 ms 后处理。只需要 SVG 时不要启用 raster，
可显著缩短热路径。

### 4.5 冷启动测量纳入基准

每次 bundle/QuickJS/Mermaid 升级，记录：

```text
startupMs
firstRenderTotal
warmServiceP50
peakRSS
```

而不是只看吞吐。

## 5. 中期方向

### 5.1 QuickJS 预编译字节码

当前每次冷启动都要解析 2.18 MB JS。可评估：

- `qjsc` 或 QuickJS-ng 的 bytecode 输出；
- bytecode 与 QuickJS-ng 版本绑定；
- 与 bundle SHA-256、manifest 一同分发；
- Android 交叉生成；
- 版本不匹配时回退到源码 bundle。

目标：降低冷启动，不改变渲染语义。

### 5.2 Mermaid bundle 拆分

当前 Mermaid embed 约 2.18 MB，所有图类型共享一个 bundle。

可评估：

- 核心 + 图类型 plugin 分包；
- 首次使用某图类型时加载对应 plugin；
- 不破坏 QuickJS 无 DOM 环境；
- 不为每个图类型复制 C++ 类。

风险：Mermaid 13 alpha 的模块边界可能变化；需要 bundle manifest 和测试护栏。

### 5.3 启动与首帧解耦

长期可以让宿主在后台预热 engine，同时继续 UI 启动；首个渲染请求等待预热完成。

需要先明确：

- lane 预热数量；
- 预热失败是否影响 Renderer 创建；
- shutdown/取消如何中断预热；
- 内存占用是否可接受。

### 5.4 性能门禁

在 R4 中建立可复现的冷/热基准：

```text
coldStartMs <= 目标
warmServiceP50 <= 目标
warmServiceP99 <= 目标
```

目标值应在收集更多机器数据后确定，不先写死 SLA。

## 6. 非目标与约束

- 不重新引入库内 process runtime；
- 不为启动优化改变 `RuntimeEnv` 的公开所有权语义；
- 不把 bundle 路径、文件读取或缓存目录放进库核心；
- 不在没有测量的情况下引入全局预热或后台线程；
- 不把 Mermaid 13 alpha 的模块划分当作冻结接口；
- 所有 bundle/bytecode 变化必须保留 manifest、SHA-256 与回退路径。

## 7. 建议顺序

```text
1. 复用 Renderer + 启动预热（宿主侧）
2. startupMs 诊断
3. 冷/热基准与性能门禁
4. QuickJS bytecode 评估
5. Mermaid bundle 拆分
6. 后台预热/首帧解耦
```

短期目标是让冷启动可见、可摊销；中期目标才是降低 QuickJS/bundle 启动成本本身。
