/* Capture home and journal images independently before any ext4 mount. */
static unsigned char expected_dirs[3][4096];

static int prepare_replay(int fd, int commit)
{
	printf("Journal fixture: %s commit record\n", commit ? "with" : "without");
	CHECK(pread(fd, buf, sizeof(buf), 0) == sizeof(buf) && (buf[1120] & 4));
	for (int i = 0; i < 3; i++) {
		off_t home = ((off_t)i << 44) + 196608LL*4096;
		CHECK(pread(fd, buf, sizeof(buf), home) == sizeof(buf));
		CHECK(buf[30] == 6 && !memcmp(buf+32, "before", 6));
		if (!commit)
			memcpy(expected_dirs[i], buf, sizeof(buf));
		CHECK(pread(fd, buf, sizeof(buf), (262146LL+i)*4096) == sizeof(buf));
		CHECK(buf[30] == 5 && !memcmp(buf+32, "after", 5));
		if (commit)
			memcpy(expected_dirs[i], buf, sizeof(buf));
	}
	CHECK(pread(fd, buf, sizeof(buf), 262149LL*4096) == sizeof(buf));
	CHECK(!memcmp(buf, "\xc0\x3b\x39\x98\0\0\0\2\0\0\0\1", 12));
	if (!commit) {
		memset(buf, 0, sizeof(buf));
		CHECK(pwrite(fd, buf, sizeof(buf), 262149LL*4096) == sizeof(buf));
		CHECK(fsync(fd) == 0);
	}
	return 0;
}

static int replay_names(int commit)
{
	for (int i = 0; i < 3; i++) {
		char path[96];
		struct stat st;
		snprintf(path, sizeof(path), DIR "/win%d/%s", i, commit ? "before" : "after");
		CHECK(stat(path, &st) < 0 && errno == ENOENT);
		snprintf(path, sizeof(path), DIR "/win%d/%s", i, commit ? "after" : "before");
		int fd = open(path, O_RDONLY);
		CHECK(fd >= 0 && verify(fd, 0, 0x30+i) == 0 && close(fd) == 0);
	}
	return 0;
}

static int recover_array(int commit)
{
	CHECK(mount(DEV, DIR, "ext4", MS_NODEV | MS_NOSUID | MS_NOEXEC,
		    "noinit_itable,data=ordered") == 0);
	mounted = 1;
	CHECK(replay_names(commit) == 0);
	CHECK(stop_array() == 0);
	CHECK(allocation_block(0) == 0 && !(buf[1120] & 4));
	for (int i = 0; i < 3; i++) {
		CHECK(allocation_block(((uint64_t)i << 32) + 196608) == 0);
		CHECK(!memcmp(buf, expected_dirs[i], sizeof(buf)));
	}
	puts(commit ? "PASS: committed replay, three raw directories and parity" :
		      "PASS: missing commit preserved all three directories and parity");
	return 0;
}
