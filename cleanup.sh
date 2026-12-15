#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")"
[[ ! -L output ]] || { echo "Refusing to clean a symlinked output directory." >&2; exit 1; }
[[ -d output ]] || exit 0
exec 9<output
flock -n -x 9 || { echo "Build or cleanup in progress." >&2; exit 1; }

for build in output/*; do
    [[ ${build##*/} =~ ^[0-9]{8}T[0-9]{6}Z$ ]] || continue
    [[ -d "$build" && ! -L "$build" ]] || continue
    work="$build/work"
    [[ -d "$work" && ! -L "$work" ]] || continue
    echo "Removing $work"
    rm -rf -- "$work"
done
