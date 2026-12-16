// SPDX-License-Identifier: GPL-2.0
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <fcntl.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define SAMPLE 65536
static unsigned char direct[SAMPLE] __attribute__((aligned(16384)));
static unsigned char cached[SAMPLE];

static int compare_reads(int fd, int raw, uint64_t size)
{
	if (size < SAMPLE * 3 || size % 4096 || size > INT64_MAX) {
		fprintf(stderr, "Unsupported capacity %llu\n", (unsigned long long)size);
		return 1;
	}
	off_t offsets[] = { 0, size / 2 / SAMPLE * SAMPLE, size - SAMPLE };

	for (unsigned i = 0; i < 3; i++) {
		off_t pos = offsets[i];
		printf("  byte %lld\n", (long long)pos);
		ssize_t n = pread(raw, direct, SAMPLE, pos);
		if (n == SAMPLE)
			n = pread(fd, cached, SAMPLE, pos);
		if (n < 0) {
			perror("pread");
			return 1;
		}
		if (n != SAMPLE || memcmp(direct, cached, SAMPLE)) {
			fprintf(stderr, "Short read or data mismatch\n");
			return 1;
		}
	}
	return 0;
}

int main(void)
{
	int failed = 0;
	setbuf(stdout, NULL);
	for (char disk = 'a'; disk <= 'd'; disk++) {
		char path[] = "/dev/sda";
		path[7] = disk;
		int ro = 1;
		uint64_t size;
		int fd = open(path, O_RDONLY);
		if (fd < 0) {
			perror(path);
			failed++;
			continue;
		}
		if (ioctl(fd, BLKROSET, &ro) || ioctl(fd, BLKROGET, &ro) ||
		    ioctl(fd, BLKGETSIZE64, &size)) {
			perror(path);
			failed++;
		} else if (!ro) {
			fprintf(stderr, "%s still writable\n", path);
			failed++;
		} else {
			printf("%s read-only, %llu bytes\n", path, (unsigned long long)size);
			int raw = open(path, O_RDONLY | O_DIRECT);
			if (raw < 0) {
				perror(path);
				failed++;
			} else {
				failed += compare_reads(fd, raw, size);
				close(raw);
			}
		}
		close(fd);
	}
	if (!failed)
		puts("PASS: direct and buffered reads on four read-only disks");
	return !!failed;
}
