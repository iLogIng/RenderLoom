#!/usr/bin/env bash
# Builds and installs the pinned LunaSVG release for CI.
set -euo pipefail

VERSION="${LUNASVG_VERSION:-v3.5.0}"
SRC="${RUNNER_TEMP:-/tmp}/lunasvg-${VERSION}"
BUILD="${SRC}-build"

rm -rf "$SRC" "$BUILD"
git clone --depth 1 --branch "$VERSION" --recurse-submodules \
  https://github.com/sammycage/lunasvg.git "$SRC"
cmake -S "$SRC" -B "$BUILD" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr/local
cmake --build "$BUILD" -j "$(nproc)"
sudo cmake --install "$BUILD"
sudo ldconfig
