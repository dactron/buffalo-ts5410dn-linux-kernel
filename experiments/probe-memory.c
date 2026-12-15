#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { \
	fprintf(stderr, "FAIL line %d: %s (errno %d)\n", __LINE__, #expr, errno); \
	return 1; } } while (0)

int main(void)
{
	const size_t size = getauxval(AT_PAGESZ);
	const size_t span = 4 * 1024 * 1024;
	printf("AT_PAGESZ = %zu\n", size);
	CHECK(size == 4096 || size == 16384);
	/* Fill every hardware subpage across multiple PMD boundaries. */
	volatile unsigned char *p = mmap(NULL, span, PROT_READ | PROT_WRITE,
					 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(p != MAP_FAILED);
	for (size_t i = 0; i < span; i += 4096)
		p[i] = (i / 4096) % 251;
	CHECK(mprotect((void *)p, span, PROT_READ) == 0);
	CHECK(mprotect((void *)p, span, PROT_READ | PROT_WRITE) == 0);
	pid_t child = fork();
	CHECK(child >= 0);
	if (!child) {
		for (size_t i = 0; i < span; i += 4096)
			p[i] = 255;
		_exit(0);
	}
	int status;
	CHECK(waitpid(child, &status, 0) == child && status == 0);
	for (size_t i = 0; i < span; i += 4096)
		CHECK(p[i] == (i / 4096) % 251);
	CHECK(munmap((void *)p, span) == 0);

	/* A RAM-backed file verifies mmap2's 4 KiB offset ABI. */
	char name[] = "/tmp/pages-XXXXXX";
	int fd = mkstemp(name);
	CHECK(fd >= 0 && unlink(name) == 0);
	CHECK(ftruncate(fd, 2 * size) == 0);
	CHECK(pwrite(fd, "X", 1, size) == 1);
	char *file = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, size);
	CHECK(file != MAP_FAILED && file[0] == 'X');
	CHECK(munmap(file, size) == 0);
	if (size == 16384) {
		errno = 0;
		CHECK(syscall(SYS_mmap2, NULL, size, PROT_READ, MAP_PRIVATE,
			      fd, 1) == -1 && errno == EINVAL);
	}
	close(fd);
	puts("PASS: subpages, copy-on-write and mmap2 offsets");
	return 0;
}
