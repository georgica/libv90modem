#include <math.h>
#include <string.h>
#include "impair.h"
#include "g711.h"

const char *const impair_profiles[] = {
    "clean", "ht802v2-sntp", "ht802v2-wrap", "ht802v2", "audiocodes", "drift+100", "drift-100",
    "loss", "late", "dup", "drift+60", "drift-60", "drift+20", "ht802v2-step", NULL
};

void impair_cfg_clear(impair_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->loss_at = c->late_at = c->dup_at = c->jerk_at = c->spike_at = -1;
    c->seed = 1;
}

void impair_init(impair_t *p, const impair_cfg *c)
{
    memset(p, 0, sizeof *p);
    p->c = *c;
    if (p->c.frame <= 0) p->c.frame = 80;
    if (p->c.frame > IMP_HIST / 2) p->c.frame = IMP_HIST / 2;
    if (p->c.depth <= 0) p->c.depth = 2 * p->c.frame;
    if (p->c.depth > IMP_FIFO / 8) p->c.depth = IMP_FIFO / 8;
    if (p->c.fill_rms <= 0) p->c.fill_rms = 50;
    rng_seed(&p->rng, p->c.seed);
    /* the buffer starts full to its depth (of silence) */
    p->w = p->c.depth;
}

long impair_delay(const impair_t *p) { return p->w - p->r; }

/* an event of period `per` from `at` falls on input sample n */
static int due(long n, long at, long per)
{
    if (at < 0 || n < at) return 0;
    if (per <= 0) return n == at;
    return (n - at) % per == 0;
}

static int16_t clip16(double v)
{
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : floor(v + 0.5));
}

static int16_t fill_sample(impair_t *p)
{
    switch (p->c.fill) {
    case IMP_FILL_NOISE: return clip16(p->c.fill_rms * rng_gauss(&p->rng));
    case IMP_FILL_REPEAT: return p->hist[(p->h - p->c.frame) & (IMP_HIST - 1)];
    default: return 0;
    }
}

/* drop k samples from the buffer, as many as it has */
static void drop(impair_t *p, long k)
{
    long have = p->w - p->r;
    if (k > have) k = have;
    p->r += k; p->st.dropped += k;
}

/* play k samples again, each the one played `span` before it (a packet
 * again: span a packet; a slip: the last sample once more) */
static void repeat(impair_t *p, long k, int span)
{
    if (p->rep_left == 0) p->rep_span = span;
    p->rep_left += k;
}

int16_t impair_step(impair_t *p, int16_t in)
{
    const impair_cfg *c = &p->c;
    long n = p->n++;
    int16_t out;

    /* the sender's sample into the buffer; a full one throws the oldest away */
    if (p->w - p->r >= IMP_FIFO) { p->r++; p->st.dropped++; }
    p->fifo[p->w++ & (IMP_FIFO - 1)] = in;

    if (due(n, c->loss_at, c->loss_period) && c->loss_n > 0) { p->gap_left += (long)c->loss_n * c->frame; p->st.lost += c->loss_n; }
    if (due(n, c->late_at, c->late_period) && c->late_len > 0) { p->ins_left += c->late_len; p->st.late++; }
    if (due(n, c->dup_at, c->dup_period)) { repeat(p, c->frame, c->frame); p->st.dups++; }
    if (c->slip_every != 0 && n > 0 && n % (c->slip_every < 0 ? -c->slip_every : c->slip_every) == 0) {
        if (c->slip_every > 0) { drop(p, 1); p->st.slips_drop++; }
        else { repeat(p, 1, 1); p->st.slips_rep++; }
    }
    if (due(n, c->jerk_at, c->jerk_period) && c->jerk_len != 0) {
        if (c->jerk_len > 0) drop(p, c->jerk_len); else repeat(p, -c->jerk_len, -c->jerk_len < c->frame ? -c->jerk_len : c->frame);
        p->st.jerks++;
    }
    if (due(n, c->spike_at, c->spike_period) && c->nspikes > 0) {
        int ms = c->spike_ms[p->spike_k++ % c->nspikes];
        if (ms > c->retime_ms) { p->ins_left += 8L * ms; p->st.spikes_retimed++; }
        else p->st.spikes_absorbed++;
    }

    /* the playout's sample */
    if (p->ins_left > 0) {
        p->ins_left--; out = fill_sample(p); p->st.filled++;
    } else if (p->rep_left > 0) {
        /* what was played rep_span samples ago, again */
        p->rep_left--; out = p->hist[(p->h - p->rep_span) & (IMP_HIST - 1)]; p->st.filled++;
    } else if (p->w - p->r <= 0) {
        /* dry: an underrun; fill, and wait until the buffer is full again */
        p->st.underruns++;
        p->ins_left = c->depth - 1; out = fill_sample(p); p->st.filled++;
    } else {
        out = p->fifo[p->r++ & (IMP_FIFO - 1)];
        if (p->gap_left > 0) { p->gap_left--; out = fill_sample(p); p->st.filled++; }
    }
    p->hist[p->h++ & (IMP_HIST - 1)] = out;

    /* too much in the buffer (repeats, insertions): back to its depth */
    if (p->w - p->r > 3L * c->depth + c->frame) {
        drop(p, p->w - p->r - c->depth);
        p->st.recentres++;
    }
    return out;
}

