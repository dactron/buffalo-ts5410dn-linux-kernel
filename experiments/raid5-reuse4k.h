/* The inode goal does not constrain the data group. Resolve its bitmap
 * using the 64-byte group descriptor in the fixture's primary GDT. */
static int cluster_state(uint64_t block, int allocated)
{
	CHECK(block && block < (IMAGE >> 12) && !(block & 15));
	unsigned group = block >> 19;
	unsigned bit = (block & 524287) >> 4;
	unsigned offset = (group % 64) * 64;
	CHECK(allocation_block(1 + group / 64) == 0);
	uint64_t bitmap = get32(offset) | (get32(offset + 32) << 32);
	CHECK(bitmap && bitmap < (IMAGE >> 12));
	CHECK(!(get16(offset + 18) & 2)); /* EXT4_BG_BLOCK_UNINIT */
	CHECK(allocation_block(bitmap) == 0);
	CHECK(!!(buf[bit / 8] & (1U << (bit % 8))) == allocated);
	return 0;
}

static const char *reuse_options(int linear)
{
	return linear ? "noinit_itable,data=ordered,mb_optimize_scan=0" :
			"noinit_itable,data=ordered";
}

enum reuse_phase { FIRST, RELEASED, REPLACED };

static int reuse_members(enum reuse_phase phase, uint64_t first[3], int *same)
{
	uint64_t current[3] = {0};
	unsigned mask = 0;
	*same = 0;
	for (int i = 0; i < 3; i++) {
		uint64_t base = ((uint64_t)i << 32) + 8388608;
		CHECK(allocation_block(base + 16) == 0);
		CHECK(!!(buf[0] & 1) == (phase != RELEASED));
		if (phase == RELEASED) {
			CHECK(cluster_state(first[i], 0) == 0);
			continue;
		}
		CHECK(allocation_block(base + 32) == 0);
		CHECK(S_ISREG(get16(0)) && get32(4) == 4096 && get16(26) == 1);
		CHECK(get16(40) == 0xf30a && get16(42) == 1 && get16(46) == 0);
		CHECK(get32(52) == 0 && get16(56) == 1);
		uint64_t block = ((uint64_t)get16(58) << 32) | get32(60);
		printf("win%d %s block %llu\n", i, phase == FIRST ? "first" : "replacement",
		       (unsigned long long)block);
		CHECK(cluster_state(block, 1) == 0);
		CHECK(check_stripe(block * 4096, (phase == FIRST ? 0xc0 : 0xd0)+i) == 0);
		for (int j = 0; j < i; j++)
			CHECK(current[j] != block);
		current[i] = block;
		mask |= 1U << (block >> 32);
		if (phase == FIRST)
			first[i] = block;
		else if (block == first[i])
			(*same)++;
	}
	if (phase != RELEASED)
		printf("Data window mask 0x%x (0x7 covers all three)\n", mask);
	if (phase == REPLACED) {
		for (int i = 0; i < 3; i++) {
			int taken = 0;
			for (int j = 0; j < 3; j++)
				taken |= first[i] == current[j];
			if (!taken)
				CHECK(cluster_state(first[i], 0) == 0);
		}
	}
	return 0;
}

static int controlled_placement(const uint64_t first[3], int same)
{
	for (int i = 0; i < 3; i++)
		CHECK(first[i] == ((uint64_t)i << 32) + 8454144);
	CHECK(same == 3);
	return 0;
}

static int reuse_files(int linear, int controlled)
{
	uint64_t first[3] = {0};
	int same;
	CHECK(reuse_members(FIRST, first, &same) == 0);
	for (int phase = RELEASED; phase <= REPLACED; phase++) {
		CHECK(assemble(-1) == 0);
		CHECK(mount(DEV, DIR, "ext4", MS_NODEV | MS_NOSUID | MS_NOEXEC,
			    reuse_options(linear)) == 0);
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
	printf("Observed same-cluster reuse for %d/3 files\n", same);
	if (controlled) {
		CHECK(controlled_placement(first, same) == 0);
		puts("PASS: verified free and same-cluster reuse in all three windows");
	} else {
		puts("PASS: allocator-selected extents, replacement data, bitmaps and parity");
	}
	return 0;
}
