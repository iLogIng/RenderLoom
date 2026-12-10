# Thread golden SVG

这些文件是 **thread runtime** 对 `tests/fixtures` 的输出快照，用来替代删除
process runtime 后的 process/thread parity。

- 生成/更新必须显式执行：

  ```bash
  cmake --build --preset dev --target test_golden
  ./build/dev/tests/test_golden --update
  ```

- 正常运行 `./build/dev/tests/test_golden`（或 CTest）只比较，不写文件；
- 只有 bundle 版本固定、且确认 SVG 变化是预期行为时才更新；
- bundle 的 SHA-256 与 renderer 版本记录在 `manifest.json`；
- 更新后需要检查差异，不能把失败输出直接提交。

`test_golden` 在缺少 embedded bundle 时会跳过，不会伪造通过。
