/* Each selected group starts 32 GiB into a different 16 TiB window. */
static int allocation_files(int create, unsigned char pattern_base)
{
	for (int i = 0; i < 3; i++) {
		unsigned ino = (16 + 8192*i)*16 + 1;
		char dir[64], path[96], goal[32];
		struct stat st;
		snprintf(dir, sizeof(dir), DIR "/win%d", i);
		snprintf(path, sizeof(path), "%s/fresh", dir);
		if (create) {
			snprintf(goal, sizeof(goal), "%u\n", ino);
			CHECK(put("/sys/fs/ext4/md0/inode_goal", goal) == 0);
			int fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
			CHECK(fd >= 0);
			memset(buf, pattern_base+i, sizeof(buf));
			CHECK(write(fd, buf, sizeof(buf)) == sizeof(buf));
			CHECK(fsync(fd) == 0 && close(fd) == 0);
			fd = open(dir, O_RDONLY | O_DIRECTORY);
			CHECK(fd >= 0 && fsync(fd) == 0 && close(fd) == 0);
		}
		int fd = open(path, O_RDONLY);
		CHECK(fd >= 0 && fstat(fd, &st) == 0);
		printf("win%d fresh inode %lu (goal %u)\n", i, (unsigned long)st.st_ino, ino);
		CHECK(st.st_ino == ino && st.st_size == sizeof(buf));
		CHECK(verify(fd, 0, pattern_base+i) == 0 && close(fd) == 0);
	}
	if (create)
		CHECK(put("/sys/fs/ext4/md0/inode_goal", "0\n") == 0);
	return 0;
}

/* Return the data block in buf after checking all four member slices. */
static int allocation_block(uint64_t block)
{
	off_t pos = block * 4096;
	off_t chunk = pos / CHUNK, stripe = chunk / 3;
	int data = (4 - stripe % 4 + chunk % 3) % 4;
	unsigned char parity[4096] = {0};
	for (int k = 1; k <= 4; k++) {
		int disk = (data + k) % 4;
		CHECK(pread(files[disk], buf, sizeof(buf),
			    stripe * CHUNK + pos % CHUNK) == sizeof(buf));
		for (size_t j = 0; j < sizeof(buf); j++)
			parity[j] ^= buf[j];
	}
	for (size_t j = 0; j < sizeof(buf); j++)
		CHECK(!parity[j]);
	return 0;
}

static unsigned get16(unsigned p)
{
	return buf[p] | (buf[p+1] << 8);
}

static uint64_t get32(unsigned p)
{
	return get16(p) | ((uint64_t)get16(p+2) << 16);
}

static int check_allocations(void)
{
	for (int i = 0; i < 3; i++) {
		uint64_t base = ((uint64_t)i << 32) + 8388608;
		CHECK(allocation_block(base) == 0 && (buf[512] & 1));
		CHECK(allocation_block(base+16) == 0 && (buf[0] & 1));
		CHECK(allocation_block(base+32) == 0);
		CHECK(S_ISREG(get16(0)) && get32(4) == 4096 && get16(26) == 1);
		CHECK(get16(40) == 0xf30a && get16(42) == 1 && get16(46) == 0);
		CHECK(get32(52) == 0 && get16(56) == 1);
		uint64_t physical = ((uint64_t)get16(58) << 32) | get32(60);
		printf("win%d fresh extent block %llu\n", i, (unsigned long long)physical);
		CHECK(physical == base+65536);
		CHECK(check_stripe(physical*4096, 0xc0+i) == 0);
	}
	puts("PASS: new inode and cluster bitmaps, extents, data and RAID5 parity");
	return 0;
}
