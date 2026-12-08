# JobHandle

> `include/renderloom/Handle.hpp`
> `namespace renderloom`

## 结构

```cpp
struct JobHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    bool valid() const noexcept;
    friend bool operator==(const JobHandle&, const JobHandle&) = default;
};
```

## 语义

- **非拥有弱引用**：句柄标识一次被接受的提交，不延长任务寿命。
- `index` 定位任务槽位，`generation` 校验实例；二者不匹配即失效。
- 句柄由 `Renderer` 分配；运行时不自行发号，避免两个 runtime 出现句柄域冲突。
- 任务完成或取消并投递结果后，槽位释放且 generation 递增；
  旧句柄仍可安全比较与存放，但 `cancel` 返回 false，不会再影响复用同一 index 的新任务。
- `generation == 0` 是无效哨兵，`submit` 被拒绝时返回无效句柄。
- 提供 `std::hash<renderloom::JobHandle>`，可作为无序容器键。
- 句柄是值类型，可拷贝；不暴露槽位表或内部指针。

## 生命周期

```
submit -> create slot, generation = g
  -> queued / running / post-processing
  -> delivered
  -> release slot, generation -> g+1
```

宿主保存句柄用于关联 UI 与结果即可；不需要主动释放。需要“全部取消”时使用
`Renderer::cancelAll()`，不要依赖遍历历史句柄。
