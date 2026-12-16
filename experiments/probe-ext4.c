#include "ext4-common.h"

#define SIZE (40LL << 40)
#define DEV "/dev/loop0"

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
	CHECK(ftruncate(file, SIZE) == 0);
	CHECK(unpack(file, SIZE) == 0);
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
	CHECK(run_ext4(DEV, file, dev) == 0);
	CHECK(close(dev) == 0 && close(file) == 0);
	puts("PASS: 40 TiB ext4, raw offsets and read-only remount");
	return 0;
}
