/* The faster forms of audit 2's Track D (docs/superpowers/specs/
 * 2026-11-29-audit2-design.md, "Track D: CPU, bit-identical") against the
 * code they replaced. Each ref_* function is that code, kept here verbatim
 * (only renamed); the library must give the same result on every input
 * tried:
 *   - div_s64_u32 (modem/fixdiv.h, CPU-P1): against its form before the
 *     32-bit shortcut and against C's division, on every |n| below 2^16
 *     with d of every length, n about 2^32 and its edges, and 10^7 random
 *     (n, d) of every length (10^6 on ARM);
 *   - v34up_scale_in (modem/v34up.h, CPU-P1): against its int64 divisions,
 *     for gains of every length below 2^19 (v34_gain_q14's range) and
 *     points of the whole int32 range, the edges included;
 *   - divrcp_rcp (modem/divrcp.h, CPU-P2): against UINT64_MAX / d, on
 *     every d below 2^22 (2^18 on ARM), every d within 2^20 of 2^32 (2^16),
 *     and 10^7 random d of every length up to 64 bits (10^6);
 *   - v90_ucode_linear (v90/v90_pcm.h, CPU-E7, now inline): against its
 *     out-of-line form, every Ucode argument below 1024, both laws;
 *   - pcm_encode (modem/pcmenc.c, CPU-P3): against its binary search, on
 *     all 131072 inputs (both laws, every int16);
 *   - v92_dsn_qvar (v92/v92_design.c, CPU-P5): against its binary search,
 *     every a in [-200000, 200000] (beyond Table 1's top both give Ucode
 *     127), the int32 edges and 10^6 random int32 (10^5 on ARM), both laws;
 *   - v92_mod_encode (v92/v92_mod.c, CPU-P6 and CPU-E5: divmod3 skips the
 *     zero limbs and divides by the modulus's reciprocal): against the
 *     encoder before (cmp3, sub3 and divmod3 with it), on 10^5 frames (10^4
 *     on ARM) of random bits under random moduli and K, and frames under
 *     moduli all 1, 2, 255 and mixed. `test_dsp_exact full` also proves
 *     divmod3's reciprocal step (its expression, copied) on every input it
 *     can meet: every m of 2..255 and x below m 2^16;
 *   - hst_btx_tick's carrier (modem/hst_back.c, HST-P1): sincos_q15 for
 *     sin_q15 twice, both static there and copied here verbatim, on every
 *     phase they tell apart (the top 25 bits; every 7th on ARM);
 *   - qcd's ANSpcm (modem/qcd.c, ANS-P2: its place counted, not divided):
 *     every octet of ANSpcm a qcd_tick sends, against qc_anspcm_octet of
 *     its n, both laws and every level, until the 2 s deadline.
 * The Makefile builds this twice: test_dsp_exact, and test_dsp_exact_nb
 * with -DV90M_NO_BUILTINS, so that the builtins and their C fallbacks
 * (modem/compiler.h) are both checked. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "test.h"
#include "../modem/compiler.h"
#include "../modem/fixdiv.h"
#include "../modem/divrcp.h"
#include "../modem/pcmenc.h"
#include "../v90/v90_pcm.h"
#include "../v92/v92_design.h"
#include "../v92/v92_mod.h"
#include "../modem/sintab.h"
#include "../modem/qc.h"
#include "../modem/qcd.h"
#include "../modem/v34up.h"

#ifdef TEST_SHORT
#define N_RAND 1000000L
#define N_LOW  (1L << 18)
#define N_TOP  (1L << 16)
#define N_FRAMES 10000L
#else
#define N_RAND 10000000L
#define N_LOW  (1L << 22)
#define N_TOP  (1L << 20)
#define N_FRAMES 100000L
#endif

static uint64_t rs = 0x9e3779b97f4a7c15u;
static uint32_t rnd32(void)
{
    rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17;
    return (uint32_t)(rs >> 32);
}
static uint64_t rnd64(void) { uint64_t h = rnd32(); return (h << 32) | rnd32(); }
/* a random number of a random length: every normalising shift */
static uint32_t rnd_len32(void) { return rnd32() >> (rnd32() & 31); }
/* the same, signed, below 2^31 in magnitude */
static int32_t rnd_s32(void) { int32_t v = (int32_t)(rnd_len32() >> 1); return (rnd32() & 1) ? -v : v; }

