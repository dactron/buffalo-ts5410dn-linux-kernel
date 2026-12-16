#!/usr/bin/env bash
# Build the isolated serial-console probe, leaving the Docker cache untouched.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$PWD/output/lpae16
src=$work/linux
profile=${1:-probe}
case "$profile" in
    baseline16) dest=$work/boot-baseline16 ;;
    probe) dest=$work/boot; image=output/page-probe.uImage ;;
    loop) dest=$work/boot-loop; image=output/loop-probe.uImage ;;
    ext4) dest=$work/boot-ext4; image=output/ext4-probe.uImage ;;
    raid5) dest=$work/boot-raid5; image=output/raid5-probe.uImage ;;
    sata) dest=$work/boot-sata; image=output/sata-probe.uImage ;;
    rebuild) dest=$work/boot-rebuild; image=output/rebuild-probe.uImage ;;
    *) echo "Use baseline16, probe, loop, ext4, raid5, sata or rebuild" >&2; exit 1 ;;
esac
obj=$work/$profile
commit=$(cat kernel/commit.txt)
patch=$PWD/experiments/arm-lpae-16k.patch
mkdir -p "$work"
if [[ ! -e $src ]]; then
    cache=$PWD/.build-cache/linux
    if git -C "$cache" cat-file -e "$commit^{commit}" 2>/dev/null; then
        git clone --no-checkout --local "$cache" "$src"
    else
        git init -q "$src"
        git -C "$src" fetch --no-tags --depth=1 "$(cat kernel/remote.txt)" "$commit"
    fi
    git -C "$src" checkout --detach "$commit"
    git -C "$src" apply "$PWD/kernel/patches/0001-local-kernel-changes.patch"
    cp -R kernel/overlay/. "$src/"
    git -C "$src" apply "$patch"
fi
[[ $(git -C "$src" rev-parse HEAD) == "$commit" ]]
git -C "$src" apply --reverse --check "$patch"
export ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf-
if [[ $profile == baseline16 ]]; then
    exec experiments/build-baseline.sh "$work"
fi
config=$PWD/experiments/probe.config
if [[ $profile == rebuild ]]; then
    cat "$config" experiments/{sata,loop,raid5}.config | sed "s/MIN_COUNT=1$/MIN_COUNT=8/" | awk '!seen[$0]++' > "$work/rebuild.config"
    config=$work/rebuild.config
elif [[ $profile == sata ]]; then
    cat "$config" experiments/sata.config > "$work/sata.config"
    config=$work/sata.config
elif [[ $profile != probe ]]; then
    cat "$config" experiments/loop.config > "$work/$profile.config"
    config=$work/$profile.config
    if [[ $profile == ext4 || $profile == raid5 ]]; then
        cat experiments/ext4.config >> "$config"
    fi
    if [[ $profile == raid5 ]]; then
        sed -i 's/^CONFIG_BLK_DEV_LOOP_MIN_COUNT=1$/CONFIG_BLK_DEV_LOOP_MIN_COUNT=4/' "$config"
        cat experiments/raid5.config >> "$config"
    fi
fi
make -C "$src" O="$obj" KCONFIG_ALLCONFIG="$config" allnoconfig
while read -r setting; do
    grep -Fxq "$setting" "$obj/.config" || { echo "Missing $setting" >&2; exit 1; }
done < "$config"
grep -qx 'CONFIG_PAGE_SHIFT=14' "$obj/.config"
if [[ $profile == probe ]] && grep -qx CONFIG_BLOCK=y "$obj/.config"; then
    echo "Unexpected block support" >&2
    exit 1
fi
if [[ $profile != raid5 && $profile != rebuild ]] && grep -qx CONFIG_MD=y "$obj/.config"; then
    echo "Unexpected MD support" >&2
    exit 1
fi
if [[ $profile != sata && $profile != rebuild ]] && grep -Eq '^CONFIG_(ATA|SCSI)=y' "$obj/.config"; then
    echo "Unexpected disk support" >&2
    exit 1
fi
if grep -Eq '^CONFIG_(MD_AUTODETECT|BLK_DEV_NVME|NET|KUSER_HELPERS|THUMB2_KERNEL)=y' "$obj/.config"; then
    echo "Unexpected probe configuration" >&2
    exit 1
fi
make -C "$src" O="$obj" -j"$(nproc)" zImage amazon/alpine-ts5410dn.dtb
./experiments/test-pte.sh "$obj"
mkdir -p "$dest"
cp "$obj/arch/arm/boot/zImage" "$obj/arch/arm/boot/dts/amazon/alpine-ts5410dn.dtb" \
    "$image" "$dest/"

(cd "$dest" && sha256sum zImage alpine-ts5410dn.dtb "${image##*/}" > SHA256SUMS)
echo "Diagnostic boot files in $dest"
