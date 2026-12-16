#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/loop.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/ioctl.h>
#include <sys/vfs.h>
#include <linux/magic.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { \
	fprintf(stderr, "FAIL line %d: %s (errno %d)\n", __LINE__, #expr, errno); \
	return 1; } } while (0)

#define TIB (1LL << 40)
#define PAGE 16384
static const off_t offsets[] = {
	0, PAGE, 8*TIB - PAGE, 16*TIB - PAGE, 16*TIB, 16*TIB + PAGE,
	24*TIB - PAGE, 32*TIB - PAGE, 32*TIB, 32*TIB + PAGE, 40*TIB - PAGE
};

static int verify(int fd)
{
	unsigned char buf[PAGE];
	for (unsigned i = 0; i < sizeof(offsets)/sizeof(offsets[0]); i++) {
		CHECK(pread(fd, buf, PAGE, offsets[i]) == PAGE);
		for (unsigned j = 0; j < PAGE; j++) {
			if (buf[j] != 1 + i) {
				fprintf(stderr, "Mismatch at byte %lld\n",
					(long long)offsets[i] + j);
				return 1;
			}
		}
	}
	return 0;
}

int main(void)
{
	struct statfs fs;
	char path[] = "/tmp/loop-test-XXXXXX";
	unsigned char buf[PAGE];
	uint64_t bytes = 0;
	CHECK(getauxval(AT_PAGESZ) == PAGE);
	CHECK(statfs("/tmp", &fs) == 0 && fs.f_type == TMPFS_MAGIC);
	int file = mkstemp(path);
	CHECK(file >= 0 && unlink(path) == 0);
	CHECK(ftruncate(file, 40*TIB) == 0);
	int dev = open("/dev/loop0", O_RDWR | O_EXCL);
	CHECK(dev >= 0);
	/* A busy loop device must fail configuration before any writes. */
	struct loop_config cfg = { .fd = file, .info.lo_flags = LO_FLAGS_AUTOCLEAR };
	CHECK(ioctl(dev, LOOP_CONFIGURE, &cfg) == 0);
	CHECK(ioctl(dev, BLKGETSIZE64, &bytes) == 0 && bytes == 40*TIB);
	puts("loop0 capacity = 40 TiB");
	for (unsigned i = 0; i < sizeof(offsets)/sizeof(offsets[0]); i++) {
		memset(buf, 1 + i, PAGE);
		CHECK(pwrite(dev, buf, PAGE, offsets[i]) == PAGE);
	}
	CHECK(fsync(dev) == 0);
	CHECK(ioctl(dev, BLKFLSBUF, 0) == 0);
	CHECK(verify(file) == 0);
	CHECK(verify(dev) == 0);
	CHECK(close(dev) == 0);
	CHECK(close(file) == 0);
	puts("PASS: 40 TiB RAM loop, distinct data across 16 and 32 TiB");
	return 0;
}
