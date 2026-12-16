# ARM32 storage beyond 16 TiB
See the [4 KiB kernel-only storage control](direct4k.md) for the stock Debian ABI experiment.

## Debian NFS from the working RAID10 boot image

Use the project kernel configuration with 16 KiB pages and four CPUs.
The four-core limit keeps the ARM highmem fixmap within its reserved
range. The input is the trusted local RAID10 ramdisk containing the
site-specific DHCP script and NFS server. Override its path with
`BASELINE_INITRD`. The output contains your local boot settings.

For the tested trixie export, rebuild libacl first. Its original ELF
segments overlap on 16 KiB pages. The optional hook bind-mounts the
replacement from tmpfs over the trixie library for this boot and checks
systemd before switch_root. Omit BASELINE_ACL on compatible exports to
replace only the Ethernet module in the ramdisk.

```sh
mkdir -p output/lpae16
curl -fL https://deb.debian.org/debian/pool/main/a/acl/acl_2.3.2.orig.tar.xz -o output/lpae16/acl.tar.xz
curl -fL https://deb.debian.org/debian/pool/main/a/attr/libattr1-dev_2.5.2-3_armhf.deb -o output/lpae16/attr.deb
experiments/baseline-acl.sh
BASELINE_ACL=$PWD/output/lpae16/libacl.so.1 experiments/build-kernel.sh baseline16
sudo install -d /srv/tftp/ts5410-baseline16
sudo install -m 644 output/lpae16/boot-baseline16/* /srv/tftp/ts5410-baseline16/
cat experiments/baseline16.uboot
```

Paste the commands at U-Boot, checking each transfer before bootz.
This boots normal Debian services. They may assemble arrays and write
to disks. The earlier read-only diagnostic protections do not apply.

See [hardware results](RESULTS.md) for completed tests and build hashes.
The first target is 16 KiB kernel pages for a nominal 64 TiB address
range. ARM32 has 32 bits of page index. The pinned kernel uses
`ULONG_MAX << PAGE_SHIFT` with a cast to loff_t in include/linux/fs.h,
so keep tests below the exact upper boundary.