/* ---------------- div_s64_u32 ---------------- */

/* reference copy of modem/fixdiv.h's div_s64_u32 at b5a4d07 */
static int64_t ref_div_s64_u32(int64_t n, uint32_t d)
{
    uint64_t u = n < 0 ? (uint64_t)0 - (uint64_t)n : (uint64_t)n, q;
    q = (u >> 32) < d ? divlu((uint32_t)(u >> 32), (uint32_t)u, d) : u / d;
    if (n >= 0) return (int64_t)q;
    /* -q without converting a q of 2^63 (n = INT64_MIN, d = 1) to int64_t */
    return q ? -(int64_t)(q - 1) - 1 : 0;
}

static long n_sd, d_sd;
static void one_sdiv(int64_t n, uint32_t d)
{
    int64_t got = div_s64_u32(n, d), want = ref_div_s64_u32(n, d);
    n_sd++;
    if (got != want || got != n / (int64_t)d) {
        if (d_sd < 5) printf("  div_s64_u32(%lld, %lu) = %lld, before %lld, C %lld\n", (long long)n,
                             (unsigned long)d, (long long)got, (long long)want, (long long)(n / (int64_t)d));
        d_sd++;
    }
}

static void sdiv(void)
{
    static const int64_t ne[] = { 0, 1, -1, 2, -2, 0x7FFFFFFFll, -0x7FFFFFFFll, 0x80000000ll, -0x80000000ll,
                                  0xFFFFFFFEll, -0xFFFFFFFEll, 0xFFFFFFFFll, -0xFFFFFFFFll, 0x100000000ll,
                                  -0x100000000ll, 0x100000001ll, -0x100000001ll, INT64_MAX, INT64_MIN,
                                  INT64_MIN + 1, ((int64_t)1 << 40) - 1 };
    static const uint32_t de[] = { 1, 2, 3, 7, 255, 256, 0xFFFFu, 0x10000u, 0x10001u, 0x7FFFFFFFu,
                                   0x80000000u, 0x80000001u, 0xFFFFFFFEu, 0xFFFFFFFFu, 186283u };
    unsigned i, j, s;
    int32_t n;
    long k;
    for (i = 0; i < sizeof ne / sizeof ne[0]; i++) {
        for (j = 0; j < sizeof de / sizeof de[0]; j++) one_sdiv(ne[i], de[j]);
        for (s = 0; s < 32; s++) {
            one_sdiv(ne[i], (uint32_t)1 << s); one_sdiv(ne[i], ((uint32_t)1 << s) + 1);
            if (s) one_sdiv(ne[i], ((uint32_t)1 << s) - 1);
        }
    }
    /* every |n| below 2^16, d of every length */
    for (n = -65535; n <= 65535; n++) {
        one_sdiv(n, rnd_len32() | 1u);
        one_sdiv(n, (uint32_t)(n < 0 ? -n : n) | 1u);
    }
    /* n about +-2^32, where the shortcut ends */
    for (k = -1000; k <= 1000; k++) {
        int64_t v = ((int64_t)1 << 32) + k;
        one_sdiv(v, rnd_len32() | 1u); one_sdiv(-v, rnd_len32() | 1u);
    }
    /* random: n of every length (half of them below 2^32) and either sign */
    for (k = 0; k < N_RAND; k++) {
        int64_t v = (int64_t)(rnd64() >> (rnd32() & 63));
        uint32_t d = rnd_len32();
        if (rnd32() & 1) v = -v;
        one_sdiv(v, d ? d : 1u);
    }
    printf("  div_s64_u32: %ld cases, %ld differences\n", n_sd, d_sd);
    CHECK_EQ_I(d_sd, 0);
}

/* ---------------- v34up_scale_in ---------------- */

/* reference copy of modem/v34up.h's v34up_scale_in at b5a4d07 */
static v34_pt_t ref_scale_in(const v34up_t *u)
{
    v34_pt_t in;
    int64_t g = u->gain;
    in.re = clip16((int32_t)(((int64_t)u->rx.zr * 512) / g)); in.im = clip16((int32_t)(((int64_t)u->rx.zi * 512) / g));
    return in;
}

