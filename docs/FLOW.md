# FLOW：数据流、过程流与失败路径

- Status: Active（描述当前实现）
- Date: 2026-12-10
- Scope: RenderLoom 的装配、提交、执行、后处理、取消、超时、崩溃恢复与关闭顺序
- 方向：已确认 thread-only（见 `docs/ROADMAP.md` §6）；删除 process 后，本文的
  process 流程章节需同步移除，thread 流程保留
- Related: `docs/Interface/`、`docs/Implement/`、`docs/PROTOCOL.md`、`docs/ARCHITECTURE.md`、`DESIGN.md`、`docs/STATUS.md`

> 本文件是 RenderLoom 的数据与过程图表化描述。它把接口契约、后端实现、线协议与
> 调度约束串成运行顺序、数据流向、状态转换与失败路径。
>
> 本文件只放流程、状态机与对应说明，不重复字段定义或协议 schema：
> 接口语义以 `docs/Interface/` 为准，线格式以 `docs/PROTOCOL.md` 为准，
> 后端细节以 `docs/Implement/` 为准，设计取舍以 `DESIGN.md` 为准。
> 冲突时以这些文档为准，并报告冲突。

## 0. 阅读约定

- `JobHandle` 是 `{index, generation}` 弱引用；结果投递后槽位释放、generation 递增。
- “提交”指 `Renderer::submit` 返回有效句柄；“接受”指所选 `RuntimeEnv` 也接受该任务。
- 一个被接受的任务保证恰好一次完成回调；校验失败或队列拒绝不调用回调。
- “队列”分三处：runtime lane 队列、后处理队列、completion 队列；三者都有独立线程。
- 图中的“回调”都发生在 completion 线程，除非特别说明。
- `queueMs`、`renderMs`、`postProcessMs`、`totalMs` 的测量点见 §2.4。
- 本文件描述 0.1.0 当前实现；已知偏差集中在 §11。

---

## 1. 装配与启动

### 1.1 宿主显式装配

```mermaid
flowchart TD
    H["Host"] --> CFG["读取 bundle 文本 / 解析 qjs 路径与 worker 脚本"]
    CFG --> M["createThreadRuntime 或 createProcessRuntime\nkind = math"]
    CFG --> D["createThreadRuntime 或 createProcessRuntime\nkind = mermaid"]
    M --> CR["createRenderer(RendererConfig)"]
    D --> CR
    CR --> V{"两个 runtime 非空，\n且 kind 与槽位一致？"}
    V -- 否 --> ERR["返回 nullptr + errorMessage"]
    V -- 是 --> PP["创建 PostPipeline workers\n（默认 = 两个 runtime 的 lanes 之和）"]
    PP --> TH["启动 completion 线程"]
    TH --> READY["Renderer 就绪"]
    RF["可选 rasterizerFactory"] -.-> CR
```

说明：

- 两个 `RuntimeEnv` 的所有权移交给 `Renderer`，宿主之后不再使用它们。
- `rasterizerFactory` 可为空：纯 SVG 请求照常，位图请求返回 `raster_unavailable`。
- runtime 在装配阶段不启动 worker；lane 在首次取到任务时才创建执行宿主。
- `createRenderer` 只校验 runtime 数量、kind 与基本参数，不预启动 qjs 或 QuickJS。

### 1.2 线程拓扑

```mermaid
flowchart LR
    subgraph Host
        T["调用 submit / cancel / stats"]
        CB["completion 回调"]
    end

    subgraph Core["Renderer (core)"]
        JT["JobTable"]
        CQ["completion queue"]
        CT["completion 线程"]
    end

    subgraph Math["mathRuntime"]
        L1["lane 0\n(JsEngine)"]
        L2["lane ..."]
    end

    subgraph Mermaid["mermaidRuntime"]
        M1["lane 0\n(JsEngine)"]
        M2["lane ..."]
    end

    subgraph Post["PostPipeline"]
        PW0["worker 0\n+ SvgRasterizer"]
        PW1["worker ..."]
    end

    T --> JT
    T --> L1
    T --> M1
    L1 --> R2["Renderer::onRuntimeResult"]
    M1 --> R2
    R2 --> PW0
    R2 --> PW1
    PW0 --> CQ
    PW1 --> CQ
    CQ --> CT
    CT --> CB
```

线程数量：

