# TS5410DN hardware results

Recorded from the operator's serial logs, 16 December 2026 UTC. Linux
7.4.0-rc6+, ARMv7 LPAE, four CPUs online, 4 GiB RAM, 262144 Linux pages.
All tested builds reported AT_PAGESZ 16384.

| Test | Result |
| --- | --- |
| Memory probe | Boot test and 100 additional runs passed subpage, copy-on-write and mmap2 checks. |
| 40 TiB RAM loop | Boot test and 20 additional runs passed. The kernel reported 85899345920 sectors. All 11 patterns survived cache flush and readback via the loop device and backing file, including offsets across 16 and 32 TiB. |
| Kernel log filters | No matching faults reported. The memory filter matched the word “default”. Some loop capacity messages interleaved with serial output. |
| Watchdog | Operator confirmed that reset-nas restarted the board. |

The loop test used volatile storage. The memory and loop tests alone do not establish ext4,
MD, SATA, DMA, power-loss recovery or long-term reliability. No physical
array was used.

## Local build SHA-256 values

These identify the archived builds. The serial transfers matched the file
sizes. The board did not independently verify SHA-256.

```
Memory probe
be2f21597e3e2b3ef2d3288cbba5f0d8dc076335ca7fca2c52d6113f973f27cd  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
41ef771e11b133ca8696f461825b7f0d0ab966c901f7bb3e952ffb53c8151bc5  page-probe.uImage
Loop probe with reset-nas
0a261fc7bf59abfce99852dc69332022ffb1a284ba19af651fd590a260288fde  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
910015441e76719b2321fb6b9b52c85ec9d5c54b18876597082ba127ca57e3d9  loop-probe.uImage
```

## 40 TiB ext4, first hardware boot

The memory check passed. The loop mapping reached 85899345920 sectors.
The first read-write mount failed at probe-ext4.c line 108 with EBUSY
(errno 16) and “Can't open blockdev”. No ext4 writes or remount checks
ran. The probe held a writable loop descriptor while the filesystem
requested restricted writes. CONFIG_BLK_DEV_WRITE_MOUNTED was disabled.

The v2 ramdisk opens a read-only handle before closing the setup writer
to keep the autoclearing loop attached.

```
329b57ab877c2ac86f3c951323dec1e939a7bacc5cd608c3ae919f6b1ec21690  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
061e2917e084e46ef9c99f57f75e1c318278526d52769daf571851b9a42d2169  ext4-probe.uImage
v2 replacement ramdisk
ea3cdabe0d52a71a45669e173152c443a9bd22e178097d0cb2a4360353b84a30  ext4-probe.uImage
```

## 40 TiB ext4 v2, hardware pass

One boot passed with the same kernel and DTB and the 2053680-byte v2
ramdisk. AT_PAGESZ was 16384. The memory probe passed. Linux mounted
loop0 read-write in ordered mode with 4 KiB ext4 blocks and 64 KiB
bigalloc clusters. The probe overwrote three files, created a fourth,
synced each file, unmounted and flushed the block cache.

| Position on the virtual device | Verified byte offset |
| --- | ---: |
| 512 MiB | 536870912 |
| 16 TiB + 512 MiB | 17592722915328 |
| 32 TiB + 512 MiB | 35184908959744 |

The backing file contained the expected distinct patterns at all three
offsets. The same filesystem (ed3f5de0-e809-447a-a300-180c24b63a7a)
mounted read-only, all four files verified and the final unmount succeeded.

```text
PASS: 40 TiB ext4, raw offsets and read-only remount
```

All 10 additional runs of `/bin/probe-ext4` passed during the same boot,
for 11 successful v2 runs in total. Each run reconstructed the sparse
image from scratch, verified all three raw offsets and read all four
files after a read-only remount. No ext4 errors appeared in the supplied
serial output.

This covers selected extents on a sparse RAM-backed image and a clean
remount. Physical disks, MD RAID and persistence across resets remain untested.

## RAID5 preparation (host only)

The 16 KiB RAID5 build passed the PTE test. Under qemu-arm the member
checker accepted synthetic stripes and rejected a single corrupted parity
byte. The reconstructed 38 TiB image passed e2fsck and all three debugfs
seed reads.

```
2fc8db7037fa1a243fd4aebfe65c73f52bcb20e57a8f93b2a09022dd3a6e59e2  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
9e5941b268330e2b52c83df75539bfda1902dfe3e435b30550310d1e52aa769e  raid5-probe.uImage
```

