// SPDX-License-Identifier: GPL-2.0
/* Reuse the RAM probe's MD geometry, pattern generator and parity verifier. */
#define main ram_probe_main
#include "probe-raid5.c"
#undef main

#define START (100LL << 30)
#define DISK_BYTES 14000519643136ULL
static int disks[4];
static unsigned char zeros[65536], sample[65536];

static int blank(int fd, off_t start)
{
	for (off_t pos = 0; pos < SMALL; pos += sizeof(sample)) {
		CHECK(pread(fd, sample, sizeof(sample), start + pos) == sizeof(sample));
		CHECK(!memcmp(sample, zeros, sizeof(sample)));
	}
	return 0;
}

static int preflight(int write_test)
{
	struct statfs fs;
	CHECK(getauxval(AT_PAGESZ) == 16384);
	CHECK(statfs("/sys", &fs) == 0 && fs.f_type == SYSFS_MAGIC);
	FILE *parts = fopen("/proc/partitions", "r");
	CHECK(parts);
	char line[160], name[64];
	int count = 0;
	while (fgets(line, sizeof(line), parts)) {
		unsigned maj, min;
		if (sscanf(line, "%u %u %*s %63s", &maj, &min, name) != 3 || maj != 8)
			continue;
		CHECK(min < 64 && (min % 16 == 0 || min % 16 == 3));
		count++;
	}
	CHECK(!ferror(parts) && count == 8);
	fclose(parts);
	for (int i = 0; i < 4; i++) {
		char path[128], letter = 'a' + i;
		struct stat st;
		uint64_t bytes;
		snprintf(path, sizeof(path), "/sys/block/sd%c/sd%c3/start", letter, letter);
		CHECK(expect_attr(path, "314574848") == 0);
		snprintf(path, sizeof(path), "/sys/block/sd%c/sd%c3/size", letter, letter);
		CHECK(expect_attr(path, "27030190047") == 0);
		snprintf(path, sizeof(path), "/dev/sd%c", letter);
		printf("Checking %s at byte %lld\n", path, START);
		int fd = open(path, O_EXCL | (write_test ? O_RDWR : O_RDONLY));
		CHECK(fd >= 0);
		disks[i] = fd;
		CHECK(fstat(fd, &st) == 0 && S_ISBLK(st.st_mode) && st.st_rdev == makedev(8, i*16));
		CHECK(ioctl(fd, BLKGETSIZE64, &bytes) == 0 && bytes == DISK_BYTES);
		int sector;
		CHECK(ioctl(fd, BLKSSZGET, &sector) == 0 && sector == 512);
		CHECK(blank(fd, START) == 0);
	}
	puts("PASS: four matching disks and four zero-filled 32 MiB ranges");
	return 0;
}

static int bind_ranges(void)
{
	for (int i = 0; i < 4; i++) {
		char path[32];
		uint64_t bytes;
		struct loop_info64 info;
		snprintf(path, sizeof(path), "/dev/loop%d", i + 4);
		int fd = open(path, O_RDWR);
		CHECK(fd >= 0);
		struct loop_config cfg = { .fd = disks[i], .info = {
			.lo_offset = START, .lo_sizelimit = SMALL, .lo_flags = LO_FLAGS_AUTOCLEAR
		}};
		CHECK(ioctl(fd, LOOP_CONFIGURE, &cfg) == 0);
		CHECK(ioctl(fd, LOOP_GET_STATUS64, &info) == 0);
		CHECK(info.lo_number == (unsigned)i + 4 && info.lo_offset == START &&
		      info.lo_sizelimit == SMALL && !(info.lo_flags & LO_FLAGS_READ_ONLY));
		CHECK(ioctl(fd, BLKGETSIZE64, &bytes) == 0 && bytes == SMALL);
		loops[i+4] = files[i+4] = open(path, O_RDONLY);
		CHECK(loops[i+4] >= 0 && close(fd) == 0);
	}
	return 0;
}

static int flush_ranges(void)
{
	for (int i = 0; i < 4; i++) {
		CHECK(ioctl(loops[i+4], BLKFLSBUF, 0) == 0);
		CHECK(fsync(disks[i]) == 0);
		CHECK(ioctl(disks[i], BLKFLSBUF, 0) == 0);
	}
	return 0;
}

static int rebuild(void)
{
	CHECK(bind_ranges() == 0);
	CHECK(seed_small(1) == 0);
	CHECK(assemble_array(1, -1, REBUILD) == 0);
	CHECK(wait_recovery(0) == 0);
	CHECK(stop_small() == 0);
	CHECK(flush_ranges() == 0);
	CHECK(verify_small() == 0);
	puts("PASS: physical RAID5 replacement, all 128 MiB data and parity verified");
	for (int i = 0; i < 4; i++) {
		char path[32];
		snprintf(path, sizeof(path), "/dev/loop%d", i+4);
		int fd = open(path, O_RDWR);
		CHECK(fd >= 0);
		for (off_t pos = 0; pos < SMALL; pos += sizeof(zeros))
			CHECK(pwrite(fd, zeros, sizeof(zeros), pos) == sizeof(zeros));
		CHECK(fsync(fd) == 0 && close(fd) == 0);
	}
	CHECK(flush_ranges() == 0);
	for (int i = 0; i < 4; i++)
		CHECK(blank(disks[i], START) == 0);
	puts("PASS: all four scratch ranges restored to zero");
	return 0;
}

int main(int argc, char **argv)
{
	setbuf(stdout, NULL);
	int run = argc == 2 && !strcmp(argv[1], "--write-scratch");
	if (argc != 1 && !run)
		return 2;
	CHECK(preflight(run) == 0);
	if (!run)
		return 0;
	int result = rebuild();
	if (stop_small())
		return 1;
	return result;
}