| 线程 | 数量 | 归属 |
|---|---|---|
| runtime lane | math lanes + mermaid lanes | 两个 `RuntimeEnv` |
| 后处理 worker | `RendererConfig::postProcessWorkers`，默认 lanes 之和，范围 1–32 | `PostPipeline` |
| completion | 1 | `Renderer` |

---

## 2. 一次渲染请求的端到端流

### 2.1 正常路径

```mermaid
sequenceDiagram
    autonumber
    participant H as "Host"
    participant R as "Renderer"
    participant JT as "JobTable"
    participant ENV as "RuntimeEnv"
    participant LP as "LanePool"
    participant E as "JsEngine"
    participant POST as "PostPipeline"
    participant CQ as "completion queue"
    participant CT as "completion thread"

    H->>R: "submit(RenderRequest, callback)"
    R->>R: "validateRequest"
    alt invalid request
        R-->>H: "无效 JobHandle（不回调）"
    else valid
        R->>JT: "create(kind, request)"
        JT-->>R: "slot + handle = {index, generation}"
        R->>ENV: "submit(handle, request, completion)"
        ENV->>LP: "提交到对应 kind 的 lane 队列"
        alt 队列满或 runtime 正在关闭
            LP-->>ENV: "false"
            ENV-->>R: "false"
            R->>JT: "release(handle)：generation 递增"
            R-->>H: "无效 JobHandle（不回调）"
        else 接受
            LP-->>ENV: "true"
            ENV-->>R: "true"
            R-->>H: "有效 JobHandle"
            LP->>E: "lane 领取任务并执行 render"
            E-->>LP: "EngineResult"
            LP->>ENV: "RuntimeResult（queueMs + renderMs）"
            ENV->>R: "onRuntimeResult"
            R->>JT: "phase = postProcessing"
            R->>POST: "submit(handle, request, raw)"
            POST->>POST: "normalize SVG + 可选 raster"
            POST->>CQ: "RenderResult"
            CQ->>CT: "唤醒"
            CT->>JT: "查找并复核取消状态"
            CT->>JT: "phase = delivered；release(handle)"
            CT->>H: "callback(handle, RenderResult)"
        end
    end
```

要点：

- 回调只投递一次；`release` 在回调之前，所以回调内拿到的句柄已经失效。
- 结果顺序由 completion 线程串行化，但不等于提交顺序。
- 后处理与 runtime lane 并行：lane 可以立即领取下一个任务。

### 2.2 任务阶段状态机

```mermaid
stateDiagram-v2
    [*] --> Queued: submit 被接受
    Queued --> Rendering: lane 领取
    Queued --> Delivered: cancel（出队即完成）
    Rendering --> PostProcessing: 渲染完成（成功或错误）
    PostProcessing --> Delivered: finalize + dispatch
    PostProcessing --> Delivered: cancel 标志命中
    Delivered --> [*]: release 槽位，generation 递增
```

阶段由 `JobControl::Phase` 表示：`queued`、`rendering`、`postProcessing`、`delivered`。
错误不是独立阶段，而是附带错误码的结果；失败任务同样经过 `postProcessing` 与
`delivered`。

### 2.3 数据形状与转换

| 阶段 | 数据 | 负责者 | 说明 |
|---|---|---|---|
| 宿主输入 | `RenderRequest` | Host | 一次性快照；包含源码、主题、limits、raster 选项 |
| 提交记录 | `JobTable::Slot` | Renderer | 保存请求、completion、control、提交时刻 |
| 运行时输入 | `RenderRequest` | RuntimeEnv | 校验 kind 后进入 lane 队列 |
| 线协议 | NDJSON v1 request | 执行宿主 | MathJax 带 `display`；Mermaid 带 `theme`/`themeVariables` |
| 运行时输出 | `RuntimeResult` | RuntimeEnv | 未规范化的 SVG、错误、rendererVersion、queue/render 计时 |
| 后处理输出 | `RenderResult` | PostPipeline | 规范化 SVG、可选 Bitmap、错误、完整计时 |
| 宿主结果 | `RenderResult` | completion 线程 | 与上一步相同；取消可能在投递前改写 |

RenderLoom 没有库内缓存；相同输入是否复用由宿主决定，缓存键至少应包含库版本、
renderer 版本、kind、source、主题与 raster 参数。

### 2.4 计时点

