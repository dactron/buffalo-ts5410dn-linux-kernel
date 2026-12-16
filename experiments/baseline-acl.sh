#!/usr/bin/env bash
# Optional Debian trixie compatibility library for the 16 KiB initrd.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$PWD/output/lpae16
# https://raw.githubusercontent.com/buildroot/buildroot/2025.02/package/acl/acl.hash
echo "97203a72cae99ab89a067fe2210c1cbf052bc492b479eca7d226d9830883b0bd  $work/acl.tar.xz" | sha256sum -c -
echo "37471b6bec6519bda9bb0adbab120a92faad2a5aba8f7ec2c0a6a4257fee9668  $work/attr.deb" | sha256sum -c -
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tar -xJf "$work/acl.tar.xz" -C "$tmp" --strip-components=1
dpkg-deb -x "$work/attr.deb" "$tmp/attr"
(
    cd "$tmp"
    CPPFLAGS="-I$tmp/attr/usr/include" LDFLAGS="-L$tmp/attr/usr/lib/arm-linux-gnueabihf -Wl,-z,max-page-size=65536" ./configure --host=arm-linux-gnueabihf --disable-static --disable-nls
    make -j2 libacl.la
)
arm-linux-gnueabihf-strip --strip-unneeded -o "$work/libacl.so.1" "$tmp/.libs/libacl.so.1"
python3 experiments/check-pages.py 16 "$work/libacl.so.1"
