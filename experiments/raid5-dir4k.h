/* Directory metadata only: reuse the existing files, no new file allocation. */
static int directory_links(const char *root, int update)
{
	for (int i = 0; i < 3; i++) {
		char dir[128], src[128], tmp[160], dst[160];
		struct stat a, b;
		snprintf(dir, sizeof(dir), "%s/win%d", root, i);
		snprintf(src, sizeof(src), "%s/slot%d", root, i);
		snprintf(tmp, sizeof(tmp), "%s/tmp", dir);
		snprintf(dst, sizeof(dst), "%s/saved%d", dir, i);
		if (update) {
			CHECK(link(src, tmp) == 0 && rename(tmp, dst) == 0);
			CHECK(link(src, tmp) == 0 && unlink(tmp) == 0);
			int dfd = open(dir, O_RDONLY | O_DIRECTORY);
			CHECK(dfd >= 0 && fsync(dfd) == 0 && close(dfd) == 0);
		}
		CHECK(stat(tmp, &a) < 0 && errno == ENOENT);
		CHECK(stat(src, &a) == 0 && stat(dst, &b) == 0);
		CHECK(a.st_ino == b.st_ino && a.st_nlink == 2);
		int fd = open(dst, O_RDONLY);
		CHECK(fd >= 0 && verify(fd, 0, 0xa0+i) == 0 && close(fd) == 0);
	}
	return 0;
}

static int check_directory_stripe(int i)
{
	off_t chunk = (((off_t)i << 44) + 196608LL * 4096) / CHUNK;
	off_t stripe = chunk / 3;
	int data = (4 - stripe % 4 + chunk % 3) % 4;
	unsigned char parity[4096] = {0};
	char name[16];
	snprintf(name, sizeof(name), "saved%d", i);
	for (int disk = 0; disk < 4; disk++) {
		CHECK(pread(files[disk], buf, sizeof(buf), stripe * CHUNK) == sizeof(buf));
		for (size_t j = 0; j < sizeof(buf); j++)
			parity[j] ^= buf[j];
		if (disk != data)
			continue;
		int found = 0;
		for (size_t j = 0; j < sizeof(buf); ) {
			CHECK(sizeof(buf) - j >= 8);
			unsigned len = buf[j+4] | (buf[j+5] << 8);
			unsigned n = buf[j+6];
			CHECK(len >= 8+n && !(len & 3) && len <= sizeof(buf)-j);
			if (buf[j] || buf[j+1] || buf[j+2] || buf[j+3]) {
				CHECK(n != 3 || memcmp(buf+j+8, "tmp", 3));
				if (n == strlen(name) && !memcmp(buf+j+8, name, n))
					found++;
			}
			j += len;
		}
		CHECK(found == 1);
	}
	for (size_t j = 0; j < sizeof(parity); j++)
		CHECK(parity[j] == 0);
	return 0;
}