## RAID5 hardware boot and repeat tests

The TS5410DN reported AT_PAGESZ 16384. Linux MD activated all four
14 TB RAM-backed loop members using RAID5 layout 2. The array exposed
82031249664 sectors (41999999827968 bytes). The 38 TiB ext4 filesystem
mounted read-write, then unmounted. The probe verified md0 offsets
536870912, 17592722915328 and 35184908959744, mounted read-only, checked
all four files and unmounted again. After md0 stopped, independent member
reads confirmed sampled data placement and XOR parity at those offsets
and across the last four stripes.

```text
PASS: 4 x 14 TB RAID5, 38 TiB ext4 remount and member parity
```

MD logged a legacy async del_gendisk deprecation warning during array
creation. The probe used sysfs directly. No mdadm binary was involved.

All 10 additional runs passed during the same boot, bringing the total
to 11. Each run activated four members, verified the three offsets,
remounted ext4 read-only, stopped md0 and passed the independent parity
checks. After run 10, `/proc/mdstat` listed no active arrays and no unused
devices. The two messages about 14 suppressed callbacks came from the
rate-limited capacity-change log in `block/genhd.c`.

These runs did not exercise degraded reads, rebuilds, persistent
metadata, physical SATA or recovery after power loss.

## Degraded RAID5 preparation (host only)

The kernel and DTB matched the healthy RAID5 build byte for byte.
The ARM read checker passed four synthetic reconstructions, each using
three members, and rejected an injected bad byte in each case. The parity
corruption test and packed 38 TiB filesystem checks passed again.
Actual degraded MD assemblies await the NAS serial log.

Replacement ramdisk (2040605 bytes)

```
ceb673686891702dd9b64db5515f1846d7fd3a606f7a6309292311cb683efc34  raid5-probe.uImage
```

## Degraded RAID5 first boot and retry

Both attempts mounted the healthy array, verified the three offsets,
remounted ext4 read-only and logged md0 stopped. Both then failed the
probe's post-stop sysfs disappearance check at line 104 with errno 38.
The retry loop stopped on iteration 1. No degraded assembly ran.
Afterward mdstat showed no active array, /mnt was unmounted and the
operator's kernel error filter returned no matches.

The old check ignored usleep errors and could report stale errno.
The ARM kernel includes sys_access but omits legacy 32-bit time calls.
The log does not isolate which call set errno. Version 2 relies on
md_alloc flushing pending deletion work before reassembly and reads
each remaining member's sysfs slot. It requires ENOENT for the omitted
slot. The four synthetic reconstruction tests, corruption checks and
packed filesystem checks passed again.

Replacement ramdisk (2040240 bytes)

```
bfdbb228bfee669d7a52356276c0c917700efee4036c165ea54b577f335d0ca2  raid5-probe.uImage
```

## Degraded RAID5 v2 hardware pass

One TS5410DN boot passed the healthy baseline followed by four clean
read-only assemblies. Each omitted a different loop device (0 through 3).
MD reported three of four members active each time. The probe checked
the remaining slots, read-only status and full 41999999827968-byte capacity.

All four assemblies passed the ext4 file reads with journal replay disabled,
raw reads across 16 and 32 TiB and reconstruction checks in the final four
stripes. MD stopped after each pass. The independent final parity check passed.

```text
PASS: all four degraded RAID5 positions and final parity
```

Each degraded assembly logged a read-only superblock update warning.
In the pinned drivers/md/md.c, md_update_sb logs and returns before
writing when MD is read-only. This RAM-only probe uses no persistent MD
metadata. It does not test live drive failure, degraded writes, replacement
or rebuild, physical disks or power-loss recovery.

### Five repeat runs on the same boot

All five additional healthy baselines, 20 degraded assemblies and five
final parity checks passed. Including the automatic run, v2 completed
six cycles and 24 degraded read-only assemblies, six per omitted slot.
Each cycle used fresh RAM-backed members.

After run five, /proc/mdstat listed no active arrays or unused devices.
MemAvailable was 3943680 kB and Dirty and Writeback were both zero.
The supplied dmesg filter returned no matches. The serial log still showed
the read-only MD and legacy deletion messages described above.

## Parallel probe preparation (host only)

