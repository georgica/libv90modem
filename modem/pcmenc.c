#include "pcmenc.h"
#include "compiler.h"
#include "../v90/v90_pcm.h"

uint8_t pcm_encode(int alaw, int16_t v)
{
    /* the largest Ucode whose level is at most |v| (0 if none), then the
     * nearer of it and the next (the lower on a tie). The levels rise with
     * the Ucode: a first guess from |v|'s segment, put right by the levels
     * themselves (audit 2, CPU-P3; it was a binary search). Chord c >= 1 of
     * A-law, and every chord of mu-law with 132 added, has the levels
     * (2s + 33) 2^(c + 2), s = 0..15, about [2^(c + 7), 2^(c + 8)); A-law's
     * chord 0 is (2s + 1) 8. */
    int32_t m = v < 0 ? -(int32_t)v : v, a, b;
    uint32_t x = (uint32_t)m + (alaw ? 0u : 132u), t;
    unsigned lo = 0;
    int c;
    if (alaw && x < 256) {
        if (x >= 8) lo = ((x >> 3) - 1) >> 1;
    } else {
        c = 31 - V90M_CLZ32(x) - 7;                 /* x in [2^(c + 7), 2^(c + 8)), c >= 0 */
        if (c > 7) c = 7;
        t = x >> (c + 2);                           /* 32 .. 64 */
        lo = 16u * (unsigned)c + (t <= 33 ? 0u : t >= 63 ? 15u : (t - 33) >> 1);
    }
    while (lo < 127 && v90_ucode_linear(alaw, lo + 1) <= m) lo++;
    while (lo > 0 && v90_ucode_linear(alaw, lo) > m) lo--;
    a = m - v90_ucode_linear(alaw, lo);
    if (lo < 127) {
        b = v90_ucode_linear(alaw, lo + 1) - m;
        if (b < a) lo++;
    }
    return v90_pcm_octet(alaw, lo, v >= 0);
}
