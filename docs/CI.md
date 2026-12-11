# CI

- 状态：初始 GitHub Actions workflow，尚未在远端首次运行
- 日期：2026-12-11
- 相关：[`Install.md`](Install.md)、[`ROADMAP.md`](ROADMAP.md)、[`STATUS.md`](STATUS.md)、[`perf-render.md`](perf-render.md)

## 1. 目标

初始 CI 覆盖：

```text
core-only
svg-only
dev-full
release-install
```

它验证的是构建、测试和安装消费，不包含：

- Windows/macOS；
- Android；
- 签名/发布；
- 自动更新 golden；
- ASan/TSan。

## 2. Job

| Job | 依赖 | 预期 |
|---|---|---|
| `core-only` | 无 QuickJS/Node/Qt | 2/2 |
| `svg-only` | QuickJS + bundles | 5/5 |
| `dev-full` | QuickJS + bundles + QtSvg + LunaSVG | 7/7 |
| `release-install` | 依赖 `dev-full` | Release 构建、install、外部 consumer |

### core-only

```bash
cmake --preset core-only
cmake --build --preset core-only
ctest --preset core-only --output-on-failure
```

### svg-only

```bash
tools/fetch-deps.sh
tools/build-renderers.sh
python3 tools/verify-bundles.py
cmake --preset svg-only
cmake --build --preset svg-only
ctest --preset svg-only --output-on-failure
```

### dev-full

Ubuntu 依赖：

```bash
sudo apt-get install -y ninja-build qt6-base-dev qt6-svg-dev qt6-qpa-plugins
tools/ci/install-lunasvg.sh
```

然后运行 `tools/fetch-deps.sh`、`tools/build-renderers.sh`、`verify-bundles.py`：

```bash
cmake --preset dev -DCMAKE_PREFIX_PATH=/usr/local
cmake --build --preset dev
ctest --preset dev --output-on-failure
```

### release-install

- 构建 `release`；
- 安装到临时 prefix；
- 运行安装后的 CLI；
- 用独立 CMake 工程消费 `renderloom::runtime-thread`；
- 上传 install tarball 与 bundle manifest。

## 3. 依赖策略

- QuickJS 通过 `tools/fetch-deps.sh` 固定 commit；CI 缓存源码目录；
- Node 22 + npm cache；bundle 每次重新构建；
- LunaSVG 在 CI 中固定 `v3.5.0` 源码构建，避免 Ubuntu 包缺失/版本过旧；
- Qt 使用 Ubuntu 24.04 的 `qt6-base-dev` / `qt6-svg-dev`；
- bundle 的 SHA-256 同时对照 dist manifest 与 golden manifest。

## 4. 约束

- CI 只比较 golden，绝不执行 `test_golden --update`；
- 安装 consumer 不读取源码树；
- 可选依赖不能强制到只请求 core/runtime 的消费者；
- 失败必须定位到具体 preset，不用单个大 job 掩盖；
- 先保持 Linux，后续再扩编译器/平台矩阵。

## 5. 风险

| 风险 | 处理 |
|---|---|
| Ubuntu Qt 版本与本地 Qt 6.11 不同 | 记录版本；必要时固定容器 |
| LunaSVG 源码构建需要子模块/网络 | 固定 tag + `--recurse-submodules` |
| QuickJS/npm 网络失败 | 缓存源码与 npm cache |
| golden 环境漂移 | 不允许 CI 自动更新 |
| install 路径 `lib`/`lib64` | consumer 使用 `CMAKE_PREFIX_PATH` |
| 首次 workflow 未验证 | 先跑 PR，按失败日志修正 |

## 6. 后续

- 首次远端运行后，把稳定版本设为 required checks；
- 增加 `clang` / ASan / Debug 矩阵；
- R3 完成后再处理 release/signing；
- R5 单独增加 Android workflow。