```
t0 = JobTable::create              （submittedAt）
t1 = lane 领取                     queueMs = t1 - t0
t2 = engine 返回                   renderMs = worker 自报的 JS 耗时
t3 = finalize 完成                 postProcessMs = t3 - t_finalize_start
t4 = finalize 结束                 totalMs = t4 - t0
```

- `totalMs` 包含被 lazy 启动的 qjs/QuickJS 初始化时间，也包含后处理排队时间；
  因此 `totalMs >= queueMs + renderMs + postProcessMs`，不能假设等号成立。
- `renderMs` 对两种运行时都来自 worker 自报的 `elapsedMs`；进程运行时缺失时用宿主测量兜底。

---

## 3. 线程运行时内部流

### 3.1 执行宿主启动（首次任务或 reset 后）

```mermaid
sequenceDiagram
    autonumber
    participant LP as "lane"
    participant E as "QuickJsEngine"
    participant Q as "QuickJS-ng"
    participant B as "embed bundle"

    LP->>E: "start(readyTimeout)"
    E->>Q: "JS_NewRuntime + 内存/栈上限/中断回调"
    E->>Q: "JS_NewContext + context opaque"
    E->>Q: "注入 __renderloomEmit / __renderloomLog / console"
    E->>Q: "JS_Eval(bundle, MODULE)"
    Q->>B: "求值 MathJax/Mermaid 与 bridge"
    E->>Q: "驱动 pending jobs 直到稳定"
    E->>Q: "读取 __renderloomMeta"
    alt worker / protocolVersion / rendererVersion 不匹配
        E-->>LP: "protocol_error"
    else bundle 求值或初始化失败
        E-->>LP: "js_startup_failed"
    else 成功
        E-->>LP: "started = true"
    end
```

- `start` 失败不会缓存“不可用”；每个后续任务都会重新尝试启动。
- 启动失败的任务随后进入 `PostProcessing`，以错误结果回调。
- 中断处理器在 bundle 求值期间也生效，受 `readyTimeout` 约束。

### 3.2 单请求执行

```mermaid
sequenceDiagram
    autonumber
    participant LP as "lane"
    participant E as "QuickJsEngine"
    participant J as "renderer-js"
    participant H as "host hooks"

    LP->>E: "render(request, cancelFlag)"
    E->>E: "编码 NDJSON request（内部 requestId）"
    E->>J: "__renderloomRequest(json)"
    loop 直到 emit / 超时 / 中断
        E->>E: "JS_ExecutePendingJob"
        alt 无待处理 job
            E->>E: "让出 1ms，继续检查 deadline"
        else JS 调用 __renderloomEmit(json)
            J->>H: "__renderloomEmit(responseJson)"
            H-->>E: "保存 emitted 字符串"
        end
    end
    E->>E: "decode response；校验 id 与结构"
    E-->>LP: "EngineResult（ok / render_failed / timeout / cancelled / protocol_error）"
```

- 中断/超时后 context 可能处于不一致状态：`reset()` 销毁 runtime/context，
  下一个任务重新启动；不复用被中断的 QuickJS 状态。
- JS 内部异常映射 `render_failed`；未捕获的 Promise rejection 记录诊断，不单独成为错误码。
- 响应中的 `elapsedMs` 非零时覆盖宿主测量值。

### 3.3 取消与恢复

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Starting: 首次任务
    Starting --> Ready: bundle + meta 校验通过
    Starting --> Idle: js_startup_failed / protocol_error
    Ready --> Rendering: render()
    Rendering --> Ready: 正常结果
    Rendering --> Resetting: 取消 / 超时 / OOM / 协议错误
    Resetting --> Idle: destroyContext
    Ready --> Resetting: shutdown / reset
    Resetting --> [*]
```

| 触发 | 结果码 | 恢复 |
|---|---|---|
| 请求超时 | `timeout` | 销毁 context，下一个任务重建 |
| 取消（执行中） | `cancelled` | 销毁 context，下一个任务重建 |
| QuickJS 堆上限 | `memory_limit` 或启动期 `js_startup_failed` | 销毁 context |
| 响应结构/id 不匹配 | `protocol_error` | 销毁 context |
| 渲染器报告错误 | `render_failed` | 保留 context |
| 原生崩溃 | 无（宿主进程退出） | 无 |

---

## 4. 进程运行时内部流

### 4.1 启动与 ready 握手

```mermaid
sequenceDiagram
    autonumber
    participant LP as "lane"
    participant PE as "ProcessEngine"
    participant OS as "OS"
    participant Q as "qjs worker"

    LP->>PE: "start(readyTimeout)"
    PE->>OS: "fork + setpgid + RLIMIT_AS/CPU + exec qjs --std worker.mjs"
    OS->>Q: "子进程启动"
    PE->>Q: "通过 stdin 保持连接"
    loop 读取 stdout，直到 ready 或超时
        Q-->>PE: "{\"type\":\"ready\", ...}"
    end
    PE->>PE: "校验 protocolVersion / worker / capabilities / rendererVersion"
    alt 超时
        PE->>OS: "SIGKILL 进程组"
        PE-->>LP: "timeout"
    else 不匹配
        PE->>OS: "SIGKILL 进程组"
        PE-->>LP: "protocol_error"
    else 成功
        PE-->>LP: "started = true"
    end
