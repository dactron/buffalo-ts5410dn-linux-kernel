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
	fprintf(stderr, "ext4 FAIL line %d: %s (errno %d)\n", __LINE__, #expr, errno); \
	return 1; } } while (0)

#define SIZE (40LL << 40)
#define DIR "/mnt"
#define DEV "/dev/loop0"
static unsigned char buf[4096];

static int unpack(int fd)
{
	FILE *pack = fopen("/ext4.pack", "rb");
	CHECK(pack);
	CHECK(ftruncate(fd, SIZE) == 0);
	/* Little-endian ARM, records are byte offset followed by one block. */
	uint64_t offset, next = 0;
	size_t n;
	while ((n = fread(&offset, 1, sizeof(offset), pack)) == sizeof(offset)) {
		CHECK(offset >= next && offset <= SIZE - sizeof(buf));
		CHECK(offset % sizeof(buf) == 0);
		CHECK(fread(buf, 1, sizeof(buf), pack) == sizeof(buf));
		CHECK(pwrite(fd, buf, sizeof(buf), offset) == sizeof(buf));
		next = offset + sizeof(buf);
	}
	CHECK(!n && feof(pack) && !ferror(pack) && next);
	CHECK(fclose(pack) == 0);
	return 0;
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

int main(void)
{
	struct statfs fs;
	char path[] = "/tmp/ext4-XXXXXX";
	uint64_t bytes = 0;
	CHECK(getauxval(AT_PAGESZ) == 16384);
	CHECK(statfs("/tmp", &fs) == 0 && fs.f_type == TMPFS_MAGIC);
	CHECK(statfs(DIR, &fs) == 0 && fs.f_type != EXT4_SUPER_MAGIC);
	int file = mkstemp(path);
	CHECK(file >= 0 && unlink(path) == 0);
	CHECK(unpack(file) == 0);
	/* LOOP_CONFIGURE needs a writer to create a writable mapping. */
	int setup = open(DEV, O_RDWR);
	CHECK(setup >= 0);
	struct loop_config cfg = { .fd = file, .info.lo_flags = LO_FLAGS_AUTOCLEAR };
	CHECK(ioctl(setup, LOOP_CONFIGURE, &cfg) == 0);
	/* Pin AUTOCLEAR across both mounts without blocking the filesystem's
	 * BLK_OPEN_RESTRICT_WRITES claim. Never drop the last open handle here.
	 */
	int dev = open(DEV, O_RDONLY);
	CHECK(dev >= 0);
	CHECK(close(setup) == 0);
	CHECK(ioctl(dev, BLKGETSIZE64, &bytes) == 0 && bytes == SIZE);
	puts("ext4 v2: 40 TiB loop ready, setup writer closed");
	const unsigned long flags = MS_NODEV | MS_NOSUID | MS_NOEXEC;
	CHECK(mount(DEV, DIR, "ext4", flags, "noinit_itable") == 0);
	puts("Mounted 40 TiB ext4");
	if (exercise(file, dev, 1)) {
		umount(DIR);
		return 1;
	}
	CHECK(mount(DEV, DIR, "ext4", flags | MS_RDONLY, NULL) == 0);
	int result = exercise(file, dev, 0);
	CHECK(umount(DIR) == 0);
	CHECK(result == 0);
	CHECK(close(dev) == 0 && close(file) == 0);
	puts("PASS: 40 TiB ext4, raw offsets and read-only remount");
	return 0;
}
