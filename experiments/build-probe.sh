#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
deb=${1:?Pass the absolute path to a busybox-static armhf package}
image=output/page-probe.uImage
case ${2:-probe} in
    probe) ;;
    loop) image=output/loop-probe.uImage ;;
    ext4) image=output/ext4-probe.uImage ;;
    raid5) image=output/raid5-probe.uImage ;;
    sata) image=output/sata-probe.uImage ;;
    rebuild) image=output/rebuild-probe.uImage ;;
    *) echo "Use probe, loop, ext4, raid5, sata or rebuild" >&2; exit 1 ;;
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
if [[ ${2:-probe} != probe ]]; then
    install -m755 experiments/reset-nas "$root/bin/reset-nas"
    if [[ $2 == rebuild ]]; then mkdir "$root/sys"; fi
    if [[ $2 == ext4 || $2 == raid5 ]]; then
        mkdir "$root/mnt" "$root/sys"
        python3 experiments/make-ext4.py "$root/ext4.pack" "$2"
    fi
    arm-linux-gnueabihf-gcc -static -O2 -Wall -Wl,-z,max-page-size=16384 \
        "experiments/probe-$2.c" -o "$root/bin/probe-$2"
    python3 experiments/check-pages.py 16 "$root/bin/probe-$2"
fi
(cd "$root" && find . -print0 | cpio --null -o -H newc --owner=0:0) |
    gzip -9 > "$tmp/probe.gz"
mkimage -A arm -O linux -T ramdisk -C none -n "TS5410 ${2:-probe} test" \
    -d "$tmp/probe.gz" "$image"
