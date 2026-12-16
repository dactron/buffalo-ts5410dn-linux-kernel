# Buffalo TS5410DN kernel build

Requires Linux with `flock` (util-linux), Docker, and internet access.

1. The default NFS server is `192.168.1.10`. If yours differs, update both occurrences in [initramfs/rootfs/init](initramfs/rootfs/init) before building.
2. From the repository root, run `./docker-build.sh`.

The build writes four files to `output/<UTC timestamp>/`.

- `zImage` — ARM Linux kernel
- `alpine-ts5410dn.dtb` — device tree
- `initramfs-trixie-nfs.uImage` — U-Boot ramdisk for a separate Debian NFS root
- `al_eth.ko` — Ethernet module, also included in the ramdisk

## Rebuilds and cleanup

Run `./docker-build.sh` again after changes. Docker reuses the pinned Linux
checkout and compiled kernel objects in `.build-cache/`. The first run can
copy a matching older `output/<timestamp>/work/` build. Otherwise it fetches
the pinned revision. Keep edits in the repository because the build resets
the cached sources before applying the patch and overlay.

- `./cleanup.sh` removes older builds’ intermediate `work/` directories and keeps the cache.
- `./cleanup.sh --cache` also removes the kernel cache for a clean rebuild.

Both commands preserve the four finished files in each output directory.

## Software RAID

Linear, RAID0, RAID1, RAID10 and RAID4/5/6 are built into the kernel.
Use `mdadm` in Debian to manage arrays. Kernel RAID autodetection is disabled.
This ARM32 build uses 4 KiB pages. Keep each array and filesystem below
16 TiB. Enabling RAID does not add large-volume support.

## UART login on Debian 13

The 4 KiB kernel already supports the UART. The boot command below uses
`console=ttyS0,115200`. Debian's systemd normally starts a serial login
automatically. If the kernel prints messages but Debian times out waiting
for `dev-ttyS0.device`, check that **udev is installed in the Debian NFS
root**. The kernel build leaves that root separate.

On a running NAS, use SSH as root to install the dependency if missing
and enable the login prompt persistently.

```sh
apt-get update
apt-get install udev
systemctl enable --now serial-getty@ttyS0.service
systemctl is-active systemd-udevd.service dev-ttyS0.device serial-getty@ttyS0.service
```

For an offline Debian root with udev already installed, run this on the
build host with the path to your export. It enables the service for the
next boot without executing ARM programs or restarting host services.

```sh
sudo ./enable-uart-login.sh /path/to/debian-nfs-root
```

Use 115200 baud, 8N1 and press Enter after boot. Expect `ts5410 login:`
with the configured hostname. Leave `ttyUSB0` for the Micon controller.
No kernel or initramfs rebuild is required. If adding udev, review the
interface names below before rebooting an NFS-root system.

## Boot over TFTP with U-Boot

Copy `zImage`, `alpine-ts5410dn.dtb`, and `initramfs-trixie-nfs.uImage` from the same build into `ts5410/` under your TFTP root.

This example uses `192.168.1.20` for the NAS and `192.168.1.10` for both TFTP and NFS. Adjust the addresses and netmask for your network. The initramfs obtains a fresh DHCP lease and mounts the Debian root from the NFS address configured **before building**.

Connect the network cable to the TS5410DN’s **10 GbE port**. U-Boot calls this interface `al_eth0`. The commands below select it as the active and preferred interface for TFTP. The initramfs uses `eth0` for DHCP and NFS. After Debian starts, udev renames this port to `enp0s0` on the tested TS5410DN.

For Debian with ifupdown, check the interface name with `ip -br link`. If it is `enp0s0`, use these lines in `/etc/network/interfaces` in place of the old `eth0` entries. The `no-auto-down` line keeps the NFS root reachable during shutdown.

```text
no-auto-down enp0s0
auto enp0s0
iface enp0s0 inet dhcp
```

Interrupt autoboot on the serial console at 115200 baud. Run these commands at the U-Boot prompt, checking that all three transfers succeed before running `bootz`.

```text
setenv ipaddr 192.168.1.20
setenv serverip 192.168.1.10
setenv netmask 255.255.255.0
setenv ethact al_eth0
setenv ethprime al_eth0
tftpboot 0x08000000 ts5410/zImage
tftpboot 0x07000000 ts5410/alpine-ts5410dn.dtb
tftpboot 0x10000000 ts5410/initramfs-trixie-nfs.uImage
setenv initrd_high 0xffffffff
setenv bootargs console=ttyS0,115200 earlycon=uart8250,mmio32,0xfd883000 rdinit=/init
bootz 0x08000000 0x10000000 0x07000000
```

## Acknowledgments

[1000001101000’s work on Buffalo NAS devices](https://github.com/1000001101000/) inspired this project and provided its starting point.

Driver source adapted from [al_eth-standalone](https://github.com/mornepousse/al_eth-standalone/tree/2f0c081eb8d9a2ab11489b2d194b8e33c8c429ff).
