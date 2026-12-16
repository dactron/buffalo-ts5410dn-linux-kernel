#!/usr/bin/env bash
# Full 4 KiB project baseline with a test-only ext4 read path.
set -euo pipefail
cd "$(dirname "$0")/.."
profile=${1:-ro4k}
[[ $profile == ro4k || $profile == write4k || $profile == dir4k || $profile == alloc4k || $profile == reuse4k || $profile == replay4k ]]
work=$PWD/output/lpae16
src=$work/linux4k
obj=$work/ro4k
base=$(cat kernel/commit.txt)
patch=$PWD/experiments/arm4k-ro.patch
mkdir -p "$obj"
if [[ ! -e $src ]]; then
    git clone --no-checkout --local .build-cache/linux "$src"
    git -C "$src" checkout --detach "$base"
    git -C "$src" apply "$PWD/kernel/patches/0001-local-kernel-changes.patch"
    cp -R kernel/overlay/. "$src/"
    git -C "$src" apply "$patch"
fi
[[ $(git -C "$src" rev-parse HEAD) == "$base" ]]
git -C "$src" apply --reverse --check "$patch"
if [[ $profile != ro4k ]]; then
    extra=$PWD/experiments/arm4k-write.patch
    git -C "$src" apply "$extra"
    trap 'git -C "$src" apply -R "$extra"' EXIT
    if [[ $profile == dir4k || $profile == alloc4k || $profile == reuse4k || $profile == replay4k ]]; then
        dirs=$PWD/experiments/arm4k-dir.patch
        git -C "$src" apply "$dirs"
        trap 'git -C "$src" apply -R "$dirs"; git -C "$src" apply -R "$extra"' EXIT
        if [[ $profile == alloc4k || $profile == reuse4k || $profile == replay4k ]]; then
            alloc=$PWD/experiments/arm4k-${profile%4k}.patch
            git -C "$src" apply "$alloc"
            trap 'git -C "$src" apply -R "$alloc"; git -C "$src" apply -R "$dirs"; git -C "$src" apply -R "$extra"' EXIT
        fi
    fi
fi
export ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf-
cp kernel/alpine-mainline.config "$obj/.config"
make -s -C "$src" O="$obj" olddefconfig
diff=$("$src/scripts/diffconfig" kernel/alpine-mainline.config "$obj/.config")
if [[ -n $diff ]]; then
    echo "$diff" >&2
    exit 1
fi
make -C "$src" O="$obj" -j"$(nproc)" zImage amazon/alpine-ts5410dn.dtb
grep -q ' T ts5410_high_mapping$' "$obj/System.map"
grep -aFq 'three independent buffer windows verified' "$obj/vmlinux"
if [[ $profile != ro4k ]]; then
    grep -q ' t ts5410_write_setup$' "$obj/System.map"
fi
experiments/build-direct4k.sh "$profile"
python3 experiments/test-direct4k.py "$profile"
