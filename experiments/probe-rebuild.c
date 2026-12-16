// SPDX-License-Identifier: GPL-2.0
/* Reuse the RAM probe's MD geometry, pattern generator and parity verifier. */
#define main ram_probe_main
#include "probe-raid5.c"
#undef main

#define GIB (1LL << 30)
#define MIB (1LL << 20)
static off_t scratch[4];
#define DISK_BYTES 14000519643136ULL
static int disks[4];
static unsigned char zeros[65536], sample[65536];

/* A short read or I/O error aborts the search. Only data skips a candidate. */
static int check_zero(int fd, off_t pos)
{
	ssize_t n = pread(fd, sample, sizeof(sample), pos);
	if (n != sizeof(sample)) {
		fprintf(stderr, "Read at byte %lld returned %zd\n", (long long)pos, n);
		if (n < 0)
			perror("pread");
		return -1;
	}
	return memcmp(sample, zeros, sizeof(sample)) ? 1 : 0;
}

static int check_range(int disk, off_t start)
{
	for (off_t pos = 0; pos < SMALL; pos += sizeof(sample)) {
		int status = check_zero(disks[disk], start + pos);
		if (status)
			return status;
	}
	return 0;
}

static int allowed(off_t start)
{
	return start >= GIB && start <= 150 * GIB - SMALL &&
	       start != 100 * GIB && start % SMALL == 0;
}

static int select_ranges(const off_t *requested)
{
	for (int i = 0; i < 4; i++) {
		off_t pos = requested ? requested[i] : GIB;
		CHECK(allowed(pos));
		for (; pos < 150 * GIB; pos += SMALL) {
			if (!allowed(pos))
				continue;
			if (!requested && !(pos % (16 * GIB)))
				printf("Scanning sd%c at %lld GiB\n", 'a'+i, pos / GIB);
			int status = check_range(i, pos);
			if (!status)
				break;
			if (status < 0 || requested) {
				fprintf(stderr, "sd%c range failed at %lld MiB. No writes.\n",
					'a'+i, pos / MIB);
				return 1;
			}
		}
		if (!allowed(pos)) {
			fprintf(stderr, "No blank candidate on sd%c. No writes.\n", 'a'+i);
			return 1;
		}
		scratch[i] = pos;
		printf("sd%c blank 32 MiB at %lld MiB\n", 'a'+i, pos / MIB);
	}
	puts("PASS: four zero-filled 32 MiB ranges");
	if (!requested)
		printf("Manual write command: /bin/probe-rebuild --write-mib %lld %lld %lld %lld\n",
		       scratch[0]/MIB, scratch[1]/MIB, scratch[2]/MIB, scratch[3]/MIB);
	return 0;
}

static int preflight(const off_t *requested)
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
		printf("Checking geometry of %s\n", path);
		int fd = open(path, O_EXCL | (requested ? O_RDWR : O_RDONLY));
		CHECK(fd >= 0);
		disks[i] = fd;
		CHECK(fstat(fd, &st) == 0 && S_ISBLK(st.st_mode) && st.st_rdev == makedev(8, i*16));
		CHECK(ioctl(fd, BLKGETSIZE64, &bytes) == 0 && bytes == DISK_BYTES);
		int sector;
		CHECK(ioctl(fd, BLKSSZGET, &sector) == 0 && sector == 512);
	}
	return select_ranges(requested);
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
			.lo_offset = scratch[i], .lo_sizelimit = SMALL, .lo_flags = LO_FLAGS_AUTOCLEAR
		}};
		CHECK(ioctl(fd, LOOP_CONFIGURE, &cfg) == 0);
		CHECK(ioctl(fd, LOOP_GET_STATUS64, &info) == 0);
		CHECK(info.lo_number == (unsigned)i + 4 && info.lo_offset == (uint64_t)scratch[i] &&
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
		CHECK(check_range(i, scratch[i]) == 0);
	puts("PASS: all four scratch ranges restored to zero");
	return 0;
}

#ifndef REBUILD_TEST
int main(int argc, char **argv)
{
	setbuf(stdout, NULL);
	if (argc == 1)
		return preflight(NULL);
	CHECK(argc == 6 && !strcmp(argv[1], "--write-mib"));
	off_t requested[4];
	for (int i = 0; i < 4; i++) {
		char *end;
		long n = strtol(argv[i+2], &end, 10);
		CHECK(!*end && n >= 1024 && n < 150 * 1024);
		requested[i] = n * MIB;
		CHECK(allowed(requested[i]));
	}
	CHECK(preflight(requested) == 0);
	int result = rebuild();
	if (stop_small())
		return 1;
	return result;
}
#endif
