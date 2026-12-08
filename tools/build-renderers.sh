#!/usr/bin/env bash
# Builds the MathJax/Mermaid renderer bundles into resource/renderer/dist.
#
#   tools/build-renderers.sh
#
# Node.js and npm are build-time dependencies only. The runtime never loads
# Node; it loads the bundled ESM files produced here.
#
# Requirements: Node.js 20+, npm, network access to the npm registry on the
# first run. The npm cache is kept inside the workspace so the build also works
# when the home directory is not writable.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
RENDERER_DIR="$ROOT/resource/renderer"

if ! command -v node >/dev/null 2>&1 || ! command -v npm >/dev/null 2>&1; then
  echo "Node.js and npm are required to build the renderer bundles" >&2
  exit 1
fi

cd "$RENDERER_DIR"
export npm_config_cache="$ROOT/.cache/npm"
export npm_config_audit=false
export npm_config_fund=false

if [[ -f package-lock.json ]]; then
  npm ci --no-audit --no-fund
else
  npm install --no-audit --no-fund
fi

# Recent npm releases gate lifecycle scripts (esbuild postinstall). The platform
# binary comes from the optional @esbuild/<platform> package, so the build works
# without approving the script; approve it explicitly if the registry layout
# changes.
if ! node -e "require('esbuild').version" >/dev/null 2>&1; then
  echo "esbuild is not usable; approving its install script" >&2
  npm rebuild esbuild
fi

node build.mjs
echo "renderer bundles ready in $RENDERER_DIR/dist"