```

- 管道全部 `CLOEXEC`；父进程侧 stdout/stderr 为非阻塞。
- 子进程的 `stderr` 只写日志，不参与协议；按行转发到 `LogCallback`。
- 若 `qjs` 路径、worker 脚本不可用，装配阶段就可能失败（脚本在工厂校验可读）。

### 4.2 单请求执行

```mermaid
sequenceDiagram
    autonumber
    participant LP as "lane"
    participant PE as "ProcessEngine"
    participant Q as "qjs worker"

    LP->>PE: "render(request, cancelFlag)"
    PE->>Q: "写一行 NDJSON request（临时屏蔽并消费 SIGPIPE）"
    loop poll(stdout, stderr, deadline, cancel)
        alt stdout 有完整行
            Q-->>PE: "{\"type\":\"response\", ...}"
        else deadline 到期
            PE->>Q: "SIGKILL 进程组"
            PE-->>LP: "timeout"
        else cancel 标志
            PE->>Q: "SIGKILL 进程组"
            PE-->>LP: "cancelled"
        else 子进程退出/管道关闭
            PE->>PE: "waitpid + 读取 stderr 尾部"
            PE-->>LP: "runtime_crashed"
        else stderr 可读
            PE->>PE: "按行记录诊断"
        end
    end
    PE->>PE: "decode response；校验 id"
    PE-->>LP: "EngineResult"
```

- 同一子进程一次只处理一个请求；并发由多个 lane/进程提供。
- 请求行超过 1 MiB 时宿主拒绝发送；响应超过配置上限时按协议错误/资源错误处理。
- 任何超时、取消、崩溃、协议错误之后都执行 `reset()`：杀进程组、回收、关闭 fd。
- 下一个任务重新 fork/exec，不复用损坏的 worker。

### 4.3 失败与重启

```mermaid
flowchart TD
    A["render()"] --> B{"写入成功？"}
    B -- 否 --> X["runtime_crashed\nreset()"]
    B -- 是 --> C{"读取结果"}
    C -- 行 --> D{"decode + id 匹配？"}
    D -- 否 --> Y["protocol_error\nreset()"]
    D -- 是 --> E["返回结果"]
    C -- 超时 --> F["timeout\nkill + reset"]
    C -- 取消 --> G["cancelled\nkill + reset"]
    C -- 关闭/退出 --> H["runtime_crashed\nreap + stderr 尾部 + reset"]
    C -- 读错误 --> I["internal\nreset"]
```

### 4.4 关闭

```mermaid
sequenceDiagram
    autonumber
    participant R as "Renderer"
    participant ENV as "ProcessRuntime"
    participant LP as "LanePool"
    participant PE as "ProcessEngine"
    participant Q as "qjs worker"

    R->>ENV: "shutdown()"
    ENV->>LP: "shutdown()"
    LP->>LP: "stopping = true；取走队列并回调 shutdown"
    LP->>PE: "interrupt 正在执行的 lane"
    PE->>Q: "SIGKILL 进程组"
    LP->>LP: "join 所有 lane 线程"
    LP-->>ENV: "完成"
    ENV-->>R: "完成"
    Note over PE,Q: lane 析构时 engine->shutdown()：\n写 shutdown、关 stdin、等待 1s、必要时 SIGKILL
