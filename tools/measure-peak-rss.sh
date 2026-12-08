#!/usr/bin/env bash
# Samples peak RSS of a renderloom invocation and its qjs children.
#
#   tools/measure-peak-rss.sh -- renderloom bench --kind math --runtime process
#
# The sample covers every process whose command name is "renderloom" or "qjs",
# so run it on an otherwise idle machine.

set -euo pipefail

if [[ "${1:-}" != "--" ]]; then
  echo "usage: $0 -- <command> [args...]" >&2
  exit 2
fi
shift

"$@" >/dev/null &
pid=$!

peak_kb=0
samples=0
while kill -0 "$pid" 2>/dev/null; do
  total=0
  while read -r rss comm; do
    case "$comm" in
      renderloom|qjs) total=$((total + rss)) ;;
    esac
  done < <(ps -eo rss=,comm= 2>/dev/null || true)
  if (( total > peak_kb )); then
    peak_kb=$total
  fi
  samples=$((samples + 1))
  sleep 0.02
done
wait "$pid"
status=$?

printf '{"peakRssBytes": %d, "peakRssMiB": %.1f, "samples": %d, "exitCode": %d}\n' \
  "$((peak_kb * 1024))" "$(awk -v kb="$peak_kb" 'BEGIN { printf "%.1f", kb / 1024 }')" \
  "$samples" "$status"
