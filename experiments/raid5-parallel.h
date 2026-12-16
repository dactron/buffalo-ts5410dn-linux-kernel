/* md1 recovery runs in the kernel while userspace writes ext4 on md0. */
#include <sys/syscall.h>
#include <time.h>

static int read_attr(const char *path, char *out, size_t len)
{
	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		perror(path);
		return 1;
	}
	ssize_t n = read(fd, out, len - 1);
	CHECK(close(fd) == 0);
	CHECK(n > 0);
	out[n] = 0;
	out[strcspn(out, "\n")] = 0;
	return 0;
}

static int expect_attr(const char *path, const char *want)
{
	char text[80];
	CHECK(read_attr(path, text, sizeof(text)) == 0);
	if (!strcmp(text, want))
		return 0;
	fprintf(stderr, "%s expected %s, got %s\n", path, want, text);
	return 1;
}

static int stop_small(void)
{
	if (small_created) {
		CHECK(put(MD1 "array_state", "clear") == 0);
		small_created = 0;
	}
	return 0;
}

/* Three nonzero columns with distinct high bits and nonzero XOR.
 * Vary the low bits across stripes and within each chunk.
 */
static unsigned char small_pattern(int stripe, int col, int page)
{
	return (0x20 << col) | ((stripe * 13 + page * 7 + col) & 31);
}

static int seed_small(int physical)
{
	uint64_t bytes;
	CHECK(assemble_array(1, 3, WRITE_DEGRADED) == 0);
	CHECK(expect_attr(MD1 "degraded", "1") == 0);
	int fd = open("/dev/md1", O_RDWR);
	CHECK(fd >= 0);
	int failed = ioctl(fd, BLKGETSIZE64, &bytes) || bytes != SMALL * 3;
	for (int stripe = 0; !failed && stripe < SMALL / CHUNK; stripe++)
		for (int col = 0; !failed && col < 3; col++)
			for (int j = 0; j < CHUNK; j += sizeof(buf)) {
				off_t offset = (3 * stripe + col) * CHUNK + j;
				memset(buf, small_pattern(stripe, col, j / sizeof(buf)), sizeof(buf));
				if (pwrite(fd, buf, sizeof(buf), offset) != sizeof(buf)) {
					perror("md1 seed");
					failed = 1;
					break;
				}
			}
	if (fsync(fd))
		failed = 1;
	CHECK(close(fd) == 0);
	CHECK(!failed);
	CHECK(stop_small() == 0);
	struct stat st;
	if (!physical)
		CHECK(fstat(files[7], &st) == 0 && st.st_blocks == 0);
	else
		for (off_t pos = 0; pos < SMALL; pos += sizeof(buf))
			CHECK(verify(files[7], pos, 0) == 0);
	puts("md1: wrote 96 MiB degraded, loop7 still blank");
	return 0;
}

/* Verify all 128 MiB after stopping MD. Compute expected physical bytes
 * from the logical patterns, including parity on every rotating member.
 */
static int verify_small(void)
{
	for (int s = 0; s < SMALL / CHUNK; s++) {
		for (int j = 0; j < CHUNK; j += sizeof(buf)) {
			unsigned char expected[4] = {0};
			int parity = 3 - s % 4;
			for (int col = 0; col < 3; col++) {
				unsigned char value = small_pattern(s, col, j / sizeof(buf));
				expected[(parity + 1 + col) % 4] = value;
				expected[parity] ^= value;
			}
			for (int i = 0; i < 4; i++)
				CHECK(verify(files[4+i], s * CHUNK + j, expected[i]) == 0);
		}
	}
	return 0;
}

static int wait_recovery(int starting)
{
	char action[40], progress[80], degraded_count[16];
	/* This ARM kernel omits time32. Use the time64 ABI explicitly. */
	const int64_t delay[2] = {0, 20000000};
	for (int i = 0; i < 3000; i++) {
		CHECK(read_attr(MD1 "sync_action", action, sizeof(action)) == 0);
		CHECK(read_attr(MD1 "sync_completed", progress, sizeof(progress)) == 0);
		CHECK(read_attr(MD1 "degraded", degraded_count, sizeof(degraded_count)) == 0);
		if (starting && !strcmp(action, "recover") && strchr(progress, '/')) {
			printf("md1: recovery running (%s sectors)\n", progress);
			return 0;
		}
		if (!strcmp(action, "idle") && !strcmp(degraded_count, "0")) {
			CHECK(!starting);
			CHECK(expect_attr(MD1 "last_sync_action", "recover") == 0);
			CHECK(expect_attr(MD1 "dev-loop7/slot", "3") == 0);
			CHECK(expect_attr(MD1 "dev-loop7/recovery_start", "none") == 0);
			return 0;
		}
		if (!(i % 250))
			printf("md1: %s, %s, degraded=%s\n", action, progress, degraded_count);
		CHECK(syscall(SYS_clock_nanosleep_time64, CLOCK_MONOTONIC, 0,
			      delay, NULL) == 0 || errno == EINTR);
	}
	fprintf(stderr, "Timed out waiting for md1 recovery\n");
	return 1;
}

/* Slot 0 owns each of the three seed-file blocks in this layout. XOR
 * the survivors after MD stops, without reading the omitted member.
 */
static int verify_survivors(void)
{
	for (int i = 0; i < 3; i++) {
		off_t logical = ((off_t)i << 44) + (1LL << 29);
		off_t chunk = logical / CHUNK, stripe = chunk / 3;
		CHECK((4 - stripe % 4 + chunk % 3) % 4 == 0);
		unsigned char recovered[sizeof(buf)] = {0};
		for (int disk = 1; disk < 4; disk++) {
			CHECK(pread(files[disk], buf, sizeof(buf), stripe * CHUNK) == sizeof(buf));
			for (size_t j = 0; j < sizeof(buf); j++)
				recovered[j] ^= buf[j];
		}
		for (size_t j = 0; j < sizeof(buf); j++)
			CHECK(recovered[j] == 0xa0 + i);
	}
	return 0;
}

static int parallel_test(void)
{
	puts("Parallel RAID5: degraded md0 writes and md1 replacement recovery");
	int failed = setup(1, 16384) || assemble_array(0, 0, WRITE_DEGRADED) ||
		     expect_attr(MD "degraded", "1") || seed_array() || seed_small(0) ||
		     assemble_array(1, -1, REBUILD);
	if (failed) {
		stop_small();
		stop_array();
		return 1;
	}
	/* Keep the recovery window long enough to observe concurrent writes. */
	int overlap = !put(MD1 "sync_speed_max", "4096") && !wait_recovery(1);
	int writes = exercise_files();
	overlap = overlap && !expect_attr(MD1 "sync_action", "recover");
	if (overlap)
		puts("md1 recovery observed before and after md0 ext4 exercise");
	int stopped = stop_array();
	writes = writes || stopped || verify_survivors() || degraded(0);
	if (stop_array())
		writes = 1;
	puts(writes ? "FAIL: degraded writes" :
	     "PASS: degraded writes, survivor XOR and fresh 38 TiB ext4 reads");

	int rebuild = wait_recovery(0);
	if (stop_small())
		rebuild = 1;
	rebuild = rebuild || verify_small();
	puts(rebuild ? "FAIL: replacement rebuild" :
	     "PASS: full 32 MiB replacement rebuild, all data and parity verified");
	CHECK(!writes && !rebuild && overlap);
	puts("PASS: concurrent degraded writes and RAID5 rebuild");
	return 0;
}