The ARM verifier under qemu-arm accepted a synthetic 32 MiB replacement
and checked all four 32 MiB member images. It rejected a blank replacement
and a corrupted final byte. The independent three-member XOR check
detected injected corruption at the 32 TiB + 512 MiB sample. Earlier
synthetic degraded reads, PTE checks, e2fsck and seed reads passed again.
The RAID5 kernel and DTB were unchanged.

Replacement ramdisk (2044771 bytes)

```
003ddb14abe6e60347ac8adec59636bfab0f5160f62716f29c3c2b156a62a18a  raid5-probe.uImage
```

## TS5410DN concurrent RAID5 hardware results

The 16 KiB memory probe passed. All six RAM-backed parallel runs passed
on one boot (automatic run plus five repeats of `probe-raid5 --parallel`).
Each run observed md1 recovery both before and after the md0 ext4 exercise.

- md0 started without loop0 and reported 41,999,999,827,968 bytes.
  Degraded writes to 38 TiB ext4 passed at 512 MiB past each of 0, 16
  and 32 TiB. Survivor XOR and reads after fresh read-only assembly passed.
- md1 wrote 96 MiB degraded with loop7 still blank. MD rebuilt the entire
  32 MiB replacement. All data and parity checks passed on this separate
  array. Physical drives and a full 14 TB rebuild remain untested.

After the final run, /proc/mdstat showed no active arrays or unused devices.
MemAvailable was 3,937,648 kB with zero Dirty and Writeback. The console
error filter returned no matches. MD still reported the async del_gendisk
deprecation and skipped superblock updates on read-only md0. The kernel
rate-limited capacity messages.

## Physical SATA probe build

The 16 KiB SATA kernel passed six transitions in all 128 PTE slots.
The ARM comparison routine under qemu-arm accepted matching sparse
14 TB files and rejected a mismatch in the last byte. The following board run covered disk
discovery, read-only ioctls and direct I/O.

```
afb63c3fd5769500016c4bedc9ef0d344d24c196ec28fc54fe3ebc5c9307da42  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
b59971d5a7aa88c4015d567b6ea43dd16da2f666679f16528c5f13a9a2d490d8  sata-probe.uImage
```

## TS5410DN physical SATA read results

One boot of the SATA image above passed the 16 KiB memory probe and
all 12 direct versus buffered 64 KiB comparisons. Each WDC WUH721414ALE6L4
on ata1 through ata4 negotiated 6 Gbps and reported 14,000,519,643,136
bytes (512-byte logical and 4096-byte physical sectors). The probe
confirmed read-only mode on sda through sdd and compared byte offsets
0, 7,000,259,821,568 and 14,000,519,577,600 on each.

Each disk exposed only partition 3 (13,515,095,023 KiB). IRQ 31 recorded
120 interrupts on controller 00:08.0. IRQ 32 recorded zero on 00:09.0
with ata5 through ata8 down. Interrupt errors were zero and the supplied
dmesg error filter returned no matches. MD was disabled. This run covered
sampled physical reads only. RAID10 remained unassembled.

## SATA geometry and physical rebuild preparation

The board reported partition 3 starting at sector 314574848 with length
27030190047 sectors on all four disks. All four whole disks reported
read-only mode after the SATA probe.

The rebuild kernel passed six transitions in all 128 PTE slots. Under
qemu-arm the 100 GiB scratch check ignored changes just outside the
32 MiB interval and rejected a corrupt final byte and a short read.
Synthetic RAID5 parity, rebuild and degraded tests passed again.
Physical writes and recovery await a board run.

```
4489796062c4c63d12aa05326044aab964e47b3de7dc5e7d6ec01a1edc8d5340  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
fe0fa3fbb681adab6b8c8d1c47cfa566ed8f9e626fc909ec26ccbf4572b3ae34  rebuild-probe.uImage
```

## Physical rebuild preflight and revised search

The board passed the memory test. The original read-only preflight
detected nonzero data within the 32 MiB range starting at 100 GiB on
sda. The comparison failed after a successful read. No MD array was
created and no disk writes were performed.

The revised ARM selector passed `python3 experiments/test-rebuild.py`
under qemu-arm with four sparse files, including a nonzero final byte,
changes outside the range, a changed selection, exclusion of 100 GiB and
a short read. Kernel and DTB hashes are unchanged. Physical recovery
remains untested.

```
cb7a43ee2a377fbe8c8ef7a32102d0dea291eb5f349978fc9143f40190abd6c5  rebuild-probe.uImage
```

## Shared offset scan on the TS5410DN

