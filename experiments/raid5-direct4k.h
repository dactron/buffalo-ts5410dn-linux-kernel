/* Stock ARM32 control. Reuse the sparse RAM array and the 38 TiB image. */
static const off_t sentinel[] = {
	0, (16LL << 40) - 4096, 16LL << 40,
	(32LL << 40) - 4096, 32LL << 40, CAPACITY - 4096,
};

static int direct_patterns(int fd, int write_pass)
{
	for (unsigned i = 0; i < sizeof(sentinel)/sizeof(*sentinel); i++) {
		unsigned char value = 0x70 + i;
		if (write_pass) {
			memset(buf, value, sizeof(buf));
			CHECK(pwrite(fd, buf, sizeof(buf), sentinel[i]) == sizeof(buf));
		} else {
			CHECK(verify(fd, sentinel[i], value) == 0);
		}
	}
	return 0;
}

static int direct_array(void)
{
	uint64_t bytes;
	struct stat st;
	int fd = open(DEV, O_RDWR | O_DIRECT);
	CHECK(fd >= 0 && fstat(fd, &st) == 0);
	CHECK(S_ISBLK(st.st_mode) && major(st.st_rdev) == 9 && minor(st.st_rdev) == 0);
	CHECK(ioctl(fd, BLKGETSIZE64, &bytes) == 0);
	printf("4 KiB RAID5 capacity %llu bytes\n", (unsigned long long)bytes);
	CHECK(bytes == CAPACITY);
	CHECK(direct_patterns(fd, 1) == 0 && fsync(fd) == 0);
	CHECK(close(fd) == 0 && stop_array() == 0);
	for (unsigned i = 0; i < sizeof(sentinel)/sizeof(*sentinel); i++)
		CHECK(check_stripe(sentinel[i], 0x70+i) == 0);
	CHECK(assemble(-1) == 0);
	fd = open(DEV, O_RDWR | O_DIRECT);
	CHECK(fd >= 0 && direct_patterns(fd, 0) == 0);
	puts("PASS: direct I/O, member offsets and parity across 16 and 32 TiB");
	/* Use a fresh array for ext4 so the sentinels cannot affect the image. */
	CHECK(close(fd) == 0 && stop_array() == 0);
	for (int i = 0; i < 4; i++) {
		CHECK(close(loops[i]) == 0);
		CHECK(close(files[i]) == 0);
	}
	CHECK(setup(0, 4096) == 0 && assemble(-1) == 0);
	fd = open(DEV, O_RDWR | O_DIRECT);
	CHECK(fd >= 0 && unpack(fd, IMAGE) == 0 && fsync(fd) == 0);
	for (int i = 0; i < 3; i++)
		CHECK(verify(fd, ((off_t)i << 44) + (1LL << 29), 0x30+i) == 0);
	CHECK(close(fd) == 0);
	if (mount(DEV, DIR, "ext4", MS_RDONLY | MS_NODEV | MS_NOSUID | MS_NOEXEC,
		  "noload") < 0) {
		CHECK(errno == EFBIG);
		puts("CONTROL: ext4 rejected 38 TiB with EFBIG as expected on stock ARM32");
		return 0;
	}
	mounted = 1;
	for (int i = 0; i < 3; i++) {
		char path[64];
		snprintf(path, sizeof(path), DIR "/slot%d", i);
		fd = open(path, O_RDONLY);
		CHECK(fd >= 0 && verify(fd, 0, 0x30+i) == 0 && close(fd) == 0);
	}
	puts("PASS: 38 TiB ext4 read-only mount and three seed files");
	return 0;
}

static int direct4k(void)
{
	CHECK(getauxval(AT_PAGESZ) == 4096);
	int failed = setup(0, 4096) || assemble(-1) || direct_array();
	CHECK(stop_array() == 0);
	return failed;
}