```

---

## 5. 后处理与光栅化

### 5.1 SVG 规范化

```mermaid
flowchart TD
    A["raw SVG"] --> B{"raw SVG 为空？"}
    B -- 否 --> E["render_failed"]
    B -- 是 --> C{"大小超过 maxOutputBytes？"}
    C -- 是 --> F["result_too_large"]
    C -- 否 --> D["解析根 svg 的 width/height/viewBox"]
    D --> G["单位换算为 CSS 像素\nex/em/pt/pc/in/cm/mm/无单位"]
    G --> H["百分比或缺失 → 回退 viewBox"]
    H --> I["补齐 width/height/viewBox"]
    I --> J["#RRGGBBAA → 颜色 + opacity"]
    J --> K["currentColor → 请求前景色"]
    K --> L["移除 script / on* / javascript:"]
    L --> M["规范化 SVG"]
```

- 规范化只做尺寸、颜色与基础 active-content 处理；不是安全白名单。
- 其他内容按字节保留，不重新排版。
- 规范化失败映射 `internal`（渲染器输出不可解析属于库/渲染器约定问题）。

### 5.2 位图路径

```mermaid
flowchart TD
    A["规范化 SVG"] --> B{"request.raster.enabled？"}
    B -- 否 --> Z["返回 SVG"]
    B -- 是 --> C{"worker 有 rasterizer？"}
    C -- 否 --> E["raster_unavailable\n（SVG 仍保留）"]
    C -- 是 --> D{"再次检查取消？"}
    D -- 已取消 --> F["cancelled\n（丢弃位图）"]
    D -- 否 --> G["rasterize(intrinsic, options)"]
    G -- 失败 --> H["raster_failed\n（SVG 仍保留）"]
    G -- 成功 --> I["Bitmap + 返回"]
```

- 每个后处理 worker 在启动时创建一次 rasterizer；不跨线程共享。
- 位图失败的 `RenderResult` 仍可能带 `svg`，宿主可降级为 SVG 展示。
- 取消发生在光栅化期间时，completion 线程会在投递前丢弃位图并改写为 `cancelled`。

### 5.3 后处理失败矩阵

| 情况 | 结果码 | SVG 是否保留 |
|---|---|---|
| raw 非空、XML/根元素可解析 | 正常 | 是 |
| raw 为空 | `render_failed` | 否 |
| raw 超过输出上限 | `result_too_large` | 否 |
| 根元素/尺寸不可解析 | `internal` | 否 |
| 请求位图但未装配 rasterizer | `raster_unavailable` | 是 |
| rasterizer 解析或渲染失败 | `raster_failed` | 是 |
| 关闭过程中 | `shutdown` | 由结果决定 |

---

## 6. 取消、超时与关闭

### 6.1 取消矩阵

| 句柄/阶段 | `cancel` 返回 | 行为 | 回调结果 |
|---|---|---|---|
| 未接受/校验失败 | 不适用（无句柄） | 无任务 | 无回调 |
| 队列中 | true | 从 lane 队列移除 | `cancelled`，立即 |
| 执行中 | true | 设置取消标志；线程 interrupt / 进程杀进程组 | `cancelled` |
| 后处理中 | true | 设置取消标志；runtime 可能已返回 false | 投递前改写为 `cancelled`，丢弃位图 |
| 已投递 | false | 槽位已释放、generation 已递增 | 无 |
| 旧 generation/未知 index | false | 不匹配任何活动槽位 | 无 |

- 取消是“尽快”：执行宿主的 interrupt 不是对任意 C 代码的强制抢占。
- `cancelAll()` 遍历当前活动句柄并逐个取消；不会等待完成。
- 取消后的任务仍消耗一次完成回调，这是宿主释放资源的唯一信号。

### 6.2 超时与崩溃矩阵

| 场景 | 执行宿主 | 结果码 | 恢复动作 |
|---|---|---|---|
| 请求超过 `limits.timeout`/配置默认 | thread | `timeout` | 销毁 context |
| 请求超过 `limits.timeout`/配置默认 | process | `timeout` | 杀进程组 + reset |
| ready 超过 `readyTimeout` | thread | `js_startup_failed` | 重试启动 |
| ready 超过 `readyTimeout` | process | `timeout` | 杀进程组 + reset |
| QuickJS 堆上限 | thread | `memory_limit` | 销毁 context |
| qjs 子进程退出/管道关闭 | process | `runtime_crashed` | reap + reset |
| ready/response 协议不匹配 | 两者 | `protocol_error` | 丢弃执行宿主 |
| 线程内 QuickJS 原生崩溃 | thread | 无结果 | 宿主进程退出 |
| 后处理超过 `maxOutputBytes` | 两者 | `result_too_large` | 丢弃 SVG |

### 6.3 校验与队列拒绝

| 情况 | `submit` | 回调 | `renderSync` |
|---|---|---|---|
| 空源码/未知主题/非法 raster 参数 | 无效句柄 | 不调用 | 直接返回校验错误 |
| 源码超过 `maxSourceBytes` | 无效句柄 | 不调用 | 直接返回 `source_too_large` |
| lane 队列满 | 无效句柄 | 不调用 | `internal`（“queue full or shutting down”） |
| 正在 shutdown | 无效句柄 | 不调用 | 同上 |
| runtime kind 不匹配 | 装配期拒绝；运行期防御性拒绝 | 不调用 | — |

### 6.4 关闭顺序

```mermaid
sequenceDiagram
    autonumber
    participant H as "Host"
    participant R as "Renderer"
    participant M as "mathRuntime"
    participant D as "mermaidRuntime"
    participant P as "PostPipeline"
    participant CQ as "completion queue"
    participant CT as "completion thread"

    H->>R: "shutdown()"
    R->>R: "shuttingDown = true；拒绝新 submit"
    R->>M: "shutdown()：取消、join lanes"
    M-->>R: "所有已接受任务已产生 completion"
    R->>D: "shutdown()：取消、join lanes"
    D-->>R: "同上"
    R->>P: "shutdown()：冲刷排队任务、join workers"
    P->>CQ: "未完成任务以 shutdown 结果入队"
    R->>CQ: "停止接收，等待队列排空"
    CQ->>CT: "投递剩余结果"
    R->>CT: "join"
    R->>R: "释放残留槽位"
    R-->>H: "返回：不再有回调"