static v34up_t up;
static long n_sc, d_sc;
static void one_scale(int32_t g, int32_t zr, int32_t zi)
{
    v34_pt_t a, b;
    up.gain = g; up.rx.zr = zr; up.rx.zi = zi;
    a = v34up_scale_in(&up); b = ref_scale_in(&up);
    n_sc++;
    if (a.re != b.re || a.im != b.im) {
        if (d_sc < 5) printf("  v34up_scale_in(gain %ld, %ld, %ld) = %d %d, before %d %d\n", (long)g, (long)zr,
                             (long)zi, a.re, a.im, b.re, b.im);
        d_sc++;
    }
}

static void scale(void)
{
    static const int32_t ze[] = { 0, 1, -1, 63, -64, 32767, -32768, 1 << 20, -(1 << 20), INT32_MAX, INT32_MIN,
                                  INT32_MAX - 1, INT32_MIN + 1 };
    unsigned i, j;
    int32_t g;
    long k;
    for (g = 1; g < (1 << 19); g += g < 64 ? 1 : 61) {
        for (i = 0; i < sizeof ze / sizeof ze[0]; i++)
            for (j = 0; j < sizeof ze / sizeof ze[0]; j++) one_scale(g, ze[i], ze[j]);
        /* about the clip's edges: |z| 512 / g near 32768 */
        for (k = -3; k <= 3; k++) {
            int64_t z = ((int64_t)32768 * g) / 512 + k;
            if (z <= INT32_MAX) one_scale(g, (int32_t)z, (int32_t)-z);
        }
    }
    for (k = 0; k < N_RAND / 10; k++) {
        uint32_t gg = rnd32() >> (13 + (rnd32() % 19));
        one_scale(gg ? (int32_t)gg : 1, rnd_s32(), rnd_s32());
    }
    printf("  v34up_scale_in: %ld cases, %ld differences\n", n_sc, d_sc);
    CHECK_EQ_I(d_sc, 0);
}

/* ---------------- divrcp_rcp ---------------- */

/* reference copy of modem/divrcp.h's divrcp_rcp at b5a4d07 */
static uint64_t ref_rcp(uint64_t d) { return UINT64_MAX / d; }

static long n_rc, d_rc;
static void one_rcp(uint64_t d)
{
    uint64_t got = divrcp_rcp(d), want = ref_rcp(d);
    n_rc++;
    if (got != want) {
        if (d_rc < 5) printf("  divrcp_rcp(%llu) = %llu, before %llu\n", (unsigned long long)d,
                             (unsigned long long)got, (unsigned long long)want);
        d_rc++;
    }
}

static void rcp(void)
{
    long k;
    for (k = 1; k < N_LOW; k++) one_rcp((uint64_t)k);
    for (k = -N_TOP; k <= N_TOP; k++) one_rcp(((uint64_t)1 << 32) + (uint64_t)(int64_t)k);
    for (k = 0; k < 64; k++) {
        uint64_t p2 = (uint64_t)1 << k;
        one_rcp(p2); one_rcp(p2 + 1); if (p2 > 1) one_rcp(p2 - 1);
    }
    one_rcp(UINT64_MAX); one_rcp(UINT64_MAX - 1);
    for (k = 0; k < N_RAND; k++) {
        uint64_t d = rnd64() >> (rnd32() & 63);
        one_rcp(d ? d : 1);
    }
    printf("  divrcp_rcp: %ld cases, %ld differences\n", n_rc, d_rc);
    CHECK_EQ_I(d_rc, 0);
}

/* ---------------- v90_ucode_linear, pcm_encode ---------------- */

/* reference copy of v90/v90_pcm.c's v90_ucode_linear at b5a4d07 */
static int32_t ref_ucode_linear(int alaw, unsigned ucode)
{
    unsigned c, s;
    ucode &= 0x7F;
    c = ucode >> 4;
    s = ucode & 15;
    if (alaw)
        return c == 0 ? (int32_t)((2 * s + 1) << 3)
                      : (int32_t)((2 * s + 33) << (c + 2));
    return (int32_t)((2 * s + 33) << (c + 2)) - 132;
}

/* reference copy of modem/pcmenc.c's pcm_encode at b5a4d07 (calling the
 * reference v90_ucode_linear) */