/* The profiles and what they stand for, by docs/history/bearer-facts.md's
 * tags ([REC], [DOC], [FIELD], [GUESS]; 0.8.0 line E8):
 *   ht802v2-sntp   an hourly clock step [FIELD], 40 samples dropped [GUESS]
 *   ht802v2-wrap   a packet lost at each RTP sequence wrap [FIELD]
 *   ht802v2        both, the wrap 10 s after the step
 *   ht802v2-step   one step of N samples at `first` (nsdiald's model; "ht802v2-step:N",
 *                  N > 0 dropped, < 0 repeated; 40 by default): the size [GUESS], swept
 *   audiocodes     lateness spikes re-timed past 35 ms [GUESS]
 *   drift+-100     a drop/repeat buffer at +-100 ppm: the stress bound (D-E3) [GUESS]
 *   drift+-60      ... at the literature's usual worst, 60 ppm [DOC]
 *   drift+20       ... near the one live path measured (-11 to -22 ppm) [REC]
 *   loss, late, dup  one fault every 15 s [GUESS] */
int impair_profile(impair_cfg *c, const char *name, long first)
{
    impair_cfg_clear(c);
    if (!strcmp(name, "clean")) return 0;
    if (!strncmp(name, "ht802v2-step", 12) && (name[12] == 0 || name[12] == ':')) {
        long n = 40;
        if (name[12] == ':') {
            const char *s = name + 13;
            int neg = *s == '-';
            if (neg || *s == '+') s++;
            if (*s < '0' || *s > '9') return -1;
            for (n = 0; *s >= '0' && *s <= '9'; s++) n = n * 10 + (*s - '0');
            if (*s || n == 0 || n > 8000) return -1;
            if (neg) n = -n;
        }
        c->frame = 80;
        c->jerk_at = first; c->jerk_period = 0; c->jerk_len = (int)n;
        return 0;
    }
    if (!strcmp(name, "drift+60")) { c->slip_every = 16667; return 0; }
    if (!strcmp(name, "drift-60")) { c->slip_every = -16667; return 0; }
    if (!strcmp(name, "drift+20")) { c->slip_every = 50000; return 0; }
    if (!strcmp(name, "ht802v2-sntp") || !strcmp(name, "ht802v2")) {
        c->frame = 80;
        c->jerk_at = first; c->jerk_period = 8000L * 3600; c->jerk_len = 40;
        if (!strcmp(name, "ht802v2-sntp")) return 0;
    }
    if (!strcmp(name, "ht802v2-wrap") || !strcmp(name, "ht802v2")) {
        c->frame = 80;
        /* in the combined profile the first wrap 10 s after the first jerk */
        c->loss_at = !strcmp(name, "ht802v2") ? first + 8000L * 10 : first;
        c->loss_period = 65536L * 80; c->loss_n = 1;
        return 0;
    }
    if (!strcmp(name, "audiocodes")) {
        c->frame = 160; c->depth = 320;
        c->spike_at = first; c->spike_period = 8000L * 20;
        c->nspikes = 4; c->spike_ms[0] = 20; c->spike_ms[1] = 30; c->spike_ms[2] = 40; c->spike_ms[3] = 50;
        c->retime_ms = 35;
        return 0;
    }
    if (!strcmp(name, "drift+100")) { c->slip_every = 10000; return 0; }
    if (!strcmp(name, "drift-100")) { c->slip_every = -10000; return 0; }
    if (!strcmp(name, "loss")) { c->loss_at = first; c->loss_period = 8000L * 15; c->loss_n = 2; c->fill = IMP_FILL_NOISE; return 0; }
    if (!strcmp(name, "late")) { c->late_at = first; c->late_period = 8000L * 15; c->late_len = 160; return 0; }
    if (!strcmp(name, "dup")) { c->dup_at = first; c->dup_period = 8000L * 15; return 0; }
    return -1;
}

