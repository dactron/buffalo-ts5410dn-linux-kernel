#!/usr/bin/env bash
# Package the existing full baseline. No kernel compilation or NFS boot.
set -euo pipefail
cd "$(dirname "$0")/.."
build=${BASELINE_BUILD:-.build-cache/build}
profile=${1:-direct4k}
case "$profile" in
    direct4k) fixture=raid5 ;;
    reclaim4k) fixture=alloc4k; build=output/lpae16/ro4k ;;
    ro4k|write4k|dir4k|alloc4k|reuse4k|replay4k) fixture=$profile; build=output/lpae16/ro4k ;;
    *) exit 2 ;;
esac
out=output/lpae16/boot-$profile
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
root=$tmp/root
mkdir -p "$root"/{bin,dev,sys,proc,tmp,mnt} "$out"
for flag in PAGE_SHIFT=12 BLK_DEV_LOOP=y MD_RAID456=y EXT4_FS=y TMPFS=y; do
    grep -qx "CONFIG_$flag" "$build/.config"
done
grep -qx '# CONFIG_MD_AUTODETECT is not set' "$build/.config"
grep -qx CONFIG_KALLSYMS=y "$build/.config"
grep -q " t ahci_pci_driver_init$" "$build/System.map"
bb=${BUSYBOX_ARMHF:-/srv/tftp/ts5410-raid10/initramfs-trixie-nfs.uImage}
if [[ $bb == *.uImage ]]; then
    tail -c +65 "$bb" | gzip -dc | cpio -i --to-stdout bin/busybox > "$root/bin/busybox"
else
    cp "$bb" "$root/bin/busybox"
fi
chmod 755 "$root/bin/busybox"
readelf -h "$root/bin/busybox" | grep 'Machine:.*ARM'
if readelf -lW "$root/bin/busybox" | grep -w INTERP; then exit 1; fi
ln -s busybox "$root/bin/sh"
install -m755 experiments/reset-nas "$root/bin/"
cat > "$root/init" <<'INIT'
#!/bin/sh
export PATH=/bin
/bin/busybox --install -s /bin
mount -t devtmpfs devtmpfs /dev
exec </dev/console >/dev/console 2>&1
sleep 3
echo "Stock 4 KiB control, sparse tmpfs RAID5 only"
mount -t proc proc /proc && mount -t sysfs sysfs /sys &&
    mount -t tmpfs -o size=512m tmpfs /tmp &&
    { if [ -e /sys/block/sda ] || [ -e /sys/block/md0 ]; then
        echo "Unexpected disk or active md0, skipping test"
    else
        /bin/probe-raid5 --direct4k
    fi; } || echo "4 KiB control failed"
echo "Use reset-nas to restart"
while true; do /bin/sh -i; done
INIT
if [[ $profile == reclaim4k ]]; then
    sed -i 's/Stock 4 KiB control/4 KiB controlled cluster reuse/;s/--direct4k/--reclaim4k/;s/control failed/reclaim failed/' "$root/init"
elif [[ $profile == replay4k ]]; then
    sed -i 's/Stock 4 KiB control/4 KiB journal replay/;s/control failed/journal test failed/;s|/bin/probe-raid5 --direct4k|/bin/probe-raid5 --nocommit4k \&\& /bin/probe-raid5 --replay4k|' "$root/init"
elif [[ $profile == reuse4k ]]; then
    sed -i 's/Stock 4 KiB control/4 KiB ext4 reuse v2/;s/control failed/reuse test failed/;s|/bin/probe-raid5 --direct4k|echo "Default scan"\n        /bin/probe-raid5 --reuse4k \&\& echo "Linear scan" \&\& /bin/probe-raid5 --linear4k|' "$root/init"
elif [[ $profile == alloc4k ]]; then
    sed -i "s/Stock 4 KiB control/4 KiB ext4 allocation test/;s/--direct4k/--alloc4k/;s/control failed/allocation test failed/" "$root/init"
elif [[ $profile == dir4k ]]; then
    sed -i 's/Stock 4 KiB control/4 KiB ext4 directory test/;s/--direct4k/--dir4k/;s/control failed/directory test failed/' "$root/init"
elif [[ $profile == write4k ]]; then
    sed -i 's/Stock 4 KiB control/4 KiB ext4 overwrite test/;s/--direct4k/--write4k/;s/control failed/overwrite test failed/' "$root/init"
elif [[ $profile == ro4k ]]; then
    sed -i 's/Stock 4 KiB control/4 KiB ext4 window test/;s/--direct4k/--ro4k/;s/control failed/window test failed/' "$root/init"
fi
chmod 755 "$root/init"
arm-linux-gnueabihf-gcc -static -O2 -Wall -Werror experiments/probe-raid5.c -o "$root/bin/probe-raid5"
python3 experiments/make-ext4.py "$root/ext4.pack" "$fixture"
(cd "$root" && find . -print0 | cpio --null -o -H newc --owner=0:0) | gzip -9 > "$tmp/control.gz"
mkimage -A arm -O linux -T ramdisk -C none -n "TS5410 4K RAID5 $profile" -d "$tmp/control.gz" "$out/$profile.uImage"
if [[ $profile == reclaim4k ]]; then
    src=output/lpae16/boot-alloc4k
    echo "7689396847ac2038b4f34462ea35cc024a01d905c0a118b6b8fd39b29370b267  $src/zImage" | sha256sum -c -
    cp "$src/zImage" "$src/alpine-ts5410dn.dtb" "$out/"
else
    cp "$build/arch/arm/boot/zImage" "$build/arch/arm/boot/dts/amazon/alpine-ts5410dn.dtb" "$out/"
fi
(cd "$out" && sha256sum zImage alpine-ts5410dn.dtb "$profile.uImage")