```

- `shutdown` 幂等；重复调用等待第一次完成。
- 关闭期间未完成的任务可能报告 `shutdown` 或 `cancelled`，取决于取消与管道竞争。
- 回调可能在 `shutdown` 调用线程之外（completion 线程）执行，但一定在
  `shutdown` 返回前完成。
- 禁止在回调内调用 `shutdown` 或 `renderSync`；禁止在回调内销毁 `Renderer`。

---

## 7. 生命周期与所有权时间线

```mermaid
sequenceDiagram
    autonumber
    participant H as "Host"
    participant JT as "JobTable"
    participant LP as "LanePool"
    participant POST as "PostPipeline"
    participant CB as "completion"

    H->>JT: "create slot"
    JT-->>H: "JobHandle"
    H->>LP: "入队（请求副本）"
    LP->>LP: "执行；持有取消标志"
    LP->>POST: "RuntimeResult"
    POST->>POST: "规范化 / 光栅化"
    POST->>CB: "RenderResult"
    CB->>JT: "release（generation++）"
    CB->>H: "callback(handle, result)"
```

| 对象 | 创建者 | 所有者 | 释放时机 |
|---|---|---|---|
| `RuntimeEnv` | Host 工厂 | `Renderer` | `Renderer` 析构/ shutdown |
| `Renderer` | `createRenderer` | Host | Host 释放 |
| `SvgRasterizer` | 后处理 worker | 该 worker | worker 退出 |
| `JobTable::Slot` | `submit` | `Renderer` | completion 投递前 release |
| lane 任务副本 | `LanePool::submit` | LanePool | lane 完成后销毁 |
| 后处理任务 | `PostPipeline::submit` | PostPipeline | worker finalize 后销毁 |
| `JSContext` | lane 启动 | `QuickJsEngine` | reset/shutdown |
| qjs 子进程 | lane 启动 | `ProcessEngine` | reset/shutdown |

---

## 8. 确定性与双运行时对齐

```mermaid
sequenceDiagram
    autonumber
    participant T as "test_parity"
    participant PR as "process Renderer"
    participant TR as "thread Renderer"

    loop 每个 fixture（math / mermaid）
        T->>PR: "renderSync(fixture)"
        PR-->>T: "SVG_process"
        T->>TR: "renderSync(fixture)"
        TR-->>T: "SVG_thread"
        alt SVG_process == SVG_thread
            T->>T: "计数通过"
        else
            T->>T: "记录首个差异并失败"
        end
    end
    T->>T: "要求至少 12 个 fixtures 通过"