static uint8_t ref_pcm_encode(int alaw, int16_t v)
{
    /* the levels rise with the Ucode: binary search for the nearest */
    int32_t m = v < 0 ? -(int32_t)v : v, a, b;
    unsigned lo = 0, hi = 127;
    while (lo < hi) {
        unsigned mid = (lo + hi + 1) / 2;
        if (ref_ucode_linear(alaw, mid) <= m) lo = mid; else hi = mid - 1;
    }
    a = m - ref_ucode_linear(alaw, lo);
    if (lo < 127) {
        b = ref_ucode_linear(alaw, lo + 1) - m;
        if (b < a) lo++;
    }
    return v90_pcm_octet(alaw, lo, v >= 0);
}

static void pcm(void)
{
    long n_ul = 0, d_ul = 0, n_pe = 0, d_pe = 0;
    int alaw;
    unsigned u;
    int32_t v;
    for (alaw = 0; alaw < 2; alaw++) {
        for (u = 0; u < 1024; u++, n_ul++) if (v90_ucode_linear(alaw, u) != ref_ucode_linear(alaw, u)) d_ul++;
        for (v = -32768; v <= 32767; v++, n_pe++) {
            uint8_t got = pcm_encode(alaw, (int16_t)v), want = ref_pcm_encode(alaw, (int16_t)v);
            if (got != want) {
                if (d_pe < 5) printf("  pcm_encode(%s, %ld) = %02x, before %02x\n", alaw ? "A" : "mu", (long)v, got, want);
                d_pe++;
            }
        }
    }
    printf("  v90_ucode_linear: %ld cases, %ld differences\n", n_ul, d_ul);
    printf("  pcm_encode: %ld cases, %ld differences\n", n_pe, d_pe);
    CHECK_EQ_I(d_ul, 0); CHECK_EQ_I(n_pe, 131072); CHECK_EQ_I(d_pe, 0);
}

/* ---------------- v92_dsn_qvar ---------------- */

/* reference copy of v92/v92_design.c's v92_dsn_qvar at b5a4d07 */
static uint32_t ref_qvar(int alaw, int32_t a)
{
    int u = 1, hi = 127;
    int32_t st;
    if (a < 0) a = -a;
    while (u < hi) {                        /* the smallest Ucode not below a */
        int mid = (u + hi) / 2;
        if (ref_ucode_linear(alaw, (unsigned)mid) < a) u = mid + 1; else hi = mid;
    }
    st = ref_ucode_linear(alaw, (unsigned)u) - ref_ucode_linear(alaw, (unsigned)u - 1);
    return (uint32_t)(st * st / 12);
}

static long n_qv, d_qv;
static void one_qvar(int alaw, int32_t a)
{
    uint32_t got = v92_dsn_qvar(alaw, a), want = ref_qvar(alaw, a);
    n_qv++;
    if (got != want) {
        if (d_qv < 5) printf("  v92_dsn_qvar(%s, %ld) = %lu, before %lu\n", alaw ? "A" : "mu", (long)a,
                             (unsigned long)got, (unsigned long)want);
        d_qv++;
    }
}

static void qvar(void)
{
    static const int32_t e[] = { INT32_MAX, INT32_MAX - 1, INT32_MIN + 1, 1 << 30, -(1 << 30), 32767, -32768 };
    int alaw;
    unsigned i;
    int32_t a;
    long k;
    for (alaw = 0; alaw < 2; alaw++) {
        for (a = -200000; a <= 200000; a++) one_qvar(alaw, a);
        for (i = 0; i < sizeof e / sizeof e[0]; i++) one_qvar(alaw, e[i]);
        for (k = 0; k < N_RAND / 10; k++) {
            int32_t r = (int32_t)(rnd32() >> 1);
            one_qvar(alaw, (rnd32() & 1) ? -r : r);
        }
    }
    printf("  v92_dsn_qvar: %ld cases, %ld differences\n", n_qv, d_qv);
    CHECK_EQ_I(d_qv, 0);
}

/* ---------------- v92_mod_encode ---------------- */

/* reference copies of v92/v92_mod.c's cmp3, sub3, divmod3 and
 * v92_mod_encode at b5a4d07 */
