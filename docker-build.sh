#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")"
output="$PWD/output/$(date -u +%Y%m%dT%H%M%SZ)"
docker build -t ts5410dn-builder docker
mkdir -p output
exec 9<output
flock -s 9
mkdir "$output"
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$PWD:/src:ro" -v "$output:/output" ts5410dn-builder
echo "Build files saved in $output"
