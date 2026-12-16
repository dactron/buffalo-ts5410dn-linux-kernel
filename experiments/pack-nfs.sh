#!/usr/bin/env bash
# Package the Ethernet module built by build-nfs.sh with a 16 KiB static shell.
set -euo pipefail
cd "$(dirname "$0")/.."
bb=${1:?supply an ARM static busybox executable}
pub=${2:?supply the existing dactron SSH public key (.pub)}
[[ $pub == *.pub && $(wc -l < "$pub") == 1 ]]
grep -q '^ssh-ed25519 ' "$pub"
ssh-keygen -lf "$pub" >/dev/null
work=$PWD/output/lpae16
dest=$work/boot-nfs
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
root=$tmp/root
mkdir -p "$root"/{bin,dev,proc,sys,tmp,etc}
install -m755 "$bb" "$root/bin/busybox"
if readelf -lW "$root/bin/busybox" | grep -w INTERP; then
    echo "Static busybox required" >&2
    exit 1
fi
ln -s busybox "$root/bin/sh"
install -m755 experiments/nfs-init "$root/init"
install -m755 experiments/debian-session "$root/"
install -m644 experiments/nfs-sshd.conf "$root/sshd_config"
install -m644 "$pub" "$root/client.pub"
install -m644 "$work/nfs-driver/al_eth.ko" "$root/"
install -m755 experiments/reset-nas "$root/bin/"
sed 's|/bin/busybox|/run/bin/busybox|g' experiments/reset-nas > "$root/debian-reset"
arm-linux-gnueabihf-gcc -static -O2 -Wall -Werror -Wl,-z,max-page-size=16384 \
    experiments/probe-memory.c -o "$root/bin/probe-memory"
python3 experiments/check-pages.py 16 "$root/bin"
(cd "$root" && find . -print0 | cpio --null -o -H newc --owner=0:0) | gzip -9 > "$tmp/root.gz"
mkimage -A arm -O linux -T ramdisk -C none -n "TS5410 16K Debian NFS diagnostic" \
    -d "$tmp/root.gz" "$dest/initramfs-trixie-nfs.uImage"
(cd "$dest" && sha256sum zImage alpine-ts5410dn.dtb initramfs-trixie-nfs.uImage > SHA256SUMS)
