# Stock 4 KiB control for kernel-only large storage

Keep the normal ARMhf 4 KiB memory ABI. The previous 16 KiB build
groups four hardware pages per Linux page, affecting ELF loading,
mmap2 and page protections. Changing AT_PAGESZ alone would leave
the underlying mappings incompatible.

The pinned source uses LLONG_MAX >> 9 for BLK_DEV_MAX_SECTORS.
In block/fops.c direct I/O derives bio sectors from the byte offset.
In contrast, ext4_check_geometry calls generic_check_addressable,
which checks the last filesystem page against a 32-bit pgoff_t.
fs/buffer.c also indexes the device mapping by page. Dropping the
mount check would risk aliasing high metadata with low blocks.

The control isolates these paths before changing the kernel. It
requires the existing full project 4 KiB build and a static ARMhf
BusyBox (defaults to the local RAID10 initramfs). From the repo root:

```sh
experiments/build-direct4k.sh
python3 experiments/test-direct4k.py
sudo install -D -m644 -t /srv/tftp/ts5410-direct4k output/lpae16/boot-direct4k/*
cat experiments/direct4k.uboot
```

For the unmounted test RAID10 on the NFS-booted NAS, an ongoing
resync can be interrupted. Verify md0 has no mounts or holders and
sync_action is resync before running these commands as root.

```sh
sync && echo frozen > /sys/block/md0/md/sync_action
cat /proc/mdstat
mdadm --stop /dev/md0 && systemctl reboot
```

If stopping fails, check for users of the array and avoid a forced
reset. Resync may restart when the array is assembled again. Interrupt
autoboot at U-Boot. Use the supplied U-Boot commands, including
the AHCI initcall blacklist. The initramfs runs without NFS or mdadm
and skips the probe if sda or md0 is already present. Only run this
probe in the dedicated test initramfs.

Four sparse 14 TB tmpfs files back a temporary RAID5. The probe checks
six 4096-byte patterns at zero, immediately before and at 16 and 32 TiB,
and at the final block. It checks data placement and XOR after MD stops,
then reassembles and reads through O_DIRECT. A fresh array receives
the 38 TiB ext4 fixture through O_DIRECT. Three raw reads precede a
read-only noload mount. Expect a direct I/O PASS and an ext4 EFBIG
CONTROL on stock ARM32. Only a separate ext4 PASS represents a successful
mount and file reads. Capture the probe lines and cat /proc/mdstat.

For an eventual cache change, each 16 TiB region needs distinct cache
keys. A 16 KiB folio alone still consumes four consecutive base-page
indices. Any segmented mapping prototype must cover buffer lookup,
writeback, invalidation, direct I/O coherence and teardown before
allowing writable ext4. Keep individual file limits separate.

## Read-only ext4 window experiment

Use the full project configuration on the pinned 4 KiB tree. This
prototype targets only the generated 38 TiB ext4 test image on md0.
Build from a checkout with the baseline Linux cache and the same
static BusyBox source as the stock control.

```sh
experiments/build-ro4k.sh
sudo install -D -m644 -t /srv/tftp/ts5410-ro4k output/lpae16/boot-ro4k/*
cat experiments/ro4k.uboot
```

Use all three new files and the supplied U-Boot arguments. Keep SATA
disabled. The initramfs starts the test automatically. An initial
EFBIG rejection on writable md0 is required. Then the probe stops MD
and reassembles all four members read-only before each of two mounts.
Look for the kernel's three-window verification and both ext4 file
read passes. Check /proc/mdstat for cleanup.

The diagnostic requires ts5410_ro4k=1, a read-only device and mount,
noload, a matching volume label and size, 4 KiB blocks, and no pending
journal recovery or legacy orphan chain. It checks three known blocks
through sb_bread before accepting the fixture. The block numbers share
the same low 32 bits. The normal mapping holds the low block. Two
private address spaces hold the high blocks, using local page indices
and preserving absolute 64-bit buffer block numbers. The probe then
checks the corresponding regular files through ext4.

This is a test kernel only. It adds two address spaces per block device
and supports neither high buffered raw-device access nor high metadata
writeback. General invalidation, writable mounts, journal replay, online
resize and persistent arrays are outside the test. Do not boot this
kernel against real storage. No Debian package changes are required.

## Existing-file overwrite experiment

Use the RAM-only write4k bundle with SATA disabled. From the repo root:

```sh
experiments/build-ro4k.sh write4k
sudo install -D -m644 -t /srv/tftp/ts5410-write4k output/lpae16/boot-write4k/*
cat experiments/write4k.uboot
```

The additional patch accepts a separate test label, boot flag and exact
array geometry. The initial read-only noload mount on writable md0 must
still fail. The next mount uses ordered journaling. The test overwrites
one initialized 4 KiB block in each existing seed file and calls fsync.
After unmount and MD teardown it checks the member offsets and parity.
Two read-only MD assemblies then verify the changed bytes via the buffer
windows and regular files. The host checks journal and inode placement
before packing the image.

High metadata windows remain disabled for the writable mount. This is
limited to the generated layout with low journal and inode blocks.
Do not use it for general writes, real disks, allocation, or recovery.