All four disks passed geometry checks. All 148 sampled whole GiB offsets
were rejected. The first nonzero block reported was on sdb at 3 GiB
and on sda for the other 147 candidates. The scan stopped each candidate
at its first mismatch. No disk writes or MD rebuild occurred.

The replacement selector checks up to 4767 aligned ranges per disk,
allowing different offsets. Under qemu-arm, test-rebuild.py selected
four distinct ranges and rejected changed data and a short read.
All 128 PTE slots passed. The kernel and DTB match the staged files.
The new selector and physical rebuild await a board run.

```
a48a9b9f4db42bb0047d85e20cd2b863e6aedc16ec2b74afafe9f957a3c8211d  rebuild-probe.uImage
```

## Independent SATA range scan

The board passed the 16 KiB memory and four geometry checks. The probe
found 32 MiB of zeros at 2688 MiB on sda. No tested candidate on sdb
qualified, so it stopped before scanning sdc or sdd. No writes or
rebuild occurred. The scan does not establish that all space is in use.

## 16 KiB NFS diagnostic build

The rebuild zImage lacks NET and MODULES. The ts5410 NFS ramdisk's
BusyBox has a LOAD segment at 0x1454d4 with file offset 0x1344d4 and
fails the 16 KiB check. The original 16-CPU kernel configuration exceeded
the ARM fixmap window. The dedicated Alpine build uses four CPUs.

The NFS image built with PAGE_SHIFT=14, networking, OverlayFS, NFSv4.2,
SATA, RAID10 and RAID456. MD autodetection is off. All 128 PTE slots
passed six transitions. al_eth.ko linked with no module dependencies.
Driver warnings include fallthrough, missing prototypes, unused functions
and a 3208-byte frame in al_serdes_25g_calc_eye_size.

The Trixie /usr scan flagged 24 of 976 ARM files. The diagnostic subset
passed 47 ELF layout checks. Under qemu-arm, Bash 5.2.37 and mdadm 4.4
ran and sshd accepted the key-only configuration. The packaged memory
test passed with QEMU's 4096-byte pages. The static BusyBox came from
the RAID10 lab initramfs tree (SHA256
911941f13fd42957875c1bf3d249346b1f08e981df84a2a66c51364149cdf0e0).
The extracted module matched the build. The packaged public key matched
the export. No private key was packaged.

Hardware Ethernet, Debian execution on 16 KiB pages, NFS and SSH
login still require a NAS boot. These hashes identify the local files.

```
b47842f0cf74b7b0d6de3d5a1ab8a3369ad806b93a5069fcaf416c03cae174a2  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
e9f5720b96c5746b63d24eb9291448fe351cb243dfcd7676ec578b2022c10d77  initramfs-trixie-nfs.uImage
```

## First NFS boot and UART trace build

U-Boot verified the initial ramdisk and printed `Starting kernel ...`
without any subsequent serial output. The three staged TFTP files matched
the original build hashes. The trace does not establish whether the CPU
stalled or the console was silent. There is no evidence of NFS or MD
activity on this boot.

Enabled Alpine UART0 decompressor output, earlyprintk and temporary K/M/C
markers. Verified the three printch calls in the linked ARM kernel and
the setup strings and decompressor banner. All 128 PTE slots passed six
transitions each. The two static ARM binaries passed the ELF layout
check. A new board log is needed to locate the failure.

```
7118f7e79e5498bc393abb2a1d22547d2765e3b3a3e85d4763f660e6fb1807f4  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
1b2922f6712a208c3ea0e3413948fc8f6ea9a640a12dd42beb6604b4da73b9e8  initramfs-trixie-nfs.uImage
```

## Debian NFS diagnostic on TS5410DN

Debug kernel #3 reached /init with four CPUs and 16384-byte pages.
The memory probe passed and all four disks and their third partitions
were read-only. No MD arrays were active. The module registered eth0,
eth1 and eth2. Opening eth0 failed at al_eth_mdiobus_setup with
"No PHY devices" before DHCP or the NFS mount. The reduced configuration
omitted the working build's built-in Aquantia PHY driver. The causal
link still needs verification on the board.

## Full project baseline with 16 KiB pages (host checks)

The config diff contained only page-size symbols and NR_CPUS (16 to 4).
All 128 PTE slots passed six transitions each. The DTB, BusyBox and
DHCP script matched the working RAID10 build byte for byte. The rebuilt
Ethernet module produced compiler fallthrough warnings. The original
trixie libacl had overlapping LOAD segments at 16 KiB. The replacement
passed ELF screening and systemd 257 printed its version under qemu-arm
using that library. Hardware boot, Ethernet and NFS remain unverified.

