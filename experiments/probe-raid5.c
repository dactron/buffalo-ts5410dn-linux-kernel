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
	char path[128];
	uint64_t bytes;
	CHECK(getauxval(AT_PAGESZ) == 16384);
	CHECK(statfs("/tmp", &fs) == 0 && fs.f_type == TMPFS_MAGIC);
	CHECK(statfs("/sys", &fs) == 0 && fs.f_type == SYSFS_MAGIC);
	CHECK(statfs(DIR, &fs) == 0 && fs.f_type != EXT4_SUPER_MAGIC);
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
	}
	return 0;
}

/* The four loop handles stay open between runs. Reassemble with the
 * original slot numbers, leaving the omitted device entirely out of MD.
 */
static int assemble(int missing)
{
	char path[128], value[64], size[32];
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
		struct stat st;
		if (i == missing)
			continue;
		CHECK(fstat(loops[i], &st) == 0);
		snprintf(value, sizeof(value), "7:%u", minor(st.st_rdev));
		CHECK(put(MD "new_dev", value) == 0);
		snprintf(path, sizeof(path), MD "dev-loop%d/size", i);
		CHECK(put(path, size) == 0);
		snprintf(path, sizeof(path), MD "dev-loop%d/slot", i);
		snprintf(value, sizeof(value), "%d", i);
		CHECK(put(path, value) == 0);
	}
	/* Initially all members are zero. Later assemblies follow a clean
	 * unmount, MD stop and independent parity checks on this same set.
	 */
	CHECK(put(MD "resync_start", "none") == 0);
	CHECK(put(MD "array_state", missing < 0 ? "active" : "readonly") == 0);
	return 0;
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

int main(int argc, char **argv)
{
	if (argc > 2 || (argc == 2 && strcmp(argv[1], "--degraded"))) {
		fprintf(stderr, "Usage: probe-raid5 [--degraded]\n");
		return 2;
	}
	puts("RAID5 probe v2: kernel-managed MD teardown");
	int failed = setup() || assemble(-1) || exercise_array();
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