[Bootlin's article](https://bootlin.com/blog/large-page-support-for-nas-systems-on-32-bit-arm/)
describes grouping multiple hardware mappings per kernel page. At
e1a93c191830, arch/arm/Kconfig selects only HAVE_PAGE_SIZE_4KB.
The TS5410DN configuration enables ARM_LPAE. The article's worked example covers two-level tables. The experimental
[patch](arm-lpae-16k.patch) targets the three-level tables on this board.
It keeps 128 Linux PTEs at the start of each 16 KiB allocation. A table
of 512 hardware descriptors starts at offset 0x3000. Each valid PTE
maps four consecutive 4 KiB frames. The TLB operations step by 4 KiB.
The assembly startup tables retain their original 4 KiB layout.

Only the diagnostic build applies this patch. Keep the 4 KiB kernel for
normal service. Do not mount data volumes with the experimental kernel.

## Check boot compatibility first

Run from the repository root with Python 3, GNU binutils, gzip and cpio.
Use a trusted local build. The first 64 bytes are the U-Boot header.

```bash
image=output/20261215T224506Z/initramfs-trixie-nfs.uImage
binary=$(mktemp)
tail -c +65 "$image" | gzip -dc | cpio -i --to-stdout bin/busybox > "$binary"
python3 experiments/check-pages.py 4 "$binary"
python3 experiments/check-pages.py 16 "$binary"
rm -f "$binary"
```

This build passes at 4 KiB. Its writable segment starts at 0x1454d4
with file offset 0x1344d4. The difference is 0x11000, which fails the
alignment requirement at 8, 16, 32 and 64 KiB. The separate local
raid10-test/rootfs/bin/busybox passes at 16 KiB.

Check a mounted Debian NFS root with
`python3 experiments/check-pages.py 16 /path/to/rootfs`.
The script skips symlinks. Exit 1 flags offset mismatches or shared
segment pages for review. Exit 2 means no matching files or invalid
arguments. A clean scan cannot verify runtime mmap assumptions.

## Before testing storage

1. Build a compatible static BusyBox and check the Debian loader, libraries
   and programs. Keep the 4 KiB boot artifacts available for recovery.
2. Pass the isolated boot test below, then validate a storage-enabled
   build with a separate compatible root and verify `getconf PAGESIZE`
   reports 16384. Check the Ethernet driver and DMA paths before NFS use.
3. On disposable storage only, verify distinct data below and above
   16 TiB and at the corresponding low offsets after remount and reboot.
   Check for aliasing and kernel errors before considering real arrays.

## TS5410DN capacity and isolated boot probe

Four 14 TB drives give about 25.47 TiB in RAID10 or 38.20 TiB in
RAID5 before overhead. The latter exceeds the 32 TiB range of 8 KiB
pages. Use 16 KiB as the target for both layouts.

Build a standalone diagnostic ramdisk from the repository root with
dpkg-deb, Python 3, cpio, gzip, mkimage (u-boot-tools), qemu-arm
(qemu-user), the arm-linux-gnueabihf GCC and binutils toolchain, static
armhf libc development files and the usual kernel build dependencies
(make, host GCC, flex, bison, bc, libssl-dev and libelf-dev).

```bash
./experiments/build-probe.sh "$HOME/src/ts5410-repro/vendor/busybox/busybox-static-armhf.deb"
./experiments/build-kernel.sh
```

The tested package is Ubuntu busybox-static armhf 1:1.37.0-7ubuntu1,
SHA256 33b2b2eba2c18579e3b25ad7185f952f8c8fbe439741d2383ffb43743c674785.
For a serial-console lab boot, use output/page-probe.uImage as the
ramdisk with a matching kernel and DTB. It starts an unauthenticated
local shell and prints AT_PAGESZ. Expect 4096 on the baseline and
16384 after the kernel port. The kernel build uses a dedicated checkout in `output/lpae16/linux`.
Start with a fresh `output/lpae16` directory when changing the patch or
the board overlay. The script runs the compiled PTE routine from proc-v7.o
under qemu-arm. That covers descriptor generation, including addresses
above 4 GiB. It cannot exercise the hardware walker or TLBs.

### Serial boot test

The three files and SHA256SUMS are in `output/lpae16/boot/`. Use a
separate `ts5410/probe16/` TFTP directory. Use the network settings from
the [normal boot instructions](../README.md) and stop if any transfer
fails. These commands are for one boot. Leave the saved environment alone.

```text
tftpboot 0x08000000 ts5410/probe16/zImage
tftpboot 0x07000000 ts5410/probe16/alpine-ts5410dn.dtb
tftpboot 0x10000000 ts5410/probe16/page-probe.uImage
setenv initrd_high 0xffffffff
setenv bootargs console=ttyS0,115200 earlycon=uart8250,mmio32,0xfd883000 rdinit=/init
bootz 0x08000000 0x10000000 0x07000000
```

Look for `AT_PAGESZ = 16384` **and** `PASS: subpages, copy-on-write and
mmap2 offsets`. The test writes to anonymous memory and a temporary file
in the ramdisk. The probe configuration omits block devices, networking
and legacy kuser helpers. Keep the complete serial log, including any
early exceptions. A successful boot does not verify large arrays.

A scan of the local Trixie armhf NFS root under /usr/{bin,sbin,lib}
flagged 24 of 967 ARM files, including grep and libacl.so.1.1.2302.
libsystemd-shared requires libacl.so.1. Resolve the flagged mappings
before relying on NFS boot. Keep the existing root intact during tests.

## 40 TiB loop device test

The TS5410DN booted the memory probe with all four CPUs online and
AT_PAGESZ 16384. The 100-run loop completed without a reported failure.
This verifies the tested memory operations only.

For the next test, build the separate loop profile. It enables the Linux
block layer and loop driver and leaves SATA, SCSI, MD and networking off.

```bash
./experiments/build-probe.sh "$HOME/src/ts5410-repro/vendor/busybox/busybox-static-armhf.deb" loop
./experiments/build-kernel.sh loop
(cd output/lpae16/boot-loop && sha256sum -c SHA256SUMS)
```

Copy the three boot files in `output/lpae16/boot-loop/` to a separate
`ts5410-loop/` directory on the TFTP server. With the same U-Boot
network settings as the memory test, run each transfer and verify success
before booting.

```text
tftpboot 0x08000000 ts5410-loop/zImage
tftpboot 0x07000000 ts5410-loop/alpine-ts5410dn.dtb
tftpboot 0x10000000 ts5410-loop/loop-probe.uImage
setenv initrd_high 0xffffffff
setenv bootargs console=ttyS0,115200 earlycon=uart8250,mmio32,0xfd883000 rdinit=/init
bootz 0x08000000 0x10000000 0x07000000
```

The ramdisk mounts a 32 MiB tmpfs and creates an unlinked sparse file
with a 40 TiB logical size. The test claims loop0 exclusively, checks
capacity and writes 11 pages with distinct patterns including the low
offsets that a 16 TiB wrap would hit. After flushing and invalidating the
block cache it verifies every byte via both the file and the device.
Closing the descriptors releases the loop mapping and file.

Look for `PASS: 40 TiB RAM loop, distinct data across 16 and 32 TiB`.
Save the serial log on failure. Repeat with `/bin/probe-loop` in the
diagnostic shell. This test cannot establish SATA DMA correctness,
filesystem behavior, RAID integrity or persistence across power cycles.

### Restart from the loop probe

At the diagnostic shell, run `reset-nas` to sync and trigger an immediate
SP805 watchdog reset using the TS5410DN register sequence. This skips
normal shutdown. Use it only in the RAM-only loop test. The loop kernel
enables /dev/mem for this purpose, so restrict physical console access.
The original memory-only probe lacks /dev/mem and cannot use this helper.

## 40 TiB ext4 test

Build on a Linux host with Python 3 and e2fsprogs (tested with 1.47.2),
in addition to the probe dependencies above. The host needs a tmpfs
implementation capable of a 40 TiB sparse memfd. Only allocated blocks
consume RAM. The image generator operates on an anonymous memory file.

```bash
./experiments/build-probe.sh "$HOME/src/ts5410-repro/vendor/busybox/busybox-static-armhf.deb" ext4
./experiments/build-kernel.sh ext4
(cd output/lpae16/boot-ext4 && sha256sum -c SHA256SUMS)
```

The journaled filesystem uses 4 KiB blocks, 64-bit addressing and 64 KiB
bigalloc clusters to keep the metadata small. A 4 KiB ext4 block limits
the size of one extent-based file to just under 16 TiB (see ext4_max_size
in fs/ext4/super.c). Three separate files start 512 MiB above 0, 16 and
32 TiB on the device. The image generator places the extents with debugfs,
reconciles allocation metadata with e2fsck and requires a clean second pass.

Copy all three files from `output/lpae16/boot-ext4/` into the TFTP
directory below. With networking set as in the previous tests, check
each transfer before booting. Keep the normal boot environment unchanged.

```text
tftpboot 0x08000000 ts5410-experiment/zImage
tftpboot 0x07000000 ts5410-experiment/alpine-ts5410dn.dtb
tftpboot 0x10000000 ts5410-experiment/ext4-probe.uImage
setenv initrd_high 0xffffffff
setenv bootargs console=ttyS0,115200 earlycon=uart8250,mmio32,0xfd883000 rdinit=/init
bootz 0x08000000 0x10000000 0x07000000
```

The probe reconstructs the image on 128 MiB tmpfs, attaches loop0, checks
the initial data, overwrites each file and creates a fourth file. After
fsync and unmount it flushes the block cache, verifies the three raw
locations in the backing file, mounts read-only and checks all four files.
Expect `PASS: 40 TiB ext4, raw offsets and read-only remount`. Repeat
with `/bin/probe-ext4` after success. On failure capture the serial log
and dmesg. The shell includes `reset-nas`. No physical disks are involved.
This covers selected extents and a clean remount. It does not test a
full filesystem, crash recovery, other allocation layouts or real RAID.

## Four-member RAID5 test

Build with the ext4 test dependencies. Use this profile only in the
dedicated RAM-only diagnostic environment. It creates md0 via sysfs
and attaches four fresh 14,000,000,000,000-byte sparse tmpfs files
through loop0 to loop3. The kernel omits SATA, SCSI, NVMe, MD
autodetection and networking. The backing files share a 512 MiB tmpfs.

```bash
./experiments/build-probe.sh "$HOME/src/ts5410-repro/vendor/busybox/busybox-static-armhf.deb" raid5
./experiments/build-kernel.sh raid5
python3 experiments/test-raid5.py
(cd output/lpae16/boot-raid5 && sha256sum -c SHA256SUMS)
```

Copy the three boot files from `output/lpae16/boot-raid5/` to
`ts5410-experiment/` on the TFTP server. With networking configured
as for ext4, check all three transfers before booting.

```text
tftpboot 0x08000000 ts5410-experiment/zImage
tftpboot 0x07000000 ts5410-experiment/alpine-ts5410dn.dtb
tftpboot 0x10000000 ts5410-experiment/raid5-probe.uImage
setenv initrd_high 0xffffffff
setenv bootargs console=ttyS0,115200 earlycon=uart8250,mmio32,0xfd883000 rdinit=/init
bootz 0x08000000 0x10000000 0x07000000
```

The test uses left-symmetric layout, 64 KiB chunks and no persistent
MD metadata. It skips initial resync because the four fresh files read
as zero everywhere. Never assume that property for existing disks.
Rounding members down to whole chunks gives 41,999,999,827,968 bytes.
The program seeds a 38 TiB ext4 filesystem via md0, writes patterns
to the final four stripes outside the filesystem, then tests file writes
and a clean read-only remount as in the standalone ext4 probe.

After stopping MD, the probe reads each member file independently.
It checks data placement and XOR parity at the three ext4 offsets and
throughout the four final stripes, covering all parity positions. Expect
`PASS: 4 x 14 TB RAID5, 38 TiB ext4 remount and member parity`.
On failure save the serial log, `cat /proc/mdstat` and `dmesg | tail -80`.
The probe attempts cleanup even on error, so mdstat may be empty.
Use `reset-nas` to return to U-Boot.

The host test runs the compiled checker on synthetic stripes, injects a
parity error and verifies the packed filesystem with e2fsck and debugfs.
It also reconstructs synthetic data from three members for each missing
slot and tests the ARM read verifier with good and corrupted input.
Only a board run exercises the actual kernel MD path.

### Degraded RAID5 reads

Run `/bin/probe-raid5 --degraded` for the read-only test. The initial
healthy pass is a prerequisite. The probe retains all four RAM-backed
loop devices and reassembles md0 read-only four times. Each assembly
omits one different member and keeps the original slot numbers. Before
mounting, the probe checks the missing member, degraded count, read-only
flag and full array capacity.

Each pass reads the four ext4 files with journal replay disabled. After
unmounting and flushing the block cache it verifies the three raw offsets
and every data chunk in the final four stripes. Each omitted member held
three 64 KiB data chunks and one parity chunk there. MD stops between
assemblies. A final independent check covers the same data and parity
samples on the member files.

Expect four missing-member passes followed by
`PASS: all four degraded RAID5 positions and final parity`.
Run `/bin/probe-raid5 --degraded` to repeat with fresh members, or
`/bin/probe-raid5` for the healthy baseline only. This simulates a
missing drive at clean assembly. Live failure, degraded writes, rebuilds,
persistent metadata and physical drives remain outside this test.

### Concurrent degraded writes and replacement recovery

The current RAID5 ramdisk automatically runs `/bin/probe-raid5 --parallel`.
Use the RAID5 build and TFTP instructions above. For an existing degraded
v2 installation only raid5-probe.uImage changed. Run only on the dedicated
diagnostic kernel. The probe creates two volatile arrays without MD
superblocks, using anonymous files on tmpfs. The loop-control device
allocates the four additional loop devices on demand.

* md0 uses three sparse 14 TB members with slot 0 missing. The probe
  seeds the 38 TiB image through the degraded array. All three mapped
  test blocks belong to the absent slot, so the writes depend on parity.
* md1 starts with three 32 MiB members and a missing slot 3. The probe
  writes known patterns across the entire 96 MiB logical device, stops
  the array, and attaches an unused, blank loop7 at slot 3. Setting
  recovery_start to sector zero requests reconstruction of the entire
  replacement. This is a cold replacement after a clean stop.

The probe limits md1 recovery to 4096 KiB/s to allow time for overlap.
While the MD kernel thread recovers md1, userspace writes the ext4 files
on md0 and verifies them after a read-only remount. The probe checks for
recovery before and after the ext4 exercise. It stops md0, independently
XORs the surviving member blocks, reassembles read-only and checks the
files, high offsets and four final stripes again.

For md1 the probe requires completed recovery, zero degraded members
and the replacement in sync. After stopping MD it verifies all 128 MiB
of physical member contents, including the rotating parity blocks.
The combined pass requires both checks and observed overlap.

```text
PASS: degraded writes, survivor XOR and fresh 38 TiB ext4 reads
PASS: full 32 MiB replacement rebuild, all data and parity verified
PASS: concurrent degraded writes and RAID5 rebuild
```

Save the serial output and `cat /proc/mdstat` after completion. A missing
combined pass can indicate a timing issue even when the data checks pass.
This does not exercise a 14 TB rebuild, persistent metadata, physical
drive removal, SATA or power loss.

## Physical SATA read test

Use the four test disks. This profile enables the internal PCI host,
Alpine MSI, AHCI and SCSI disks. MD and networking are disabled.
The probe opens /dev/sda through /dev/sdd read-only, sets and checks
BLKROSET/BLKROGET on each whole disk, and compares 64 KiB direct and
buffered reads at the start, aligned midpoint and end. It skips reads on
any disk that fails the read-only check. No array assembly, mounts or disk
writes are requested. The diagnostic shell has root privileges.

Build from the repository root and stage separately from the RAM probes.

```sh
./experiments/build-probe.sh /absolute/path/to/busybox-static-armhf.deb sata
./experiments/build-kernel.sh sata
(cd output/lpae16/boot-sata && sha256sum -c SHA256SUMS)
sudo mkdir -p /srv/tftp/ts5410-sata
sudo cp output/lpae16/boot-sata/* /srv/tftp/ts5410-sata/
```

With the usual U-Boot network settings, verify all three transfers before booting.

```
tftpboot 0x08000000 ts5410-sata/zImage
tftpboot 0x07000000 ts5410-sata/alpine-ts5410dn.dtb
tftpboot 0x10000000 ts5410-sata/sata-probe.uImage
setenv initrd_high 0xffffffff
setenv bootargs console=ttyS0,115200 earlycon=uart8250,mmio32,0xfd883000 rdinit=/init
bootz 0x08000000 0x10000000 0x07000000
```

Capture the serial log and `cat /proc/partitions`. If disk discovery
finishes late, rerun `/bin/probe-sata`. Expect four capacities and
`PASS: direct and buffered reads on four read-only disks`. Agreement
checks the two read paths at sampled offsets only. Use `reset-nas` to exit.

## Physical RAID5 scratch rebuild

Only use this on the four disposable TS5410DN test drives. This profile
enables SATA, loop devices and MD RAID5. MD autodetection is disabled.
It leaves the existing RAID10 partitions unassembled. Boot runs only
the memory probe and a read-only disk preflight.

```sh
./experiments/build-probe.sh /absolute/path/to/busybox-static-armhf.deb rebuild
./experiments/build-kernel.sh rebuild
(cd output/lpae16/boot-rebuild && sha256sum -c SHA256SUMS)
sudo mkdir -p /srv/tftp/ts5410-rebuild
sudo cp output/lpae16/boot-rebuild/* /srv/tftp/ts5410-rebuild/
```

With the usual U-Boot network settings, check each transfer before booting.

```
tftpboot 0x08000000 ts5410-rebuild/zImage
tftpboot 0x07000000 ts5410-rebuild/alpine-ts5410dn.dtb
tftpboot 0x10000000 ts5410-rebuild/rebuild-probe.uImage
setenv initrd_high 0xffffffff
setenv bootargs console=ttyS0,115200 earlycon=uart8250,mmio32,0xfd883000 rdinit=/init
bootz 0x08000000 0x10000000 0x07000000
```

The read-only search checks each disk independently in 32 MiB steps
from 1 GiB up to but excluding 150 GiB,
excluding the previously rejected 100 GiB position. It skips a candidate
on nonzero data and stops on a short read or I/O error. Partition 3 starts
at sector 314574848. Zero contents alone cannot prove ownership. Use only
with this known scratch layout.

After both probes pass, run the exact command printed by the probe
(`/bin/probe-rebuild --write-mib A B C D` with offsets in MiB for
sda, sdb, sdc and sdd in that order).
This **writes 32 MiB per disk**. If the range has changed the command
aborts without selecting a different location. Check `cat /proc/mdstat`
afterwards.

The command repeats the geometry and all-zero checks before mapping four
size-limited loop devices. It writes 96 MiB degraded on md1, rebuilds
loop7, stops md1, flushes caches and checks data and rotating parity
across all 128 MiB. On success it restores and checks the original zeros.
If interrupted or unsuccessful, test patterns may remain. Save the log
and stop there. A subsequent preflight refuses nonzero ranges. This test
does not exercise persistent MD metadata or a full 14 TB member rebuild.

## 16 KiB Debian NFS diagnostic

Keep the three files together. The scratch rebuild kernel has networking
and modules disabled. The original ts5410 ramdisk uses a 4 KiB BusyBox
and a driver built for a different kernel. Mixing these prevents NFS boot.

Use an initialized output/lpae16/linux source tree from the probe build.
This lab profile assumes the existing Trixie armhf export at
192.168.0.141:/ (NFSv4.2), the NAS at 192.168.0.170/24 on eth0 and the
dactron account with one authorized Ed25519 key. Connect the 10 GbE port
on the trusted lab LAN. Keep the known-good boot directory unchanged.

```bash
bb=/path/to/16k-compatible/static/armhf/busybox
./experiments/test-nfs.sh /srv/nfs/ts5410-trixie-armhf "$bb"
./experiments/build-nfs.sh
./experiments/pack-nfs.sh "$bb" "$HOME/.ssh/id_ed25519.pub"
(cd output/lpae16/boot-nfs && sha256sum -c SHA256SUMS)
sudo mkdir -p /srv/tftp/ts5410-nfs16
sudo cp output/lpae16/boot-nfs/* /srv/tftp/ts5410-nfs16/
```

U-Boot settings are temporary. Stop if any transfer fails.

```
setenv ipaddr 192.168.0.170
setenv serverip 192.168.0.141
setenv netmask 255.255.255.0
setenv ethact al_eth0
setenv ethprime al_eth0
tftpboot 0x08000000 ts5410-nfs16/zImage
tftpboot 0x07000000 ts5410-nfs16/alpine-ts5410dn.dtb
tftpboot 0x10000000 ts5410-nfs16/initramfs-trixie-nfs.uImage
setenv initrd_high 0xffffffff
setenv bootargs console=ttyS0,115200 earlyprintk ignore_loglevel initcall_debug rdinit=/init
bootz 0x08000000 0x10000000 0x07000000
```

The debug kernel writes directly to Alpine UART0 at 0xfd883000 before
the normal console is available. The decompressor prints
`Uncompressing Linux...` and `done, booting the kernel.` The trace patch
temporarily instruments the kernel source during this build. Build this
profile separately from other profiles that share the same source tree.

| Marker | Stage reached |
| --- | --- |
| K | ARM kernel entry, before CPU lookup and MMU setup |
| M | Virtual execution in __mmap_switched |
| C | BSS cleared, about to enter start_kernel |
| TS5410 setup messages | ARM setup_arch, machine description and early option parsing |

Capture the last character even if it is on a line by itself.
The setup messages may repeat when printk replays its buffer.
The direct UART trace is specific to this NAS.

The initramfs retains PID 1 and a serial recovery shell. It checks memory,
sets sda through sdd read-only and verifies partition 3 inherits that state.
It brings up the matching Ethernet driver, mounts the existing Debian export
read-only and uses OverlayFS with a temporary RAM upper layer. In a chroot,
Debian getconf must report 16384 before mdadm examines the four partitions.
No array assembly or filesystem creation is requested. The root serial
shell and /dev/mem are for supervised lab use only.

The SSH daemon uses the existing Debian host key, listens on the NAS IP
and accepts public-key authentication for dactron only. It starts only
when the packaged public key matches the export's authorized_keys exactly.
Use `ssh dactron@192.168.0.170` and check `getconf PAGESIZE` and
`cat /proc/mdstat`. Save the serial log. Use `exit` at the Debian serial
prompt to return to the initramfs, then `reset-nas` to reboot.

This is a diagnostic subset. The serial shell puts BusyBox grep, find,
xargs and hostname first in PATH. Debian systemd and fio still need
compatible libraries. The ELF and qemu-user checks cannot establish
hardware Ethernet, NFS, SSH or page-size behavior.