```
02ea04fbf20eb2242c8b4953832cc7691fc16c9676ba31926775ccb894d8572c  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
25a8d8320593b7877a83735dc75a2da51dc12bcbd4fbbecf925163cc8f23e916  initramfs-trixie-nfs.uImage
```

## TS5410DN baseline16 hardware boot

The AQR105 attached and negotiated 2.5 Gbps full duplex. DHCP succeeded,
Debian 13 booted over NFS, systemd 257 reached multi-user.target and
the operator confirmed UART login. The kernel reported 81920 bytes
for five per-CPU pages (16384 bytes per page). SSH service started.

The existing physical RAID10 assembled with four of four members and
54059849728 sectors (25.17 TiB). MD reported an unclean array and began
resync. Completion and filesystem integrity remain unverified.

The exported journal shows networking.service failed on loopback.
Debian ip could not load libelf.so.1 due to ELF segment alignment.
The initramfs DHCP path succeeded. Avoid restarting networking over NFS.

### Physical RAID10 during resync (UART)

Debian getconf PAGESIZE returned 16384. md0 exposed 27029924864 KiB
(25.17 TiB) across sda3 through sdd3 with metadata 1.2, 512 KiB chunks,
two near copies and [4/4] [UUUU]. At 4.5% MD reported 190606 KiB/s and
2255.9 minutes remaining. lsblk showed no mountpoint for md0. This
confirms device capacity only. Reads above 16 TiB remain to be tested
on the physical array. MemAvailable was 3.6 GiB with no swap.

Only networking.service was failed. The ARM loader dependency list for
/usr/sbin/ip includes both libelf.so.1 and libmnl.so.0. Both fail the
16 KiB ELF layout check. The journal reported libelf first.

### Physical RAID10 direct reads

blkid identified ext4 (raid10-test, 4096-byte blocks). Two O_DIRECT
reads from md0 each returned all 4194304 requested bytes. The first
started 1 MiB below 16 TiB and crossed the boundary. The second began
at 24 TiB. Both discarded output, so data identity and ext4 access at
those offsets remain unverified. SSH login worked despite the ip
loader failure.

## 4 KiB stock kernel control (host only)

The ARM checker under qemu-arm validated six offsets in a sparse file
and rejected a corrupted byte at each. The ARM image unpacker read back
the three ext4 seeds and the reconstructed 38 TiB image passed e2fsck -fn.
The original RAID5 synthetic parity, degraded and rebuild tests passed.
Host tests did not exercise MD, kernel direct I/O or ARM ext4 mounting.
Hardware results pending.

```
ad420c14904d529b2df3aabc8bffe322703776a233e84ecd3015ed19852f3957  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
39ca3eab16859dbf5db147441f948e963190850bafd1172d51d51657df7e536a  direct4k.uImage
```

## TS5410DN 4 KiB stock kernel control (hardware)

On the board, four sparse RAM-backed 14 TB members produced a
41,999,999,827,968-byte RAID5. Direct I/O, raw member offsets and parity
passed across the 16 and 32 TiB boundaries after reassembly. On a
fresh array, unpack and the three direct seed reads succeeded. The
read-only 38 TiB ext4 mount returned EFBIG as expected, with the
kernel reporting that the filesystem was too large to mount safely.
MD stopped. The control confirms high direct I/O on this board with
ordinary 4 KiB pages. It does not establish buffered I/O correctness.

## 4 KiB read-only window prototype (host only)

The full baseline configuration matched after olddefconfig. Verified
the linked window helpers and the unchanged device tree. The ARM
checker detected corruption at all six offsets. The unpacked 38 TiB
fixture passed e2fsck -fn, and debugfs confirmed that the three seed
files share the same low 32 bits of their physical block numbers.
Hardware mount and cache teardown still require a board run.

```
b31431f6d7881070a5eb0905b0b35c7771016b7051c7fed1a9c6a4e0cc57081e  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
826ddac89cafae976d0e4702b03907e626e2cdad9ebf5e604cb924324e09270a  ro4k.uImage
```

## TS5410DN 4 KiB read-only window prototype (hardware)

The ro4k boot probe passed on four sparse RAM-backed RAID5 members
(41,999,999,827,968 bytes). Direct I/O, member positions and parity
passed across 16 and 32 TiB. The read-only mount attempt on writable
md0 returned EFBIG as required.

