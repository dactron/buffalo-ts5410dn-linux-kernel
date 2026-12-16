/* One flex group per window. Fixture descriptors place all 16 block
 * bitmaps first, then 16 inode bitmaps and 16 single-block inode tables. */
static int cluster_state(uint64_t base, uint64_t block, int allocated)
{
	CHECK(block >= base + 48 && block < base + (16ULL << 19));
	CHECK(!(block & 15));
	unsigned group = (block - base) >> 19;
	unsigned bit = (block & 524287) >> 4;
	CHECK(allocation_block(base + group) == 0);
	CHECK(!!(buf[bit / 8] & (1U << (bit % 8))) == allocated);
	return 0;
}

enum reuse_phase { FIRST, RELEASED, REPLACED };

static int reuse_members(enum reuse_phase phase, uint64_t first[3], int *same)
{
	*same = 0;
	for (int i = 0; i < 3; i++) {
		uint64_t base = ((uint64_t)i << 32) + 8388608;
		CHECK(allocation_block(base + 16) == 0);
		CHECK(!!(buf[0] & 1) == (phase != RELEASED));
		if (phase == RELEASED) {
			CHECK(cluster_state(base, first[i], 0) == 0);
			continue;
		}
		CHECK(allocation_block(base + 32) == 0);
		CHECK(S_ISREG(get16(0)) && get32(4) == 4096 && get16(26) == 1);
		CHECK(get16(40) == 0xf30a && get16(42) == 1 && get16(46) == 0);
		CHECK(get32(52) == 0 && get16(56) == 1);
		uint64_t block = ((uint64_t)get16(58) << 32) | get32(60);
		printf("win%d %s block %llu\n", i, phase == FIRST ? "first" : "replacement",
		       (unsigned long long)block);
		CHECK(cluster_state(base, block, 1) == 0);
		CHECK(check_stripe(block * 4096, (phase == FIRST ? 0xc0 : 0xd0)+i) == 0);
		if (phase == FIRST)
			first[i] = block;
		else if (block == first[i])
			(*same)++;
		else
			CHECK(cluster_state(base, first[i], 0) == 0);
	}
	return 0;
}

static int reuse_files(void)
{
	uint64_t first[3] = {0};
	int same;
	CHECK(reuse_members(FIRST, first, &same) == 0);
	for (int phase = RELEASED; phase <= REPLACED; phase++) {
		CHECK(assemble(-1) == 0);
		CHECK(mount(DEV, DIR, "ext4", MS_NODEV | MS_NOSUID | MS_NOEXEC,
			    "noinit_itable,data=ordered") == 0);
		mounted = 1;
		if (phase == RELEASED)
			CHECK(allocation_files(0, 0xc0) == 0);
		for (int i = 0; i < 3; i++) {
			char path[96];
			struct stat st;
			snprintf(path, sizeof(path), DIR "/win%d/fresh", i);
			if (phase == RELEASED)
				CHECK(unlink(path) == 0);
			CHECK(stat(path, &st) < 0 && errno == ENOENT);
		}
		if (phase == REPLACED) {
			CHECK(put("/sys/fs/ext4/md0/mb_group_prealloc", "1\n") == 0);
			CHECK(allocation_files(1, 0xd0) == 0);
		}
		CHECK(stop_array() == 0);
		CHECK(reuse_members(phase, first, &same) == 0);
		if (phase == RELEASED)
			puts("PASS: three inodes and clusters freed after unlink");
	}
	printf("Observed same-cluster reuse in %d/3 windows\n", same);
	puts("PASS: allocator-selected extents, replacement data, bitmaps and parity");
	return 0;
}
