#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern void write_pte(uint64_t *, uint64_t);
static uint64_t page[2048] __attribute__((aligned(16384)));
static uint64_t expected[2048];

static void check(unsigned i, uint64_t input, uint64_t result)
{
	write_pte(page + i, input);
	expected[i] = result;
	for (unsigned j = 0; j < 4; j++)
		expected[1536 + i * 4 + j] = result + ((result & 1) ? 4096 * j : 0);
	assert(!memcmp(page, expected, sizeof(page)));
}

int main(void)
{
	const uint64_t dirty = 1ULL << 55, ro = 1ULL << 58, none = 1ULL << 57;
	for (unsigned i = 0; i < 128; i++) {
		uint64_t p = 0x2ffe00003ULL + i * 16384;
		check(i, p, p | 128);
		check(i, p | dirty, p | dirty);
		check(i, p | dirty | ro, p | dirty | ro | 128);
		check(i, p | none, (p | none) & ~1ULL);
		check(i, 0x12345678, 0x12345678);
		check(i, 0, 0);
	}
	puts("All 128 PTE slots passed six transitions each");
}