void bearer_cfg_clear(bearer_cfg *c)
{
    memset(c, 0, sizeof *c);
    impair_cfg_clear(&c->ab); impair_cfg_clear(&c->ba);
    c->law = -1; c->seed = 4321;
}

void bearer_init(bearer_t *b, const bearer_cfg *c)
{
    memset(b, 0, sizeof *b);
    b->c = *c;
    if (b->c.echo_b_delay < 0) b->c.echo_b_delay = 0;
    if (b->c.echo_b_delay > IMP_HIST - 8) b->c.echo_b_delay = IMP_HIST - 8;
    if (b->c.lowpass) {
        /* a windowed sinc to 3400 Hz (Hamming, IMP_LP_TAPS - 1 taps), unit gain at DC */
        int i;
        double sum = 0, mid = (IMP_LP_TAPS - 2) / 2.0;
        for (i = 0; i < IMP_LP_TAPS - 1; i++) {
            double x = i - mid, w = 0.54 - 0.46 * cos(6.283185307179586 * i / (IMP_LP_TAPS - 2));
            b->lph[i] = w * (x == 0 ? 2 * 3400.0 / 8000 : sin(6.283185307179586 * 3400.0 / 8000 * x) / (3.141592653589793 * x));
            sum += b->lph[i];
        }
        for (i = 0; i < IMP_LP_TAPS - 1; i++) b->lph[i] /= sum;
    }
    impair_init(&b->ab, &b->c.ab);
    impair_init(&b->ba, &b->c.ba);
    rng_seed(&b->rng, b->c.seed);
}

static int16_t codec(int law, int16_t v)
{
    if (law == 0) return (int16_t)ulaw_to_linear(linear_to_ulaw(v));
    if (law == 1) return (int16_t)alaw_to_linear(linear_to_alaw(v));
    return v;
}

static double played_at(const bearer_t *b, long d) { return b->played[(b->k - 1 - d) & (IMP_HIST - 1)]; }

int16_t bearer_to_b(bearer_t *b, int16_t a_tx)
{
    return impair_step(&b->ab, codec(b->c.law, a_tx));
}

int16_t bearer_b_hear(bearer_t *b, int16_t s)
{
    if (b->c.lowpass) {
        /* the codecs' and the loop's band edge */
        double y = 0;
        int i;
        b->lp[b->lpk++ & (IMP_LP_TAPS - 1)] = s;
        for (i = 0; i < IMP_LP_TAPS - 1; i++) y += b->lph[i] * b->lp[(b->lpk - 1 - i) & (IMP_LP_TAPS - 1)];
        s = clip16(y);
    }
    b->played[b->k++ & (IMP_HIST - 1)] = s;
    return b->c.noise_b > 0 ? clip16(s + b->c.noise_b * rng_gauss(&b->rng)) : s;
}

int16_t bearer_b_send(bearer_t *b, int16_t b_tx)
{
    int d = b->c.echo_b_delay;
    double up = b_tx;
    if (b->c.echo_b != 0)
        up += b->c.echo_b * (0.6 * played_at(b, d + 1) + 0.5 * played_at(b, d + 3) - 0.3 * played_at(b, d + 7));
    return clip16(up);
}

int16_t bearer_to_a(bearer_t *b, int16_t up)
{
    double v = up;
    if (b->c.noise_a > 0) v += b->c.noise_a * rng_gauss(&b->rng);
    return impair_step(&b->ba, codec(b->c.law, clip16(v)));
}

void bearer_step(bearer_t *b, int16_t a_tx, int16_t b_tx, int16_t *a_rx, int16_t *b_rx)
{
    *b_rx = bearer_b_hear(b, bearer_to_b(b, a_tx));
    *a_rx = bearer_to_a(b, bearer_b_send(b, b_tx));
}