static int ref_cmp3(const uint32_t *a, const uint32_t *b)
{
    int i;
    for (i = 2; i >= 0; i--) {
        if (a[i] > b[i]) return 1;
        if (a[i] < b[i]) return -1;
    }
    return 0;
}

static void ref_sub3(uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    uint32_t borrow = 0;
    int i;
    for (i = 0; i < 3; i++) {
        uint64_t t = (uint64_t)a[i] - b[i] - borrow;
        r[i] = (uint32_t)t;
        borrow = (uint32_t)(t >> 63);
    }
}

static unsigned ref_divmod3(uint32_t *a, unsigned m)
{
    uint32_t rem = 0;
    int i;
    for (i = 2; i >= 0; i--) {
        uint32_t hi = (rem << 16) | (a[i] >> 16);
        uint32_t lo;
        rem = hi % m;
        lo = (rem << 16) | (a[i] & 0xFFFF);
        rem = lo % m;
        a[i] = ((hi / m) << 16) | (lo / m);
    }
    return rem;
}

static void ref_mod_encode(v92_mod_t *s, const uint8_t *bits, uint8_t k[V92_DFRAME])
{
    uint32_t r[3] = { 0, 0, 0 }, r0[3];
    unsigned sf;
    int i;

    for (i = 0; i < s->K; i++)                       /* 1) */
        r[i >> 5] |= (uint32_t)(bits[i] & 1) << (i & 31);
    /* 2) R > (M - 1) / 2 is R > floor((M - 1) / 2) for an integer R */
    sf = ref_cmp3(r, s->half) > 0;
    if (s->d) ref_sub3(r0, s->m1, r);                /* 4), with d(f - 1) */
    else memcpy(r0, r, sizeof r0);
    s->d ^= (uint8_t)sf;                             /* 3) */
    for (i = 0; i < V92_DFRAME; i++)                 /* 5) */
        k[i] = (uint8_t)ref_divmod3(r0, s->M[i]);
}

static long n_me, d_me;
/* nf frames of random bits (ones with all1) under M and K, both encoders
 * from the same state, frame after frame */
static void mod_frames(const uint8_t M[V92_DFRAME], int K, long nf, int all1)
{
    v92_mod_t a, b;
    uint8_t bits[V92_MAX_K], ka[V92_DFRAME], kb[V92_DFRAME];
    long f;
    int i;
    if (v92_mod_init(&a, M, K) != 0) return;
    b = a;
    for (f = 0; f < nf; f++) {
        for (i = 0; i < K; i++) bits[i] = all1 ? 1 : (uint8_t)(rnd32() & 1);
        v92_mod_encode(&a, bits, ka); ref_mod_encode(&b, bits, kb);
        n_me++;
        if (memcmp(ka, kb, sizeof ka) != 0 || a.d != b.d) {
            if (d_me < 5) printf("  v92_mod_encode: K %d, frame %ld differs\n", K, f);
            d_me++;
        }
    }
}

static void mod_enc(int full)
{
    uint8_t M[V92_DFRAME];
    long n;
    int i, K, v;
    static const uint8_t fixed[] = { 1, 2, 3, 128, 254, 255 };
    for (v = 0; v < (int)sizeof fixed; v++) {
        for (i = 0; i < V92_DFRAME; i++) M[i] = fixed[v];
        for (K = 1; K <= V92_MAX_K; K++) { mod_frames(M, K, 20, 0); mod_frames(M, K, 2, 1); }
    }
    for (i = 0; i < V92_DFRAME; i++) M[i] = (uint8_t)(i & 1 ? 255 : 1);
    for (K = 1; K <= V92_MAX_K; K++) { mod_frames(M, K, 20, 0); mod_frames(M, K, 2, 1); }
    for (n = 0; n < N_FRAMES / 100; n++) {
        for (i = 0; i < V92_DFRAME; i++) M[i] = (uint8_t)(1 + rnd32() % 255);
        mod_frames(M, 1 + (int)(rnd32() % V92_MAX_K), 100, 0);
    }
    printf("  v92_mod_encode: %ld frames, %ld differences\n", n_me, d_me);
    CHECK_EQ_I(d_me, 0);
    if (full) {
        /* divmod3's step, copied: (x ceil(2^32 / m)) >> 32 is x / m */
        uint32_t m, x;
        long bad = 0;
        for (m = 2; m <= 255; m++) {
            uint32_t r = 0xFFFFFFFFu / m + 1u;
            for (x = 0; x < (m << 16); x++) if ((uint32_t)(((uint64_t)x * r) >> 32) != x / m) bad++;
        }
        printf("  divmod3's reciprocal step: every m of 2..255, x below m 2^16: %ld differences\n", bad);
        CHECK_EQ_I(bad, 0);
    }
}

