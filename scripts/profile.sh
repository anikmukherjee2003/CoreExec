#!/usr/bin/env bash
set -eu
if [ "$#" -eq 0 ]; then
  echo "Usage: bash scripts/profile.sh PROGRAM [ARGS...]" >&2
  exit 2
fi
events=()
if command -v perf >/dev/null; then
  for event in cycles instructions cache-references cache-misses branch-misses context-switches; do
    if LC_ALL=C perf stat -e "$event" -- true 2>&1 | grep -Eq "^[[:space:]]*[0-9,]+[[:space:]]+$event"; then
      events+=(-e "$event")
    else
      echo "Skipping unavailable event $event" >&2
    fi
  done
fi
if [ "${#events[@]}" -eq 0 ]; then
  echo "No usable perf events. Running without profiling." >&2
  exec "$@"
fi
exec perf stat "${events[@]}" -- "$@"
