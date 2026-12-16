#!/usr/bin/env bash
# Check the diagnostic subset against the NFS export without booting it.
set -euo pipefail
cd "$(dirname "$0")/.."
root=${1:?pass the path to the Debian armhf export}
bb=${2:?pass a static ARM busybox executable}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# Leave host /dev alone for qemu-user. The export can have inert device nodes.
ln -s "$root/usr" "$tmp/usr"
ln -s "$root/usr/lib" "$tmp/lib"
ln -s "$(realpath "$bb")" "$tmp/busybox"
arm() { qemu-arm -L "$tmp" "$@"; }
for script in experiments/nfs-init experiments/debian-session; do
    arm "$tmp/busybox" sh -n "$script"
done
arm "$tmp/busybox" --list > "$tmp/applets"
for app in blockdev chroot chmod cmp cp find grep hostname insmod install ip ln mkdir mount ping sh sleep xargs devmem sync; do
    grep -qx "$app" "$tmp/applets" || { echo "Missing $app"; exit 1; }
done
loader=/usr/lib/arm-linux-gnueabihf/ld-linux-armhf.so.3
for file in usr/bin/{bash,getconf,cat,lsblk,sha256sum} usr/sbin/{mdadm,sshd,mkfs.ext4} \
            usr/lib/openssh/{sshd-auth,sshd-session} usr/lib/arm-linux-gnueabihf/security/pam_{unix,loginuid,env,limits}.so; do
    echo "$root/$file" >> "$tmp/paths"
    arm "$root$loader" --list "$root/$file" | awk '/=> \// {print $3}' >> "$tmp/deps"
done
while read -r lib; do
    case "$lib" in
        "$root$loader") continue ;;
        /lib/*) echo "$root/usr$lib" ;;
        /usr/*) echo "$root$lib" ;;
        *) exit 1 ;;
    esac
done < "$tmp/deps" >> "$tmp/paths"
echo "$root$loader" >> "$tmp/paths"
mkdir "$tmp/elf"
while read -r lib; do
    cp -L "$lib" "$tmp/elf/"
done < <(sort -u "$tmp/paths")
python3 experiments/check-pages.py 16 "$tmp/elf"
arm "$root/usr/sbin/mdadm" --version
arm "$root/usr/bin/bash" --noprofile --norc -c 'echo "Debian Bash $BASH_VERSION"'
arm "$root/usr/sbin/sshd" -G -f experiments/nfs-sshd.conf > "$tmp/config"
grep -Fx 'authenticationmethods publickey' "$tmp/config"
grep -Fx 'permitrootlogin no' "$tmp/config"
grep -Fx 'allowusers dactron' "$tmp/config"