```

- MathJax 输出确定；Mermaid 使用 `deterministicIds`、固定 seed、`cssVariables=false`。
- 两个运行时共享同一 bundle 与同一协议；差异只可能来自运行时环境或版本漂移。
- parity 测试是接口重构后的行为护栏；13/13 逐字节一致。

---

## 9. CLI 路径

```mermaid
flowchart TD
    A["renderloom <command>"] --> B["解析参数 / 环境变量 / 构建树默认路径"]
    B --> C{"--raster qtsvg？"}
    C -- 是 --> D["headless Qt：offscreen\n必要时回退 XDG 配置/缓存根"]
    C -- 否 --> E["跳过 Qt"]
    D --> F["按 kind 读取 embed 文本或 worker 路径"]
    E --> F
    F --> G["createThreadRuntime / createProcessRuntime ×2"]
    G --> H["createRenderer + 可选 rasterizerFactory"]
    H --> I{"command"}
    I -- render --> J["renderSync → SVG / PNG / JSON"]
    I -- batch --> K["提高 lane 队列上限\n逐行提交并等待全部完成"]
    I -- bench --> L["一次性提交 count 个任务\n统计墙钟、service、JS 耗时"]
    J --> M["输出"]
    K --> M
    L --> M
```

- `--file` 读取原始 TeX/Mermaid 源码，不做 Markdown 提取。
- `batch`/`bench` 会把 `maxQueue` 提高到至少 `1024`，避免一次性提交被队列拒绝。
- `--raster qtsvg` 时 CLI 在创建 renderer 前构造 `QGuiApplication`。

---

## 10. 失败路径总表

| 失败点 | 发现者 | 结果码 | 宿主可做什么 |
|---|---|---|---|
| 请求校验失败 | Renderer | `invalid_request`/`source_too_large` | 修正输入 |
| lane 队列满 | RuntimeEnv | 无效句柄 | 降低并发/稍后重试 |
| bundle/qjs 启动失败 | RuntimeEnv | `js_startup_failed` | 检查资源与版本 |
| ready 超时 | RuntimeEnv | `timeout`（process）/`js_startup_failed`（thread） | 检查启动成本 |
| 渲染语法/排版错误 | renderer-js | `render_failed` | 显示源码或错误占位 |
| 请求超时 | RuntimeEnv | `timeout` | 降低复杂度或提高上限 |
| 取消 | Renderer/RuntimeEnv | `cancelled` | 丢弃结果 |
| 关闭 | Renderer | `shutdown` | 停止使用该 renderer |
| 线程 OOM | QuickJsEngine | `memory_limit` | 降低输入/提高上限 |
| 进程崩溃 | ProcessEngine | `runtime_crashed` | 记录诊断，重试由宿主决定 |
| 协议不匹配 | 执行宿主 | `protocol_error` | 升级/回滚 bundle |
| SVG 不可解析 | PostPipeline | `internal` | 记录原始输出以便诊断 |
| 输出超限 | PostPipeline | `result_too_large` | 简化输入 |
| 位图失败 | rasterizer | `raster_failed` | 降级为 SVG |
| 无 rasterizer | PostPipeline | `raster_unavailable` | 装配 adapter 或只取 SVG |

库不会自动重试渲染请求；`retryable` 只是提示。

---

## 11. 当前实现的已知偏差

以下行为与接口文档的完整语义尚有差距，已记录在 `docs/STATUS.md`：

1. `Limits::memoryBytes` 当前没有按请求生效：内存上限来自 `RuntimeConfig`
   （执行宿主启动时固定）；请求级只应用 `timeout`、`maxSourceBytes` 与
   `maxOutputBytes`（后者只能收紧全局上限）。
2. `PostPipeline` 的输入队列当前无上限；积压由 runtime lane 数量间接限制。
3. 执行宿主没有空闲退出；qjs 子进程在 renderer 生命周期内常驻。
4. 回调抛出的异常被捕获并写日志，宿主无法感知自身回调失败。
5. 线程运行时的 QuickJS 原生崩溃无法恢复，会终止宿主。
6. 进程运行时仅 POSIX；Windows 没有执行宿主实现。

---

## 12. 不在本文件

- 字段定义与所有权契约：`docs/Interface/`；
- 线协议字段、错误码映射与字节上限：`docs/PROTOCOL.md`；
- 各后端实现细节与算法：`docs/Implement/`；
- 设计取舍与被否方案：`DESIGN.md`；
- 性能数字与测量方法：`spikes/report.md`；
- 当前进度与缺口：`docs/STATUS.md`；
- 后续计划与里程碑：`docs/ROADMAP.md`。
