#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/loop.h>
#include <linux/magic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mount.h>
#include <sys/vfs.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { \
	fprintf(stderr, "%s FAIL line %d: %s (errno %d)\n", __FILE__, __LINE__, #expr, errno); \
	return 1; } } while (0)

#define DIR "/mnt"
_Alignas(4096) static unsigned char buf[4096];

static int unpack_from(int fd, uint64_t size, const char *path)
{
	FILE *pack = fopen(path, "rb");
	CHECK(pack);
	/* Little-endian ARM, records are byte offset followed by one block. */
	uint64_t offset, next = 0;
	size_t n;
	while ((n = fread(&offset, 1, sizeof(offset), pack)) == sizeof(offset)) {
		CHECK(offset >= next && offset <= size - sizeof(buf));
		CHECK(offset % sizeof(buf) == 0);
		CHECK(fread(buf, 1, sizeof(buf), pack) == sizeof(buf));
		CHECK(pwrite(fd, buf, sizeof(buf), offset) == sizeof(buf));
		next = offset + sizeof(buf);
	}
	CHECK(!n && feof(pack) && !ferror(pack) && next);
	CHECK(fclose(pack) == 0);
	return 0;
}

static int unpack(int fd, uint64_t size)
{
	return unpack_from(fd, size, "/ext4.pack");
}

static int verify(int fd, off_t offset, unsigned char pattern)
{
	CHECK(pread(fd, buf, sizeof(buf), offset) == sizeof(buf));
	for (size_t j = 0; j < sizeof(buf); j++)
		CHECK(buf[j] == pattern);
	return 0;
}

static int exercise(int backing, int dev, int write_pass)
{
	struct statfs fs;
	CHECK(statfs(DIR, &fs) == 0 && fs.f_type == EXT4_SUPER_MAGIC);
	CHECK(fs.f_bsize == 4096 && (uint64_t)fs.f_blocks > (32ULL << 28));
	for (int i = 0; i < 4; i++) {
		char path[64];
		snprintf(path, sizeof(path), DIR "/slot%d", i);
		int flags = write_pass ? O_RDWR : O_RDONLY;
		if (write_pass && i == 3)
			flags |= O_CREAT | O_EXCL;
		int fd = open(path, flags, 0600);
		CHECK(fd >= 0);
		if (write_pass) {
			if (i < 3)
				CHECK(verify(fd, 0, 0x30 + i) == 0);
			memset(buf, 0xa0 + i, sizeof(buf));
			CHECK(pwrite(fd, buf, sizeof(buf), 0) == sizeof(buf));
			CHECK(fsync(fd) == 0);
		} else {
			CHECK(verify(fd, 0, 0xa0 + i) == 0);
		}
		CHECK(close(fd) == 0);
	}
	if (write_pass) {
		CHECK(umount(DIR) == 0);
		CHECK(ioctl(dev, BLKFLSBUF, 0) == 0);
		for (int i = 0; i < 3; i++) {
			off_t offset = ((off_t)i << 44) + (1LL << 29);
			CHECK(verify(backing, offset, 0xa0 + i) == 0);
			printf("Verified backing byte %lld\n", (long long)offset);
		}
	}
	return 0;
}

static int run_ext4(const char *device, int backing, int dev)
{
	const unsigned long flags = MS_NODEV | MS_NOSUID | MS_NOEXEC;
	CHECK(mount(device, DIR, "ext4", flags, "noinit_itable") == 0);
	printf("Mounted ext4 on %s\n", device);
	if (exercise(backing, dev, 1)) {
		umount(DIR);
		return 1;
	}
	CHECK(mount(device, DIR, "ext4", flags | MS_RDONLY, NULL) == 0);
	int result = exercise(backing, dev, 0);
	CHECK(umount(DIR) == 0);
	CHECK(result == 0);
	return 0;
}
