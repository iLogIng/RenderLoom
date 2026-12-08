# ProcessRuntime

> `src/runtime/process/ProcessRuntime.cpp`、`ProcessEngine.{hpp,cpp}`、`src/core/WorkerProtocol.*`

## 结构

```
ProcessRuntime (RuntimeEnv)
  └─ LanePool (lanes)
       └─ ProcessEngine (每 lane 一个 qjs 子进程 + 三条管道)
```

- `createProcessRuntime` 校验 kind、lane 数、`qjsPath` 非空、worker 脚本可读；
- 平台：POSIX（`fork`/`exec`/`poll`/`waitpid`）；Windows 不提供该组件；
- `capabilities()`：`isolation=process`、`hardCancel=true`、`memoryLimit=true`。

## 子进程

- 命令：`qjs --std <workerScriptPath>`；
- 子进程 `setpgid(0, 0)`，取消时杀整个进程组；
- 资源限制：`RLIMIT_AS = memoryLimitBytes`，`RLIMIT_CPU = cpuLimitSeconds`；
- stdin/stdout 承载 NDJSON v1，stderr 只作诊断（按行转发到 `LogCallback`，单行截断）；
- 父进程管道设为非阻塞，`poll` 同时监听 stdout/stderr 与超时；
- 写管道时临时屏蔽并消费 SIGPIPE，避免子进程退出时杀死宿主。

## 生命周期

```
start (lazy) -> fork/exec -> 等待 ready（readyTimeout）
render -> 写 request -> 读 response（请求超时）
shutdown -> 写 {"type":"shutdown"}、关 stdin、等待 1s、必要时 SIGKILL
```

- 协议违规（版本、worker、能力、响应结构、id 不匹配）→ `protocol_error` 并丢弃进程；
- 超时 → `timeout`，杀进程并重置；下一次任务重新拉起；
- 子进程异常退出/管道关闭 → `runtime_crashed`，错误信息附带 stderr 尾部；
- 每次失败后 `reset()` 清理 fd/缓冲；进程数量不自动收缩（无空闲退出）。

## 与线程运行时的差异

- 崩溃隔离：子进程崩溃不影响宿主；
- 启动成本：每次重启需要 fork/exec + bundle 求值；
- 传输成本：请求/响应 JSON 编码与管道往返；
- 不提供连接复用或多请求并发：一个进程一次一个请求，并发由多个 lane 提供。
