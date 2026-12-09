/* Host test for head112 decode refusal and h112_age_ms. Not for the kernel. */
#include <stdio.h>
#include <string.h>
#include "head112.h"
static int fail;
#define EXPECT(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); fail = 1; } } while (0)
int main(void)
{
	unsigned char m[112];
	struct h112_report r;
	h112_u64 a = 77;
	unsigned n;

	memset(m, 0, sizeof(m));
	m[0] = 1; m[3] = 0x7f; m[4] = 115; m[8] = 1; m[11] = 0x7f;
	m[12] = 0x0d; m[14] = 1; m[16] = 92;
	m[20] = 0x0f; m[21] = 0x10; m[22] = 1;
	EXPECT(head112_decode(m, 112, &r) == H112_OK);
	for (n = 0; n <= 200; n++)
		if (n != 112)
			EXPECT(head112_decode(m, n, &r) == H112_NOT_OWNED);
	m[44] = 5;
	EXPECT(head112_decode(m, 112, &r) == H112_NOT_OWNED);
	m[44] = 0; m[45] = 1; /* 256 */
	EXPECT(head112_decode(m, 112, &r) == H112_NOT_OWNED);
	EXPECT(h112_age_ms(0, 0, 10, &a) == -1 && a == 77);
	EXPECT(h112_age_ms(1, 5, 4, &a) == -1 && a == 77);
	EXPECT(h112_age_ms(1, 1000000, 1000000, &a) == 0 && a == 0);
	EXPECT(h112_age_ms(1, 0, 2999999999ULL, &a) == 0 && a == 2999);
	EXPECT(h112_age_ms(1, 1, 2, 0) == -1);
	puts(fail ? "FAIL" : "OK");
	return fail;
}
