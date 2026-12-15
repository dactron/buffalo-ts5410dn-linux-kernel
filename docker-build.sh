#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")"
mkdir -p output .build-cache
exec 9<output
flock -n -x 9 || { echo "Build or cleanup in progress." >&2; exit 1; }

docker build -t ts5410dn-builder docker
output="$PWD/output/$(date -u +%Y%m%dT%H%M%SZ)"
mkdir "$output"
# Preserve the absolute paths recorded by Kbuild in earlier Docker builds.
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$PWD:/src:ro" -v "$PWD/.build-cache:/output/work" \
    -v "$output:/artifacts" ts5410dn-builder
echo "Build files saved in $output"
