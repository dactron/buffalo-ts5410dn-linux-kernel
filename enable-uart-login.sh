#!/bin/sh
# Configure an offline Debian NFS root from the build host.
set -eu
if [ "$#" -ne 1 ] || [ -z "$1" ]; then
    echo "Usage: $0 /path/to/debian-nfs-root" >&2
    exit 2
fi
root=$(realpath -e -- "$1")
if [ "$root" = / ] || [ ! -f "$root/etc/debian_version" ]; then
    echo "Specify the mounted Debian NFS root, excluding the build host's /." >&2
    exit 2
fi
if [ "$(dpkg-query --admindir="$root/var/lib/dpkg" -W -f='${Status}' udev 2>/dev/null)" != 'install ok installed' ]; then
    echo "Install udev inside the Debian NFS root first." >&2
    exit 1
fi
systemctl --root="$root" enable serial-getty@ttyS0.service