On each of two read-only MD assemblies, the kernel verified three
independent buffer windows. The 38 TiB ext4 fixture mounted with
journal replay disabled. All three seed files matched at physical
filesystem offsets of 512 MiB, 16 TiB + 512 MiB and 32 TiB + 512 MiB.
Both unmounts completed and MD reported md0 stopped. MD logged that
it could not update a read-only array superblock on both assemblies.

This demonstrates read-only access to the marked image. It does not
test writable ext4, persistence, general metadata placement or high
file offsets within a single file.

## TS5410DN ro4k repeat test

The stop-on-failure loop reached iteration 10 and completed both
read-only passes. The last iteration also passed the direct I/O and
parity checks and rejected the writable-device control with EFBIG.
MD stopped with no active arrays or unused devices listed. MemAvailable
was 3,863,736 kB with zero Dirty and Writeback. The supplied log filter
showed no matches. A single memory snapshot cannot establish a leak rate.

## 4 KiB overwrite prototype (host only)

The build checked the slot inode locations and the internal journal
(blocks 262144 through 270335). The packed 38 TiB image passed e2fsck
and debugfs placement checks. Under qemu-arm the overwrite routine
updated three temporary files and rejected a second attempt with
unexpected seed bytes. Actual MD, journaling and remount checks remain
pending on the TS5410DN.

```
08cba1d6d68f632475a99bcdd2aee4516303c03c187148efddd9f15e40cce64b  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
2d15abe43fa5f98c34fbda38406074ba44df9b4b27d4a58a1549c4a1f8f72f87  write4k.uImage
```

## TS5410DN write4k boot (hardware)

One automatic run passed on the 4 KiB kernel with four sparse RAM-backed
RAID5 members. MD reported 41,999,999,827,968 bytes. The direct I/O and
parity checks passed. The initial read-only noload mount on writable md0
returned EFBIG as intended. The marked 38 TiB image then mounted read-write
in ordered mode. All three existing 4 KiB extents were overwritten and
fsynced at filesystem offsets 512 MiB, 16 TiB + 512 MiB and 32 TiB + 512 MiB.
After unmount and MD stop, raw member data and XOR parity matched.

Both read-only MD reassemblies passed the kernel buffer-window checks and
file comparisons. MD logged its read-only superblock update message on each
assembly and stopped after both passes. The journal and inode blocks stayed
below 16 TiB. New allocations, high metadata writeback, crash recovery and
physical persistence remain untested by this probe.

### TS5410DN write4k repeats and dir4k preparation

The stop-on-failure loop reached and passed write test 10. The writable-device EFBIG control, direct I/O across 16 and 32 TiB, overwrite and raw member parity checks and both read-only remounts passed. No active MD arrays remained. Memory showed 32 MiB used, 3768 MiB available and no swap. The supplied kernel error filter returned no matches.

The dir4k fixture passed e2fsck. Host QEMU ARM checks covered saved links, missing links, simulated directory placement, bad parity and a wrong name with matching parity.

```
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
8266786903a5f8a34e7ee70d3561212dba6e0aff62081eabcda3cff3b3945c4d  dir4k.uImage
641685c186dad18cace096bbe4e19ee47a9ed6a3a3e456790104545189233d79  zImage
```

### TS5410DN dir4k boot run

The first hardware run passed on a 38 TiB ext4 fixture over sparse tmpfs RAID5 with 4 KiB pages. The default writable-device mount check returned EFBIG as expected. With the directory experiment enabled, all three raw directories, file overwrites and RAID5 parity verified after clean unmount and MD stop. Both fresh read-only assemblies verified saved links and file contents, and md0 stopped after pass two. The read-only assemblies logged md_update_sb warnings. This covers clean checkpoints at the selected offsets. Crash replay, general allocation and physical persistence remain untested.

### TS5410DN dir4k repeat run

The stop-on-failure loop completed iteration 10. The EFBIG control, direct I/O, raw directory and file parity checks and both fresh assemblies passed. Afterward /proc/mdstat listed no arrays or unused members. free -m reported 22 MiB used, 3778 MiB available and zero swap. The supplied kernel error filter returned no matches.

The fixture prepositions directory blocks and links existing group-zero files. The next allocation test needs independent evidence of new inode and extent placement. Check inode table and bitmap locations separately from data extents, verify allocation bits after clean shutdown, and compare the reassembled file contents and member parity. Keep this on sparse RAM members.

