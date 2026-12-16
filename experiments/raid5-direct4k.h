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

static int overwrite_files(const char *dir)
{
	for (int i = 0; i < 3; i++) {
		char path[128];
		snprintf(path, sizeof(path), "%s/slot%d", dir, i);
		int fd = open(path, O_RDWR);
		CHECK(fd >= 0 && verify(fd, 0, 0x30+i) == 0);
		memset(buf, 0xa0+i, sizeof(buf));
		CHECK(pwrite(fd, buf, sizeof(buf), 0) == sizeof(buf));
		CHECK(fsync(fd) == 0 && close(fd) == 0);
	}
	return 0;
}

#include "raid5-dir4k.h"
#include "raid5-alloc4k.h"
#include "raid5-reuse4k.h"
#include "raid5-replay4k.h"

static int overwrite_array(int dirs)
{
	CHECK(mount(DEV, DIR, "ext4", MS_NODEV | MS_NOSUID | MS_NOEXEC,
		    reuse_options(dirs == 4)) == 0);
	mounted = 1;
	CHECK(overwrite_files(DIR) == 0);
	if (dirs)
		CHECK(directory_links(DIR, 1) == 0);
	if (dirs >= 3)
		CHECK(put("/sys/fs/ext4/md0/mb_group_prealloc", "1\n") == 0);
	if (dirs >= 2)
		CHECK(allocation_files(1, 0xc0) == 0);
	CHECK(umount(DIR) == 0);
	mounted = 0;
	CHECK(stop_array() == 0);
	for (int i = 0; i < 3; i++)
		CHECK(check_stripe(((off_t)i << 44) + (1LL << 29), 0xa0+i) == 0);
	if (dirs) {
		for (int i = 0; i < 3; i++)
			CHECK(check_directory_stripe(i) == 0);
		puts("PASS: three raw directories and RAID5 parity after MD stop");
	}
	if (dirs == 2)
		CHECK(check_allocations() == 0);
	if (dirs >= 3)
		CHECK(reuse_files(dirs == 4, dirs == 5) == 0);
	puts("PASS: ext4 overwrites, raw member data and parity after MD stop");
	return 0;
}

static int read_window_files(int windows)
{
	int fd;

	CHECK(mount(DEV, DIR, "ext4", MS_RDONLY | MS_NODEV | MS_NOSUID | MS_NOEXEC,
		    "noload") == 0);
	mounted = 1;
	for (int i = 0; i < 3; i++) {
		char path[64];
		snprintf(path, sizeof(path), DIR "/slot%d", i);
		fd = open(path, O_RDONLY);
		CHECK(fd >= 0 && verify(fd, 0, (windows >= 2 && windows < 8 ? 0xa0 : 0x30)+i) == 0 && close(fd) == 0);
	}
	if (windows >= 8) {
		CHECK(replay_names(windows == 9) == 0);
	} else if (windows >= 3) {
		CHECK(directory_links(DIR, 0) == 0);
		puts("PASS: saved links and file contents after reassembly");
		if (windows >= 4)
			CHECK(allocation_files(0, windows >= 5 ? 0xd0 : 0xc0) == 0);
	}
	CHECK(umount(DIR) == 0);
	mounted = 0;
	return 0;
}

static int direct_array(int windows)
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
	if (windows >= 8)
		CHECK(prepare_replay(fd, windows == 9) == 0);
	CHECK(close(fd) == 0);
	/* A writable device must still fail the geometry check, even for
	 * a read-only mount. A successful mount here is a failed guard. */
	if (!mount(DEV, DIR, "ext4", MS_RDONLY | MS_NODEV | MS_NOSUID | MS_NOEXEC,
		   "noload")) {
		mounted = 1;
		fprintf(stderr, "Unexpected mount on writable MD device\n");
		return 1;
	}
	CHECK(errno == EFBIG);
	puts("CONTROL: ext4 rejected 38 TiB on writable md0 with EFBIG");
	if (!windows)
		return 0;
	if (windows >= 8)
		CHECK(recover_array(windows == 9) == 0);
	else if (windows >= 2)
		CHECK(overwrite_array(windows - 2) == 0);
	for (int pass = 0; pass < 2; pass++) {
		int ro = 0;
		CHECK(stop_array() == 0);
		CHECK(assemble_array(0, -1, READ_DEGRADED) == 0);
		fd = open(DEV, O_RDONLY);
		CHECK(fd >= 0 && ioctl(fd, BLKROGET, &ro) == 0 && ro);
		CHECK(close(fd) == 0);
		CHECK(read_window_files(windows) == 0);
		printf("PASS: 38 TiB read-only ext4, three seed files, pass %d\n", pass+1);
	}
	return 0;
}

static int direct4k(int windows)
{
	CHECK(getauxval(AT_PAGESZ) == 4096);
	int failed = setup(0, 4096) || assemble(-1) || direct_array(windows);
	CHECK(stop_array() == 0);
	return failed;
}
