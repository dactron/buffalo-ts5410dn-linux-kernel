#!/usr/bin/env bash
set -euo pipefail

cd /src
linux=/output/work/linux
build=/output/work/build
driver=/output/work/driver
root=/output/work/rootfs

mkdir -p "$build"
git clone --filter=blob:none --no-checkout "$(cat kernel/remote.txt)" "$linux"
git -C "$linux" checkout --detach "$(cat kernel/commit.txt)"
git -C "$linux" apply /src/kernel/patches/0001-local-kernel-changes.patch
cp -R kernel/overlay/. "$linux/"
cp kernel/alpine-mainline.config "$build/.config"
cp -R driver/src "$driver"

make -C "$linux" O="$build" olddefconfig
make -C "$linux" O="$build" -j"$(nproc)" zImage amazon/alpine-ts5410dn.dtb modules
make -C "$linux" O="$build" M="$driver" modules
release=$(make -s -C "$linux" O="$build" kernelrelease)
vermagic=$(modinfo -F vermagic "$driver/al_eth.ko")
[[ ${vermagic%% *} == "$release" ]] || { echo "Module mismatch for $release" >&2; exit 1; }

cp -R initramfs/rootfs "$root"
mkdir -p "$root"/{bin,dev,proc,sys,lib/modules}
install -m 0755 /opt/armhf/bin/busybox "$root/bin/busybox"
ln -s busybox "$root/bin/sh"
install -m 0644 "$driver/al_eth.ko" "$root/lib/modules/al_eth.ko"

cd "$root"
find . -print0 | cpio --null -o --format=newc --owner=0:0 | gzip -9 > ../initramfs.cpio.gz
mkimage -A arm -O linux -T ramdisk -C none -n 'TS5410 Debian NFS root' \
    -d ../initramfs.cpio.gz /output/initramfs-trixie-nfs.uImage
cp "$build/arch/arm/boot/zImage" "$build/arch/arm/boot/dts/amazon/alpine-ts5410dn.dtb" \
    "$driver/al_eth.ko" /output/
