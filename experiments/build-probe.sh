#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
deb=${1:?Pass the absolute path to a busybox-static armhf package}
image=output/page-probe.uImage
case ${2:-probe} in
    probe) ;;
    loop) image=output/loop-probe.uImage ;;
    *) echo "Use probe or loop" >&2; exit 1 ;;
esac
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
dpkg-deb -x "$deb" "$tmp/pkg"
bb="$tmp/pkg/usr/bin/busybox"
[[ -f $bb ]] || bb="$tmp/pkg/bin/busybox"
python3 experiments/check-pages.py 16 "$bb"
if readelf -lW "$bb" | grep -w INTERP; then
    echo "Static BusyBox required" >&2
    exit 1
fi
root="$tmp/root"
mkdir -p "$root"/{bin,dev,proc,tmp} output
install -m755 "$bb" "$root/bin/busybox"
ln -s busybox "$root/bin/sh"
install -m755 experiments/probe-init "$root/init"
arm-linux-gnueabihf-gcc -static -O2 -Wall -Wl,-z,max-page-size=16384 \
    experiments/probe-memory.c -o "$root/bin/probe-memory"
python3 experiments/check-pages.py 16 "$root/bin/probe-memory"
if [[ ${2:-probe} == loop ]]; then
    install -m755 experiments/reset-nas "$root/bin/reset-nas"
    arm-linux-gnueabihf-gcc -static -O2 -Wall -Wl,-z,max-page-size=16384 \
        experiments/probe-loop.c -o "$root/bin/probe-loop"
    python3 experiments/check-pages.py 16 "$root/bin/probe-loop"
fi
(cd "$root" && find . -print0 | cpio --null -o -H newc --owner=0:0) |
    gzip -9 > "$tmp/probe.gz"
mkimage -A arm -O linux -T ramdisk -C none -n 'TS5410 page probe' \
    -d "$tmp/probe.gz" "$image"
