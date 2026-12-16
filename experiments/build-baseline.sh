#!/usr/bin/env bash
# Called by build-kernel.sh baseline16 after preparing the patched sources.
set -euo pipefail
work=${1:?Use experiments/build-kernel.sh baseline16}
src=$work/linux
obj=$work/baseline16
dest=$work/boot-baseline16
driver=$work/baseline-driver
image=${BASELINE_INITRD:-/srv/tftp/ts5410-raid10/initramfs-trixie-nfs.uImage}
mkdir -p "$obj" "$dest" "$driver"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
root=$tmp/root
mkdir "$root"
tail -c +65 "$image" | gzip -dc | (cd "$root" && cpio -id --no-absolute-filenames --no-preserve-owner)
test -f "$root/lib/modules/al_eth.ko"
python3 experiments/check-pages.py 16 "$root/bin/busybox"
build() { make -C "$src" O="$obj" -j"$(nproc)" "$@"; }
cp kernel/alpine-mainline.config "$obj/.config"
"$src/scripts/config" --file "$obj/.config" -d PAGE_SIZE_4KB -e PAGE_SIZE_16KB --set-val NR_CPUS 4
build olddefconfig
"$src/scripts/diffconfig" kernel/alpine-mainline.config "$obj/.config" | tee "$tmp/diff"
if grep -Ev '^[ +](NR_CPUS|PAGE_SHIFT|PAGE_SIZE_4KB|HAVE_PAGE_SIZE_16KB|PAGE_SIZE_16KB) ' "$tmp/diff"; then
    echo "Unexpected changes to baseline configuration" >&2
    exit 1
fi
grep -qx CONFIG_PAGE_SHIFT=14 "$obj/.config"
grep -qx CONFIG_AQUANTIA_PHY=y "$obj/.config"
build zImage amazon/alpine-ts5410dn.dtb modules_prepare
experiments/test-pte.sh "$obj"
cp -R driver/src/. "$driver/"
cp "$obj/vmlinux.symvers" "$obj/Module.symvers"
build M="$driver" modules
cp "$driver/al_eth.ko" "$root/lib/modules/"
if [[ -n ${BASELINE_ACL:-} ]]; then
    python3 experiments/check-pages.py 16 "$BASELINE_ACL"
    cp "$BASELINE_ACL" "$root/lib/libacl.so.1"
    grep -qx 'echo "Starting Debian from NFS..."' "$root/init"
    sed -i '/^echo "Starting Debian from NFS/r experiments/baseline-preinit' "$root/init"
    sh -n "$root/init"
fi
(cd "$root" && find . -print0 | cpio --null -o -H newc --owner=0:0) | gzip -9 > "$tmp/root.gz"
mkimage -A arm -O linux -T ramdisk -C none -n "TS5410 16K Debian NFS" -d "$tmp/root.gz" "$dest/initramfs-trixie-nfs.uImage"
cp "$obj/arch/arm/boot/zImage" "$obj/arch/arm/boot/dts/amazon/alpine-ts5410dn.dtb" "$dest/"
(cd "$dest" && sha256sum zImage alpine-ts5410dn.dtb initramfs-trixie-nfs.uImage)
