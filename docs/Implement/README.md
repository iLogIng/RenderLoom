# 后端实现

- 相关：[`../Interface/README.md`](../Interface/README.md)、[`../ARCHITECTURE.md`](../ARCHITECTURE.md)

本目录只记录接口的**后端实现细节**，不重复 `docs/Interface` 中的契约。

## 模块

- [ThreadRuntime.md](./ThreadRuntime.md) —— 内嵌运行时：lane 调度与装配
- [SvgPolicy.md](./SvgPolicy.md) —— XML 解析、元素/属性/URL 策略与统计
- [QuickJsEngine.md](./QuickJsEngine.md) —— QuickJS-ng 嵌入层
- [MathJaxRenderer.md](./MathJaxRenderer.md) —— MathJax bundle 与错误处理
- [MermaidRenderer.md](./MermaidRenderer.md) —— Mermaid bundle、插件加载与确定性
- [LunaSvgRaster.md](./LunaSvgRaster.md) —— LunaSVG 位图实现
- [QtSvgRaster.md](./QtSvgRaster.md) —— QtSvg 位图实现

## 源码布局

```
src/runtime/LanePool.{hpp,cpp}          lane 调度
src/runtime/Engine.hpp                  JsEngine 内部接口
src/runtime/thread/ThreadRuntime.cpp    RuntimeEnv 实现
src/runtime/thread/QuickJsEngine.{hpp,cpp}
src/core/JsBridge.{hpp,cpp}            线程内 JSON 请求/响应编解码
src/core/SvgDocument.{hpp,cpp}          pugixml 解析、策略与序列化
src/core/PostPipeline.{hpp,cpp}         SVG 规范化 + 光栅化 worker
src/core/SvgDocument.{hpp,cpp}          SVG 归一化
src/core/JobTable.{hpp,cpp}             句柄槽位表
src/core/Renderer.cpp                   门面实现
```
