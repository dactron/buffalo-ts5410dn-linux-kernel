# Buffalo TS5410DN kernel build

Requires Linux with `flock` (util-linux), Docker, and internet access.

1. The default NFS server is `192.168.1.10`. If yours differs, update both occurrences in [initramfs/rootfs/init](initramfs/rootfs/init) before building.
2. From the repository root, run `./docker-build.sh`.

The build writes four files to `output/<UTC timestamp>/`.

- `zImage` — ARM Linux kernel
- `alpine-ts5410dn.dtb` — device tree
- `initramfs-trixie-nfs.uImage` — U-Boot ramdisk for a separate Debian NFS root
- `al_eth.ko` — Ethernet module, also included in the ramdisk

The first three files are used for network boot. The `work/` subdirectory contains intermediate build files.

Run `./cleanup.sh` to remove the `work/` directories from all timestamped builds, including failed builds. It keeps the four output files and Docker cache.

## Boot over TFTP with U-Boot

Copy `zImage`, `alpine-ts5410dn.dtb`, and `initramfs-trixie-nfs.uImage` from the same build into `ts5410/` under your TFTP root.

This example uses `192.168.1.20` for the NAS and `192.168.1.10` for both TFTP and NFS. Adjust the addresses and netmask for your network. The initramfs obtains a fresh DHCP lease and mounts the Debian root from the NFS address configured **before building**.

Connect the network cable to the TS5410DN’s **10 GbE port**. U-Boot calls this interface `al_eth0`. The commands below select it as the active and preferred interface for TFTP. Linux uses `eth0` for DHCP and NFS.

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
