/*
 * KISS PRNG, as devised by Dr. George Marsaglia: his 64-bit KISS of
 * 2009, the sum of a multiply-with-carry, an xorshift and a congruential
 * generator, with a period near 2^250.
 *
 * Its state is four words.  The generator here before it kept a lag
 * table of 16 MB, written in full every time a game started.
 *
 * LICENSE: Public domain
 */

#include <stdint.h>

static uint64_t kiss_x;
static uint64_t kiss_c;
static uint64_t kiss_y;
static uint64_t kiss_z;

static uint64_t
kiss64(void)
{
	uint64_t t;

	/* multiply-with-carry */
	t = (kiss_x << 58) + kiss_c;
	kiss_c = kiss_x >> 6;
	kiss_x += t;
	kiss_c += (kiss_x < t);

	/* xorshift */
	kiss_y ^= kiss_y << 13;
	kiss_y ^= kiss_y >> 17;
	kiss_y ^= kiss_y << 43;

	/* congruential */
	kiss_z = 6906969069ULL * kiss_z + 1234567;

	return kiss_x + kiss_y + kiss_z;
}

/*
 * Generate a pseudorandom
 * integer >= 0.
 */
int
randk(void)
{
	return (int)(kiss64() & 0x7fffffff);
}

/*
 * Generate a pseudorandom
 * float between
 * 0 and 1.
 */
float
frandk(void)
{
	return (randk()&32767)* (1.0/32767);
}

/* Generate a pseudorandom
 * float between -1 and 1.
 */
float
crandk(void)
{
	return (randk()&32767)* (2.0/32767) - 1;
}

/*
 * Seeds the PRNG: the same sequence every time, as before
 */
void
randk_seed(void)
{
	int i;

	kiss_x = 1234567890987654321ULL;
	kiss_c = 123456123456123456ULL;
	kiss_y = 362436362436362436ULL;
	kiss_z = 1066149217761810ULL;

	/* Run through several rounds
	   to warm up the state */
	for (i = 0; i < 256; i++)
	{
		randk();
	}
}

/* What a frame changes (g_state.c) */
void
Rand_VisitState(void (*visit)(void *, void *, int), void *ctx)
{
	visit(ctx, &kiss_x, (int)sizeof(kiss_x));
	visit(ctx, &kiss_c, (int)sizeof(kiss_c));
	visit(ctx, &kiss_y, (int)sizeof(kiss_y));
	visit(ctx, &kiss_z, (int)sizeof(kiss_z));
}
