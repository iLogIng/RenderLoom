# 接口契约

- 状态：0.1.0 spike，API 未冻结
- 相关：[`../ARCHITECTURE.md`](../ARCHITECTURE.md)、[`../PROTOCOL.md`](../PROTOCOL.md)、[`../Implement/README.md`](../Implement/README.md)

## 约定

- 命名空间 `renderloom`，公开头文件位于 `include/renderloom/`，使用 `.hpp`；
- 接口只使用标准 C++ 类型，不暴露 Qt、QuickJS、LunaSVG 类型；
- 错误通过 `RenderError` / `RenderErrorCode` 返回，C++ 异常不跨越库边界；
- 类接口是纯虚类，实例由工厂函数创建，具体实现位于 `src/`；
- 每个接口文档写清：谁调用、谁拥有、何时回调、取消是否同步、shutdown 是否等待。

## 模块

- [Renderer.md](./Renderer.md) —— 宿主门面：提交、取消、shutdown、统计
- [Runtime.md](./Runtime.md) —— 单个 kind 的 JavaScript 执行环境
- [Raster.md](./Raster.md) —— SVG → bitmap adapter
- [Svg.md](./Svg.md) —— renderer 输出的 SVG 归一化与策略边界
- [Handles.md](./Handles.md) —— `JobHandle` 的 generation 语义
- [Errors.md](./Errors.md) —— 错误分类与来源
- [Lifetime.md](./Lifetime.md) —— 所有权、线程、关闭顺序

## 装配

三个抽象相互正交，宿主必须显式装配：

1. 每个 kind（math、mermaid）各创建一个 `RuntimeEnv`；
2. 可选地提供一个 `SvgRasterizer` 工厂（每个后处理 worker 调用一次）；
3. 把两者交给 `createRenderer(RendererConfig)`。

库内没有全局注册表或服务定位器；缺少组件时由工厂返回空指针并给出错误信息，
位图请求在无 rasterizer 时返回 `raster_unavailable`，纯 SVG 请求不受影响。
