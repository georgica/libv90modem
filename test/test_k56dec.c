/* modem/k56dec: the K56flex client's inverse of k56enc (0.8.0 C6). For
 * every rate code, pad and robbed-bit pattern, mu-law and A-law, random
 * frames through k56enc, the network (the pad model of k56-facts.md
 * "Data", the robbed symbols' last bit forced to 1) and back: the same
 * bits. A-law: pad 0 (no A-law pads), its sign MICA's. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "../modem/k56dec.h"
#include "../modem/k56tab.h"
#include "../sim/g711.h"

static uint32_t rs = 0x2468ace1u;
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

static long trip(int rate, int pad, uint8_t rbs, int alaw, int nframes)
{
    k56enc_t e;
    k56dec_t d;
    long bad = 0;
    int f, i, nb, got;
    k56enc_init(&e, rate, pad, rbs);
    k56enc_set_line(&e, alaw, alaw);
    k56dec_init(&d, rate, pad, rbs, alaw, alaw);
    for (f = 0; f < nframes; f++) {
        uint8_t b[64], back[64], oct[K56ENC_N];
        int fr = e.frame;
        nb = k56enc_bits(&e);
        for (i = 0; i < nb; i++) b[i] = (uint8_t)rbit();
        k56enc_frame(&e, b, oct);
        for (i = 0; i < K56ENC_N; i++) {
            if (!alaw) oct[i] = pad_of(oct[i], pad);
            if ((e.rob >> (fr * K56ENC_N + i)) & 1u) oct[i] |= 1;
        }
        got = k56dec_frame(&d, oct, back);
        if (got != nb || memcmp(b, back, (size_t)nb) != 0) bad++;
    }
    return bad;
}

int main(void)
{
    static const uint8_t rbs[3] = { 0x00, 0x08, 0x24 };
    int r, p, k, law;
    long all = 0, frames = 0;
    for (law = 0; law < 2; law++)
        for (p = 0; p < (law ? 1 : 3); p++)
            for (k = 0; k < 3; k++)
                for (r = 1; r <= K56_NRATES; r++) {
                    long b = trip(r, p, rbs[k], law, 500);
                    frames += 500; all += b;
                    if (b) printf("  rate %d pad %d rbs %02x %s: %ld of 500 frames wrong\n", r, p, rbs[k], law ? "A-law" : "mu-law", b);
                    CHECK_EQ_I((int)b, 0);
                }
    printf("13 rates x (3 pads mu-law, 1 A-law) x 3 robbed patterns: %ld frames, %ld wrong\n", frames, all);
    /* 0.8.0 C7: our own 58000 and 60000, mu-law, where they exist */
    all = 0; frames = 0;
    for (p = 0; p < 3; p++)
        for (k = 0; k < 3; k++)
            for (r = 14; r <= 15; r++) {
                long b;
                if (!k56_bios_any(r, p)) continue;
                b = trip(r, p, rbs[k], 0, 500);
                frames += 500; all += b;
                if (b) printf("  rate %d pad %d rbs %02x: %ld of 500 frames wrong\n", r, p, rbs[k], b);
                CHECK_EQ_I((int)b, 0);
            }
    printf("58000 and 60000 x pads x 3 robbed patterns: %ld frames, %ld wrong\n", frames, all);
    /* a sign the wrong way on A-law: frames do not come back */
    {
        k56enc_t e; k56dec_t d;
        uint8_t b[64], back[64], oct[K56ENC_N];
        int i, nb, same = 0, f;
        k56enc_init(&e, 11, 0, 0); k56enc_set_line(&e, 1, 1);
        k56dec_init(&d, 11, 0, 0, 1, 0);
        for (f = 0; f < 100; f++) {
            nb = k56enc_bits(&e);
            for (i = 0; i < nb; i++) b[i] = (uint8_t)rbit();
            k56enc_frame(&e, b, oct);
            if (k56dec_frame(&d, oct, back) == nb && !memcmp(b, back, (size_t)nb)) same++;
        }
        printf("A-law with the sign the other way: %d of 100 frames come back\n", same);
        CHECK(same < 5);
    }
    T_REPORT("test_k56dec");
}
