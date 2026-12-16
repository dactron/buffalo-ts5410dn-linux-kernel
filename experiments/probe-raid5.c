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

#define SMALL (32LL << 20)
#define MD1 "/sys/block/md1/md/"
static int files[8], loops[8];
static int small_created;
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

static int setup(int parallel, unsigned pagesize)
{
	struct statfs fs;
	char path[128];
	uint64_t bytes;
	CHECK(getauxval(AT_PAGESZ) == pagesize);
	CHECK(statfs("/tmp", &fs) == 0 && fs.f_type == TMPFS_MAGIC);
	CHECK(statfs("/sys", &fs) == 0 && fs.f_type == SYSFS_MAGIC);
	CHECK(statfs(DIR, &fs) == 0 && fs.f_type != EXT4_SUPER_MAGIC);
	for (int i = 0; i < (parallel ? 8 : 4); i++) {
		off_t length = i < 4 ? MEMBER : SMALL;
		if (i >= 4) {
			int ctl = open("/dev/loop-control", O_RDWR);
			CHECK(ctl >= 0);
			int index = ioctl(ctl, LOOP_CTL_ADD, i);
			CHECK(index == i || (index < 0 && errno == EEXIST));
			CHECK(close(ctl) == 0);
		}
		char name[] = "/tmp/member-XXXXXX";
		struct stat st;
		files[i] = mkstemp(name);
		CHECK(files[i] >= 0 && unlink(name) == 0);
		CHECK(ftruncate(files[i], length) == 0);
		snprintf(path, sizeof(path), "/dev/loop%d", i);
		int writer = open(path, O_RDWR);
		CHECK(writer >= 0 && fstat(writer, &st) == 0);
		CHECK(S_ISBLK(st.st_mode) && major(st.st_rdev) == 7);
		struct loop_config cfg = { .fd = files[i], .info.lo_flags = LO_FLAGS_AUTOCLEAR };
		CHECK(ioctl(writer, LOOP_CONFIGURE, &cfg) == 0);
		loops[i] = open(path, O_RDONLY);
		CHECK(loops[i] >= 0 && close(writer) == 0);
		CHECK(ioctl(loops[i], BLKGETSIZE64, &bytes) == 0 && bytes == (uint64_t)length);
	}
	return 0;
}

/* The four loop handles stay open between runs. Reassemble with the
 * original slot numbers, leaving the omitted device entirely out of MD.
 */
enum mode { HEALTHY, READ_DEGRADED, WRITE_DEGRADED, REBUILD };

static int assemble_array(int small, int missing, enum mode mode)
{
	char path[128], value[64], size[32];
	int base = small ? 4 : 0;
	const char *md = small ? MD1 : MD;
	CHECK(put("/sys/module/md_mod/parameters/new_array", small ? "md1" : "md0") == 0);
	if (small)
		small_created = 1;
	else
		created = 1;
	snprintf(size, sizeof(size), "%lld", (small ? SMALL : STRIPES * CHUNK) / 1024);
	const char *attrs[][2] = {
		{"metadata_version", "none"}, {"level", "raid5"}, {"raid_disks", "4"},
		{"layout", "2"}, {"chunk_size", "65536"}, {"component_size", size}
	};
	for (size_t j = 0; j < sizeof(attrs)/sizeof(attrs[0]); j++) {
		snprintf(path, sizeof(path), "%s%s", md, attrs[j][0]);
		CHECK(put(path, attrs[j][1]) == 0);
	}
	for (int i = 0; i < 4; i++) {
		struct stat st;
		if (i == missing)
			continue;
		int disk = base + i;
		CHECK(fstat(loops[disk], &st) == 0);
		snprintf(value, sizeof(value), "7:%u", minor(st.st_rdev));
		snprintf(path, sizeof(path), "%snew_dev", md);
		CHECK(put(path, value) == 0);
		snprintf(path, sizeof(path), "%sdev-loop%d/size", md, disk);
		CHECK(put(path, size) == 0);
		snprintf(path, sizeof(path), "%sdev-loop%d/slot", md, disk);
		snprintf(value, sizeof(value), "%d", i);
		CHECK(put(path, value) == 0);
		/* Slot assignment marks the member in sync. Explicitly invalidate
		 * every sector of the new replacement before starting MD.
		 */
		if (mode == REBUILD && i == 3)
			CHECK(put(MD1 "dev-loop7/recovery_start", "0") == 0);
	}
	/* Only use on fresh zeroed members or after a clean stop. The
	 * replacement's recovery_start is independent of array resync.
	 */
	snprintf(path, sizeof(path), "%sresync_start", md);
	CHECK(put(path, "none") == 0);
	snprintf(path, sizeof(path), "%sarray_state", md);
	CHECK(put(path, mode == READ_DEGRADED ? "readonly" : "active") == 0);
	return 0;
}

static int assemble(int missing)
{
	return assemble_array(0, missing, missing < 0 ? HEALTHY : READ_DEGRADED);
}

static int stop_array(void)
{
	if (mounted) {
		CHECK(umount(DIR) == 0);
		mounted = 0;
	}
	if (created) {
		CHECK(put(MD "array_state", "clear") == 0);
		created = 0;
		/* md_alloc() flushes pending deletion work before creating md0. */
	}
	return 0;
}

static unsigned char pattern(int stripe, int data)
{
	return 1 + stripe * 16 + (1 << data);
}

