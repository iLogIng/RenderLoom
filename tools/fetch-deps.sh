#!/usr/bin/env bash
# Fetches the pinned JavaScript runtime source used by the embedded (thread)
# runtime. The tree is intentionally not committed: it is reproducible from the
# tag and commit checked below.
#
#   tools/fetch-deps.sh
#
# Requirements: git, network access to github.com. No build-time Node/npm.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TARGET="$ROOT/third_party/quickjs-ng"
REPOSITORY="https://github.com/quickjs-ng/quickjs.git"
TAG="v0.18.0"
COMMIT="d7215b0ad3fc2c562e8317fd9bca058fd4863804"

if [[ -f "$TARGET/CMakeLists.txt" ]]; then
  CURRENT="$(git -C "$TARGET" rev-parse HEAD 2>/dev/null || true)"
  if [[ "$CURRENT" == "$COMMIT" ]]; then
    echo "quickjs-ng already present at $COMMIT"
    exit 0
  fi
  echo "quickjs-ng at $TARGET is not the pinned revision ($CURRENT); remove it and retry" >&2
  exit 1
fi

mkdir -p "$ROOT/third_party"
echo "cloning quickjs-ng $TAG ($COMMIT)"
git clone --depth 1 --branch "$TAG" "$REPOSITORY" "$TARGET"
CURRENT="$(git -C "$TARGET" rev-parse HEAD)"
if [[ "$CURRENT" != "$COMMIT" ]]; then
  echo "refusing unexpected revision: $CURRENT != $COMMIT" >&2
  exit 1
fi
echo "quickjs-ng pinned at $COMMIT"
