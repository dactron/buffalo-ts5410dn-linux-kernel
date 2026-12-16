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