### alloc4k host validation

The isolated 4 KiB baseline build and fixture e2fsck passed. QEMU ARM accepted
synthetic allocation records and rejected changes to either bitmap, the high
extent bits, data and parity. The dir4k and RAID5 host regressions passed.
On-device allocation and checkpoint verification are pending.

```
18ae04fb5440a9adfa43c968103f2a6a69017d61bfca40d45aa8039d00c8768d  alloc4k.uImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
7689396847ac2038b4f34462ea35cc024a01d905c0a118b6b8fd39b29370b267  zImage
```

### TS5410DN alloc4k boot run

The first hardware run passed on sparse tmpfs RAID5. The EFBIG control
behaved as expected. Fresh files had these inode numbers and 4 KiB extent
starts after clean unmount and MD stop.

| Window | Inode | Physical filesystem block |
| --- | ---: | ---: |
| 0 | 257 | 8454144 |
| 1 | 131329 | 4303421440 |
| 2 | 262401 | 8598388736 |

Raw allocation bitmaps, extents, directories, file data and parity passed.
Both fresh read-only assemblies reported the MD read-only superblock warning
and verified the saved links, fresh files and seed contents. MD stopped after
each pass. This run used controlled allocation goals and a clean checkpoint.
Unrestricted placement, crash replay and physical storage remain untested.

### TS5410DN alloc4k repeat run

The stop-on-failure loop reached iteration 10 and passed both reassemblies.
All three inode and extent addresses matched the boot run. Raw bitmap, extent,
directory, data and RAID5 parity checks passed. The supplied mdstat excerpt
showed no active arrays. Memory was 35 MiB used and 3764 MiB available with
no swap. The supplied kernel error filter returned no matches.

Repeated runs used inode_goal and goal-only cluster placement. For the next
RAM test, remove the forced data goal, measure actual extents and check the
allocation bitmaps after unlink and recreation. Report reuse only if the
same physical cluster is observed free and subsequently allocated again.

### reuse4k host validation

The isolated 4 KiB build and fixture e2fsck passed. ARM checks under QEMU
accepted two reused clusters and one relocated cluster in synthetic member
data. They rejected a stale allocation bit after unlink, a leaked old cluster
after relocation and stale replacement bytes. The alloc4k and RAID5 regression
tests passed. The NAS run and real allocator reuse count are pending.

```
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
9e93b79431b8769e5c64ec1cfaf69d9b5cebf8481a84df3c866a43472f4fd9c5  reuse4k.uImage
305c1a9eeef8d81608e9595d65f47f4079fbb6950372e7af21c06fbd26727619  zImage
```

### reuse4k first boot and v2 correction

The first boot reached raw directory verification. win0 started at 8912896
and win1 at 8912912. The checker assumed data stayed in the inode flex group
and stopped before verifying win1 data or parity. Deletion was never reached.
The log cannot establish why ext4 chose the second address.

The v2 ARM checker passed synthetic adjacent low-window placements, cross-file
reuse and three-window placements, and rejected a missing cluster bit. The
alloc4k and RAID5 regression tests passed. Kernel and DTB hashes are unchanged.
Hardware runs with default and linear scanning are pending.
409db2b289afc36bd89027c53e0483fd68cabc30627fa90a461931b222e38e39  output/lpae16/boot-reuse4k/reuse4k.uImage

### TS5410DN reuse4k v2 boot run

Both scans passed the EFBIG control, unlink and bitmap checks, replacement
data and member parity checks, and two fresh read-only assemblies each.
MD logged the read-only superblock warning on each read-only assembly.

| Scan | First blocks | Replacement blocks | Masks | Same cluster |
| --- | --- | --- | --- | --- |
| Default | 8912896, 8912912, 8912928 | 8912896, 8912912, 8912928 | 0x1, 0x1 | 3/3 |
| Linear | 8912896, 4303880192, 8598847488 | 9437184, 4304404480, 8599371776 | 0x7, 0x7 | 0/3 |

Each linear replacement moved forward by 524288 blocks (2 GiB), one
fixture block group. Both upper windows demonstrated allocation, freeing
and relocation. Same-cluster reuse was observed only in the low window.
The fixture retained inode goals and one-cluster group preallocation.

### reuse4k v2 repeats and controlled reuse preparation