/* ---------------- hst_btx_tick's carrier ---------------- */

/* copies of modem/hst_back.c's sin_q15 and sincos_q15 (at b5a4d07 and now) */
static int32_t ref_sin_q15(uint32_t ph)
{
    int32_t s0 = sintab[(ph >> 22) & SIN_MASK], s1 = sintab[((ph >> 22) + 1) & SIN_MASK];
    return s0 + (((s1 - s0) * (int32_t)((ph >> 7) & 0x7FFF)) >> 15);
}

static void ref_sincos_q15(uint32_t ph, int32_t *c, int32_t *s)
{
    uint32_t i = ph >> 22, j = i + SIN_N / 4;
    int32_t f = (int32_t)((ph >> 7) & 0x7FFF);
    int32_t s0 = sintab[i & SIN_MASK], s1 = sintab[(i + 1) & SIN_MASK];
    int32_t c0 = sintab[j & SIN_MASK], c1 = sintab[(j + 1) & SIN_MASK];
    *s = s0 + (((s1 - s0) * f) >> 15);
    *c = c0 + (((c1 - c0) * f) >> 15);
}

static void btx_carrier(void)
{
    long n = 0, d = 0;
    uint32_t k;
#ifdef TEST_SHORT
    const uint32_t step = 7;
#else
    const uint32_t step = 1;
#endif
    for (k = 0; k < (1u << 25); k += step) {
        /* the phase's low 7 bits enter neither: they vary with k too */
        uint32_t ph = (k << 7) | (k & 0x7F);
        int32_t c, s;
        ref_sincos_q15(ph, &c, &s);
        n++;
        if (c != ref_sin_q15(ph + (1u << 30)) || s != ref_sin_q15(ph)) {
            if (d < 5) printf("  sincos_q15(%#lx): %ld %ld\n", (unsigned long)ph, (long)c, (long)s);
            d++;
        }
    }
    printf("  hst_btx_tick's carrier: %ld phases, %ld differences\n", n, d);
    CHECK_EQ_I(d, 0);
}

/* ---------------- qcd's ANSpcm ---------------- */

static void anspcm(void)
{
    static qcd_t q;
    long n = 0, d = 0;
    int alaw, lm;
    for (alaw = 0; alaw < 2; alaw++) for (lm = 0; lm < 4; lm++) {
        long guard = 0;
        qcd_init(&q, alaw, 1000, 0, 0, lm);        /* QC1a octet 0x00 */
        while (q.state != QCD_ANSPCM && guard++ < 100000) (void)qcd_tick(&q, 0);
        while (q.state == QCD_ANSPCM) {
            int32_t at = q.n;
            uint8_t o = qcd_tick(&q, 0);
            if (q.n != at + 1) continue;            /* the deadline: no ANSpcm octet */
            n++;
            if (o != qc_anspcm_octet(alaw, lm, at)) {
                if (d < 5) printf("  ANSpcm %s lm %d, n %ld: %02x, qc_anspcm_octet %02x\n", alaw ? "A" : "mu", lm,
                                  (long)at, o, qc_anspcm_octet(alaw, lm, at));
                d++;
            }
        }
    }
    printf("  qcd's ANSpcm: %ld octets, %ld differences\n", n, d);
    CHECK(n > 8 * 3 * QC_ANSPCM_REV);
    CHECK_EQ_I(d, 0);
}

int main(int argc, char **argv)
{
    int full = argc > 1 && strcmp(argv[1], "full") == 0;
    if (argc > 1 && !full) { printf("usage: %s [full]\n", argv[0]); return 2; }
    printf("test_dsp_exact: audit 2 Track D's forms against the code they replaced\n");
    sdiv();
    scale();
    rcp();
    pcm();
    qvar();
    mod_enc(full);
    btx_carrier();
    anspcm();
    T_REPORT("dsp_exact");
}