### Journaled directory changes on sparse RAM members

Run `experiments/build-ro4k.sh dir4k` from the repository root, then install the bundle and print the U-Boot commands.

```sh
sudo install -D -m644 -t /srv/tftp/ts5410-dir4k output/lpae16/boot-dir4k/*
cat experiments/dir4k.uboot
```

Keep the AHCI blacklist and ts5410_dir4k=1 together. The test uses an internal journal below 16 TiB. The three preallocated directory blocks start at 768 MiB plus 0, 16 and 32 TiB. The experimental writable high mappings are limited to the two upper directory locations. The probe links existing files, renames the links, removes temporary entries and syncs each directory. It checks raw directory records and parity after MD stops, then checks the saved links and contents on two fresh read-only assemblies. Repeat with /bin/probe-raid5 --dir4k in this image only. General allocation, crash replay and physical disks remain outside this test.

### Fresh allocation at controlled locations

Build with `experiments/build-ro4k.sh alloc4k`. Install the three files from
`output/lpae16/boot-alloc4k/` under `/srv/tftp/ts5410-alloc4k/` and use
`experiments/alloc4k.uboot` with the AHCI blacklist intact. The initramfs
runs `/bin/probe-raid5 --alloc4k` on sparse tmpfs members.

Each win directory gets a fresh 4096-byte file created with O_EXCL. The probe
selects the first inode of groups 16, 8208 and 16400 through inode_goal.
The test kernel requests one free 64 KiB cluster at group block offset 65536
using the ext4 goal-only allocator path. The data blocks lie 32 GiB + 256 MiB
into each 16 TiB window. The fixture uses 16 inodes per group and places
the three groups' block bitmaps, inode bitmaps and inode tables at group
offsets 0, 16 and 32. The host checks these locations and initially free bits.

After fsync, clean unmount and MD stop, the probe checks the two bitmap bits,
the inode and its inline extent, file bytes and RAID5 parity from the members.
Two read-only assemblies must reopen each fresh file by name and verify its
inode, length and contents. The writable high mappings allow only the existing
directory block and the 48 flex-group metadata blocks in each upper window.
Arbitrary placement, journal replay and physical disks remain outside this test.

### Allocator-selected clusters and reuse

Build with `experiments/build-ro4k.sh reuse4k`. Install the three files from
`output/lpae16/boot-reuse4k/` under `/srv/tftp/ts5410-reuse4k/` and boot
with `experiments/reuse4k.uboot`. Keep the AHCI blacklist intact.
Version 2 runs `/bin/probe-raid5 --reuse4k` then, on success,
`/bin/probe-raid5 --linear4k` on a fresh fixture with mb_optimize_scan=0.

Both runs keep inode_goal and mb_group_prealloc=1. The raw checker reads
each data group's bitmap address from its primary group descriptor. Each
file needs one aligned 4 KiB extent. The data mask uses bits 0, 1 and 2 for
the windows starting at 0, 16 and 32 TiB. Only 0x7 covers all three.

MD stops after creation, unlink and recreation. The checker verifies inode
and cluster bits and member parity. Replacement files use new patterns.
An old cluster can move to another file. Unclaimed old clusters must be free.
The same-cluster count measures reuse by the same file path. Two read-only
assemblies verify the replacement files. This is a clean-unmount RAM test.

### Controlled reuse above 16 and 32 TiB

Run `experiments/build-direct4k.sh reclaim4k` with the tested alloc4k bundle
present. The script checks the earlier kernel hash. Run
`python3 experiments/test-direct4k.py reclaim4k` and install just
`output/lpae16/boot-reclaim4k/reclaim4k.uImage` in /srv/tftp/ts5410-alloc4k/.
Use experiments/reclaim4k.uboot unchanged. The RAM-only probe can be repeated
with `/bin/probe-raid5 --reclaim4k`.

Each file must start at block 8454144 plus its window index times 2^32.
The probe verifies the free bits after unlink and requires all three original
clusters to hold new data after recreation. This uses the alloc4k kernel's
goal-only allocation path. It tests controlled reuse separately from the
default and linear allocator policies.

### Synthetic journal replay

Run `experiments/build-ro4k.sh replay4k`, install the three boot-replay4k
files under /srv/tftp/ts5410-replay4k/ and use experiments/replay4k.uboot.
Keep AHCI disabled. Each test uses fresh sparse tmpfs RAID5 members.

The fixture contains three before links and a checksummed JBD2 transaction
changing them to after. Its targets are 4 KiB directory blocks 196608,
4295163904 and 8590131200. The log lives below 16 TiB. The generator verifies
the full tag addresses and commit location. The --nocommit4k control zeros
the commit block before mounting. The --replay4k case retains it. The
experimental mount gate admits recovery on the matching writable fixture
and requires a cleared recovery bit for the later read-only assemblies.
High replay buffers use synchronous writes because the private mappings
are outside the normal block device mapping.

Both cases check names and data, cleanly unmount, stop MD, verify the
recovery bit cleared and compare raw directory blocks and parity. Two
read-only assemblies check the result without loading the journal.
This models interruption before checkpointing for one transaction.
It does not cover live power loss, revoke records or physical drives.