The stop-on-failure loop reached pair five. Both scans in the supplied fifth
pair matched the boot run, including addresses, masks and reuse counts.
All four read-only assemblies passed. No active MD arrays were shown, memory
available was 3768 MiB with 31 MiB used and zero swap, and the error filter
returned no matches.

The reclaim4k ARM host test accepted all three controlled cluster addresses
and rejected a one-cluster relocation with valid parity and contents.
The reuse4k and alloc4k host regressions passed. NAS validation is pending.
da9c5886e1b0a899085ed752819f5905c25705a5c2df231d7a184d72ec8a8050  output/lpae16/boot-reclaim4k/reclaim4k.uImage

### TS5410DN reclaim4k boot run

Controlled reuse passed for all three files on the 38 TiB sparse RAM RAID5
fixture. Initial and replacement block addresses were 8454144, 4303421440
and 8598388736 respectively (mask 0x7 both times). Between writes the probe
verified all three inode and cluster bits cleared after unlink and MD stop.
Replacement data and member parity passed, as did both fresh read-only
assemblies with journal loading disabled. Both logged the MD read-only
superblock warning. The array stopped after pass two.

This verifies goal-directed reuse across the three windows with clean
unmounts. Recovery of an interrupted journal transaction remains untested.

### TS5410DN reclaim4k repeats

The stop-on-failure loop reached iteration five. The supplied final run
verified all three freed clusters, 3/3 controlled reuse with mask 0x7,
parity and both read-only reassemblies. No MD arrays or unused members
remained. Memory was 37 MiB used and 3763 MiB available with zero swap.
The supplied kernel error filter returned no matches.

### replay4k host validation

The ARM fixture preparation ran under QEMU. Independent e2fsck recovery
of the packed fixture preserved all three original directory blocks without
the commit record and restored all three journal images with the commit.
Full block comparisons, recovery flag clearance and subsequent e2fsck -fn
passed in both cases. The reclaim4k regression passed. NAS JBD2 replay
remains pending.

```
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
b814bcde55f7d18a2072af693fb5c8695d1c93bf3afba8ed9d01fb889ff77ff2  replay4k.uImage
cc9332b73e71f81c8cdb4d81c9251822c5fee7f3dbde75cb9f25585bdec6ec14  zImage
```

### TS5410DN replay4k boot run

Both synthetic recovery cases passed on the 38 TiB sparse RAM RAID5 fixture
with 4 KiB pages. Without a commit record, ext4 completed recovery and all
three original directory blocks were preserved. Only the committed case
logged high-block replay at 4295163904 and 8590131200, corresponding to
16 TiB + 768 MiB and 32 TiB + 768 MiB. All three raw directories matched
the committed journal images after MD stop.

Both cases passed the recovery flag and parity checks and two fresh read-only
assemblies with journal loading disabled. MD logged the read-only superblock
warning during those assemblies and stopped after each pass. This covers a
single synthetic transaction with a low journal. Live power loss, revoke
handling and physical persistence remain untested.

### TS5410DN replay4k repeat run

The stop-on-failure loop reached pair five. In the supplied final pair,
the missing-commit control preserved all three directories and parity.
Only the committed case logged replay of blocks 4295163904 and 8590131200.
Raw directory and parity checks passed, as did both read-only reassemblies
for each case. The MD read-only superblock warning recurred on reassembly.

After teardown, mdstat showed no active arrays or unused members. Memory
was 30 MiB used and 3770 MiB available with zero swap. The supplied kernel
error filter returned no matches. This completes repeat testing for the
single-transaction RAM fixture with a low journal.

## Physical RAID5 direct I/O on the 4 KiB Debian NFS baseline

After removing the test RAID10 and partition signatures, MD assembled four
whole 14 TB SATA drives as a new left-symmetric RAID5 with 64 KiB chunks,
metadata 1.2, an internal bitmap and 264192 sectors of data offset per drive.
The array exposed 42,001,153,130,496 bytes. All four members were active.

During initial parity sync, the test wrote four full 192 KiB stripes of
random data at each starting stripe 512, 89478484 and 178956969. These
ranges start at 96 MiB or span the 16 TiB and 32 TiB boundaries. Direct
writes with fsync and two direct readbacks matched the original payloads.
Independent direct member reads matched all 36 data chunks in their expected
slots. XOR across the four members was zero for each of the 12 stripes.

The array remained unformatted and syncing. This checks sampled physical
I/O and parity only. Large ext4 mounts and recovery remain untested on SATA.
