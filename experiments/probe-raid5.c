#include "ext4-common.h"
#include <sys/stat.h>
#include <sys/sysmacros.h>

#define MD "/sys/block/md0/md/"
#define DEV "/dev/md0"
#define MEMBER 14000000000000LL
#define CHUNK 65536
#define STRIPES (MEMBER / CHUNK)
#define CAPACITY (STRIPES * 3 * CHUNK)
#define IMAGE (38LL << 40)

static int files[4], loops[4];
static int created, mounted;

static int put(const char *path, const char *value)
{
	int fd = open(path, O_WRONLY);
	if (fd < 0 || write(fd, value, strlen(value)) != (ssize_t)strlen(value)) {
		perror(path);
		if (fd >= 0)
			close(fd);
		return 1;
	}
	return close(fd);
}

static int setup(void)
{
	struct statfs fs;
	char path[128], value[64], size[32];
	uint64_t bytes;
	CHECK(getauxval(AT_PAGESZ) == 16384);
	CHECK(statfs("/tmp", &fs) == 0 && fs.f_type == TMPFS_MAGIC);
	CHECK(statfs("/sys", &fs) == 0 && fs.f_type == SYSFS_MAGIC);
	CHECK(statfs(DIR, &fs) == 0 && fs.f_type != EXT4_SUPER_MAGIC);
	CHECK(put("/sys/module/md_mod/parameters/new_array", "md0") == 0);
	created = 1;
	CHECK(put(MD "metadata_version", "none") == 0);
	CHECK(put(MD "level", "raid5") == 0);
	CHECK(put(MD "raid_disks", "4") == 0);
	CHECK(put(MD "layout", "2") == 0);
	CHECK(put(MD "chunk_size", "65536") == 0);
	snprintf(size, sizeof(size), "%lld", STRIPES * CHUNK / 1024);
	CHECK(put(MD "component_size", size) == 0);
	for (int i = 0; i < 4; i++) {
		char name[] = "/tmp/member-XXXXXX";
		struct stat st;
		files[i] = mkstemp(name);
		CHECK(files[i] >= 0 && unlink(name) == 0);
		CHECK(ftruncate(files[i], MEMBER) == 0);
		snprintf(path, sizeof(path), "/dev/loop%d", i);
		int writer = open(path, O_RDWR);
		CHECK(writer >= 0 && fstat(writer, &st) == 0);
		CHECK(S_ISBLK(st.st_mode) && major(st.st_rdev) == 7);
		struct loop_config cfg = { .fd = files[i], .info.lo_flags = LO_FLAGS_AUTOCLEAR };
		CHECK(ioctl(writer, LOOP_CONFIGURE, &cfg) == 0);
		loops[i] = open(path, O_RDONLY);
		CHECK(loops[i] >= 0 && close(writer) == 0);
		CHECK(ioctl(loops[i], BLKGETSIZE64, &bytes) == 0 && bytes == MEMBER);
		snprintf(value, sizeof(value), "7:%u", minor(st.st_rdev));
		CHECK(put(MD "new_dev", value) == 0);
		snprintf(path, sizeof(path), MD "dev-loop%d/size", i);
		CHECK(put(path, size) == 0);
		snprintf(path, sizeof(path), MD "dev-loop%d/slot", i);
		snprintf(value, sizeof(value), "%d", i);
		CHECK(put(path, value) == 0);
	}
	/* Every member is a fresh, zero-filled sparse file. XOR is already zero. */
	CHECK(put(MD "resync_start", "none") == 0);
	CHECK(put(MD "array_state", "active") == 0);
	return 0;
}

static unsigned char pattern(int stripe, int data)
{
	return 1 + stripe * 16 + (1 << data);
}

static int exercise_array(void)
{
	uint64_t bytes;
	int writer = open(DEV, O_RDWR);
	CHECK(writer >= 0);
	CHECK(ioctl(writer, BLKGETSIZE64, &bytes) == 0 && bytes == CAPACITY);
	printf("RAID5 capacity %llu bytes\n", (unsigned long long)bytes);
	CHECK(unpack(writer, IMAGE) == 0);
	/* Reserve four stripes outside the filesystem, one per parity position. */
	_Static_assert((STRIPES - 4) * 3 * CHUNK > IMAGE, "tail overlaps ext4");
	for (int s = 0; s < 4; s++)
		for (int d = 0; d < 3; d++) {
			off_t off = ((STRIPES - 4 + s) * 3 + d) * CHUNK;
			memset(buf, pattern(s, d), sizeof(buf));
			for (int j = 0; j < CHUNK; j += sizeof(buf))
				CHECK(pwrite(writer, buf, sizeof(buf), off+j) == sizeof(buf));
		}
	CHECK(fsync(writer) == 0 && ioctl(writer, BLKFLSBUF, 0) == 0);
	CHECK(close(writer) == 0);
	int dev = open(DEV, O_RDONLY);
	CHECK(dev >= 0);
	mounted = 1;
	int result = run_ext4(DEV, dev, dev);
	if (!result)
		mounted = 0;
	CHECK(close(dev) == 0);
	return result;
}

/* After stopping MD, inspect the tmpfs files directly. Left-symmetric
 * layout places data immediately after the rotating parity member.
 */
static int check_stripe(off_t logical, unsigned char expected)
{
	off_t chunk = logical / CHUNK;
	off_t stripe = chunk / 3;
	off_t pos = stripe * CHUNK + logical % CHUNK;
	int parity = 3 - stripe % 4;
	int data = (parity + 1 + chunk % 3) % 4;
	unsigned char xor[sizeof(buf)] = {0};
	for (int disk = 0; disk < 4; disk++) {
		CHECK(pread(files[disk], buf, sizeof(buf), pos) == sizeof(buf));
		for (size_t j = 0; j < sizeof(buf); j++) {
			if (disk == data)
				CHECK(buf[j] == expected);
			xor[j] ^= buf[j];
		}
	}
	for (size_t j = 0; j < sizeof(buf); j++)
		CHECK(xor[j] == 0);
	return 0;
}

static int check_members(void)
{
	for (int i = 0; i < 3; i++)
		CHECK(check_stripe(((off_t)i << 44) + (1LL << 29), 0xa0+i) == 0);
	for (int s = 0; s < 4; s++)
		for (int d = 0; d < 3; d++)
			for (int j = 0; j < CHUNK; j += sizeof(buf))
				CHECK(check_stripe(((STRIPES-4+s)*3+d)*CHUNK+j,
						   pattern(s, d)) == 0);
	return 0;
}

int main(void)
{
	int failed = setup() || exercise_array();
	if (mounted)
		umount(DIR);
	if (created)
		CHECK(put(MD "array_state", "clear") == 0);
	CHECK(!failed);
	CHECK(check_members() == 0);
	puts("PASS: 4 x 14 TB RAID5, 38 TiB ext4 remount and member parity");
	return 0;
}
