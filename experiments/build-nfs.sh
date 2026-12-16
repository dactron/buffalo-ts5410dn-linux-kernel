#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
work=$PWD/output/lpae16
src=$work/linux
obj=$work/nfs16
dest=$work/boot-nfs
export ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf-
[[ $(git -C "$src" rev-parse HEAD) == "$(cat kernel/commit.txt)" ]]
git -C "$src" apply --reverse --check "$PWD/experiments/arm-lpae-16k.patch"
mkdir -p "$obj" "$dest"
cat experiments/{probe,sata,loop,ext4,raid5,nfs}.config | sed "s/MIN_COUNT=1$/MIN_COUNT=8/" | awk '!seen[$0]++' > "$work/nfs.config"
build() { make -C "$src" O="$obj" -j"$(nproc)" "$@"; }
build KCONFIG_ALLCONFIG="$work/nfs.config" allnoconfig
while read -r setting; do
    grep -Fxq "$setting" "$obj/.config" || { echo "Missing $setting"; exit 1; }
done < "$work/nfs.config"
! grep -E '^CONFIG_(KUSER_HELPERS|VDSO|MD_AUTODETECT)=y' "$obj/.config" || exit 1
trace=$PWD/experiments/nfs-boot-trace.patch
git -C "$src" apply "$trace"
trap 'git -C "$src" apply --reverse "$trace"' EXIT
build zImage amazon/alpine-ts5410dn.dtb modules_prepare
./experiments/test-pte.sh "$obj"
mkdir -p "$work/nfs-driver"
cp -R driver/src/. "$work/nfs-driver/"
cp "$obj/vmlinux.symvers" "$obj/Module.symvers"
build M="$work/nfs-driver" modules
cp "$obj/arch/arm/boot/zImage" "$obj/arch/arm/boot/dts/amazon/alpine-ts5410dn.dtb" "$dest/"
