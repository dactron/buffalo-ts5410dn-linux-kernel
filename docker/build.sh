#!/usr/bin/env bash
set -euo pipefail

cd /src
work=/output/work
linux=$work/linux
build=$work/build
driver=/tmp/driver
root=/tmp/rootfs
commit=$(cat kernel/commit.txt)
[[ $commit =~ ^[0-9a-f]{40}$ ]] || { echo "Invalid kernel commit" >&2; exit 1; }

# Seed the cache once from a previous Docker build, keeping its timestamps.
if [[ ! -d "$linux" ]]; then
    for old in /src/output/????????T??????Z/work; do
        [[ -d "$old/linux/.git" && -d "$old/build" ]] || continue
        [[ $(git -C "$old/linux" rev-parse HEAD) == "$commit" ]] || continue
        echo "Reusing previous Docker build from $old"
        cp -a "$old/linux" "$old/build" "$work/"
        break
    done
fi

mkdir -p "$build"
if [[ ! -d "$linux/.git" ]]; then
    git init -q "$linux"
fi
if git -C "$linux" cat-file -e "$commit^{commit}" 2>/dev/null; then
    echo "Reusing cached Linux $commit"
else
    git -C "$linux" fetch --no-tags --depth=1 "$(cat kernel/remote.txt)" "$commit"
fi

# Refresh the index after copying a checkout. Forcing checkout with a stale
# index rewrites unchanged files and makes Kbuild recompile the whole tree.
if [[ $(git -C "$linux" rev-parse --verify -q HEAD) == "$commit" ]]; then
    git -C "$linux" reset -q --mixed "$commit"
    git -C "$linux" diff-files --name-only -z | xargs -0r git -C "$linux" restore --worktree --
else
    git -C "$linux" checkout -q --detach --force "$commit"
fi
git -C "$linux" clean -qfdx
git -C "$linux" apply /src/kernel/patches/0001-local-kernel-changes.patch
cp -R kernel/overlay/. "$linux/"
rsync -c kernel/alpine-mainline.config "$build/.config"
cp -R driver/src "$driver"

make -C "$linux" O="$build" olddefconfig
for option in MD_LINEAR MD_RAID0 MD_RAID1 MD_RAID10 MD_RAID456; do
    grep -qx "CONFIG_$option=y" "$build/.config" || { echo "Missing CONFIG_$option" >&2; exit 1; }
done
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
    -d ../initramfs.cpio.gz /artifacts/initramfs-trixie-nfs.uImage
cp "$build/arch/arm/boot/zImage" "$build/arch/arm/boot/dts/amazon/alpine-ts5410dn.dtb" \
    "$driver/al_eth.ko" /artifacts/