static int seed_array(void)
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
	return 0;
}

static int exercise_files(void)
{
	int dev = open(DEV, O_RDONLY);
	CHECK(dev >= 0);
	int result = run_ext4(DEV, dev, dev);
	if (result)
		umount(DIR);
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

static int verify_reads(int fd)
{
	for (int i = 0; i < 3; i++)
		CHECK(verify(fd, ((off_t)i << 44) + (1LL << 29), 0xa0+i) == 0);

	/* Each disk carries data in three of the four stripes. Reading every
	 * data chunk forces reconstruction even if a seed file was on parity.
	 */
	for (int s = 0; s < 4; s++)
		for (int d = 0; d < 3; d++) {
			off_t off = ((STRIPES - 4 + s) * 3 + d) * CHUNK;
			for (int j = 0; j < CHUNK; j += sizeof(buf))
				CHECK(verify(fd, off + j, pattern(s, d)) == 0);
		}
	return 0;
}

static int degraded(int missing)
{
	uint64_t bytes;
	int readonly = 0;
	char state[8], path[128];

	CHECK(assemble(missing) == 0);
	int status = open(MD "degraded", O_RDONLY);
	CHECK(status >= 0);
	CHECK(read(status, state, sizeof(state)) == 2 && !memcmp(state, "1\n", 2));
	CHECK(close(status) == 0);
	for (int i = 0; i < 4; i++) {
		snprintf(path, sizeof(path), MD "dev-loop%d/slot", i);
		int slot = open(path, O_RDONLY);
		if (slot < 0) {
			if (i == missing && errno == ENOENT)
				continue;
			perror(path);
			return 1;
		}
		ssize_t count = read(slot, state, sizeof(state));
		CHECK(close(slot) == 0);
		if (i == missing || count != 2 || state[0] != '0' + i || state[1] != '\n') {
			fprintf(stderr, "Unexpected RAID membership at %s\n", path);
			return 1;
		}
	}
	printf("Verified three active slots without loop%d\n", missing);

	int dev = open(DEV, O_RDONLY);
	CHECK(dev >= 0);
	int ok = ioctl(dev, BLKROGET, &readonly) == 0 && readonly &&
		 ioctl(dev, BLKGETSIZE64, &bytes) == 0 && bytes == CAPACITY;
	CHECK(close(dev) == 0);
	CHECK(ok);

	/* Check the files before warming md0's page cache with raw reads. */
	CHECK(mount(DEV, DIR, "ext4", MS_RDONLY | MS_NODEV | MS_NOSUID | MS_NOEXEC,
		    "noload") == 0);
	mounted = 1;
	CHECK(exercise(-1, -1, 0) == 0);
	CHECK(umount(DIR) == 0);
	mounted = 0;
	dev = open(DEV, O_RDONLY);
	CHECK(dev >= 0);
	int failed = ioctl(dev, BLKFLSBUF, 0) || verify_reads(dev);
	CHECK(close(dev) == 0);
	CHECK(!failed);
	return 0;
}

#include "raid5-parallel.h"
#include "raid5-direct4k.h"

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "--direct4k"))
		return direct4k(0);
	if (argc == 2 && !strcmp(argv[1], "--ro4k"))
		return direct4k(1);
	if (argc == 2 && !strcmp(argv[1], "--write4k"))
		return direct4k(2);
	if (argc == 2 && !strcmp(argv[1], "--dir4k"))
		return direct4k(3);
	if (argc == 2 && !strcmp(argv[1], "--alloc4k"))
		return direct4k(4);
	if (argc == 2 && !strcmp(argv[1], "--reuse4k"))
		return direct4k(5);
	if (argc == 2 && !strcmp(argv[1], "--linear4k"))
		return direct4k(6);
	if (argc == 2 && !strcmp(argv[1], "--reclaim4k"))
		return direct4k(7);
	if (argc == 2 && !strcmp(argv[1], "--nocommit4k"))
		return direct4k(8);
	if (argc == 2 && !strcmp(argv[1], "--replay4k"))
		return direct4k(9);
	if (argc == 2 && !strcmp(argv[1], "--parallel"))
		return parallel_test();
	if (argc > 2 || (argc == 2 && strcmp(argv[1], "--degraded"))) {
		fprintf(stderr, "Usage: probe-raid5 [--degraded|--parallel|--direct4k|--ro4k|--write4k|--dir4k|--alloc4k|--reuse4k|--linear4k|--reclaim4k|--nocommit4k|--replay4k]\n");
		return 2;
	}
	puts("RAID5 probe v2: kernel-managed MD teardown");
	int failed = setup(0, 16384) || assemble(-1) || seed_array() || exercise_files();
	CHECK(stop_array() == 0);
	CHECK(!failed);
	CHECK(check_members() == 0);
	puts("PASS: 4 x 14 TB RAID5, 38 TiB ext4 remount and member parity");
	if (argc == 1)
		return 0;
	for (int i = 0; i < 4; i++) {
		printf("Testing RAID5 without loop%d\n", i);
		failed = degraded(i);
		CHECK(stop_array() == 0);
		CHECK(!failed);
		printf("PASS: missing loop%d, ext4 and reconstructed reads\n", i);
	}
	CHECK(check_members() == 0);
	puts("PASS: all four degraded RAID5 positions and final parity");
	return 0;
}
