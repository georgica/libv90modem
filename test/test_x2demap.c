/* modem/x2demap: the client's inverse of x2map (0.8.0 C3). For every rate
 * index, pad mode and law, random frames through x2map_frame, the network's
 * pad (x2-facts.md "Pads": decode, scale the magnitude in Q15, round,
 * encode to the nearest octet; tools/x2_pad.c's model), on an A-law line
 * XOR 0x2A (spec X4), and back: the same bits. Levels A are sent unchanged
 * and arrive padded. And the slicer's own rules. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "../modem/x2demap.h"
#include "../modem/x2tab.h"
#include "../modem/pcmenc.h"
#include "../v90/v90_pcm.h"
#include "../sim/g711.h"

#ifdef TEST_SHORT
#define NFR 200
#else
#define NFR 1000
#endif
static uint32_t rs = 0x1234567u;
static int rbit(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return (int)(rs & 1); }

static uint8_t pad_of(uint8_t o, int m)
{
    static const int32_t gain[3] = { 32768, 23198, 16423 };
    int32_t v, a;
    if (m <= 0 || m > 2) return o;
    v = ulaw_to_linear(o);
    a = v < 0 ? -v : v;
    a = (int32_t)(((int64_t)a * gain[m] + 16384) >> 15);
    return linear_to_ulaw(v < 0 ? -a : a);
}

/* nframes random frames of (index, pad, levels A) through the line and back */
static long round_trip(int index, int pad, int levels_a, int alaw, int nframes)
{
    x2map_t m;
    x2demap_t d;
    long bad = 0;
    int f, i, nb, got;
    x2map_init(&m, index, levels_a ? 0 : pad, levels_a);
    x2demap_init(&d, index, pad, levels_a, alaw);
    nb = x2map_bits(&m);
    for (f = 0; f < nframes; f++) {
        uint8_t b[64], back[64], oct[X2MAP_N];
        for (i = 0; i < nb; i++) b[i] = (uint8_t)rbit();
        x2map_frame(&m, b, oct);
        for (i = 0; i < X2MAP_N; i++) {
            /* the network's pad on the mu-law octet; the A-law line carries
             * the mu-law-domain octet XOR 0x2A, through the codec */
            uint8_t o = pad_of(oct[i], pad);
            if (alaw) o = pcm_encode(1, (int16_t)v90_octet_linear(1, (uint8_t)(o ^ 0x2A)));
            oct[i] = o;
        }
        got = x2demap_frame(&d, oct, back);
        if (got != nb || memcmp(b, back, (size_t)nb) != 0) bad++;
    }
    return bad;
}

int main(void)
{
    int n, pad, law, o;
    long bad_all = 0, frames = 0;
    /* the codec's own round trip: the octets x2c gets back from the linear samples */
    for (law = 0; law < 2; law++) {
        int same = 1;
        for (o = 0; o < 256; o++) {
            uint8_t back = pcm_encode(law, (int16_t)v90_octet_linear(law, (uint8_t)o));
            if (back != o && v90_octet_linear(law, back) != v90_octet_linear(law, (uint8_t)o)) same = 0;
        }
        CHECK(same);
    }
    for (law = 0; law < 2; law++)
        for (pad = 0; pad < 3; pad++)
            for (n = 1; n <= 15; n++) {
                long b = round_trip(n, pad, 0, law, NFR);
                frames += NFR;
                if (b) printf("  index %d pad %d %s: %ld of %d frames wrong\n", n, pad, law ? "A-law" : "mu-law", b,
                              NFR);
                bad_all += b;
                CHECK_EQ_I((int)b, 0);
            }
    printf("data levels, 15 indices x 3 pads x 2 laws: %ld frames, %ld wrong\n", frames, bad_all);
    /* levels A: sent unchanged, padded on the way, sliced with the pad's gain */
    for (law = 0; law < 2; law++)
        for (pad = 0; pad < 3; pad++) {
            long b = round_trip(1, pad, 1, law, 1000);
            CHECK_EQ_I((int)b, 0);
        }
    printf("levels A, 3 pads x 2 laws: 1000 frames each, through\n");
    /* the slicer: a level one code off is still that level; the sign kept */
    {
        x2demap_t d;
        int64_t e2;
        x2demap_init(&d, 1, 0, 0, 0);
        CHECK_EQ_I(x2demap_level(&d, 0, 0xa5, &e2), 0xa5);
        CHECK(e2 == 0);
        CHECK_EQ_I(x2demap_level(&d, 0, 0xa6, &e2), 0xa5);
        CHECK(e2 > 0);
        CHECK_EQ_I(x2demap_level(&d, 0, 0x25, &e2), 0x25);
    }
    /* the levels' spacing shrinks as the index grows */
    CHECK(x2demap_dmin(1, 0) > x2demap_dmin(15, 0));
    CHECK(x2demap_dmin(1, 0) > 0);
    CHECK_EQ_I(x2demap_dmin(16, 0), 0);
    printf("dmin: index 1 %d, 8 %d, 14 %d, 15 %d (linear)\n", (int)x2demap_dmin(1, 0), (int)x2demap_dmin(8, 0),
           (int)x2demap_dmin(14, 0), (int)x2demap_dmin(15, 0));
    T_REPORT("test_x2demap");
}
