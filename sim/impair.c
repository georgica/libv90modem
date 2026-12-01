#include <math.h>
#include <string.h>
#include "impair.h"
#include "g711.h"

void impair_cfg_clear(impair_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->loss_at = c->late_at = c->jerk_at = -1;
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

/* play k samples again, each the one played `span` before it */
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
    if (due(n, c->jerk_at, c->jerk_period) && c->jerk_len != 0) {
        if (c->jerk_len > 0) drop(p, c->jerk_len); else repeat(p, -c->jerk_len, -c->jerk_len < c->frame ? -c->jerk_len : c->frame);
        p->st.jerks++;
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

    /* too much in the buffer (insertions): back to its depth */
    if (p->w - p->r > 3L * c->depth + c->frame) {
        drop(p, p->w - p->r - c->depth);
        p->st.recentres++;
    }
    return out;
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

void bearer_step(bearer_t *b, int16_t a_tx, int16_t b_tx, int16_t *a_rx, int16_t *b_rx)
{
    int16_t s = impair_step(&b->ab, codec(b->c.law, a_tx));
    int d = b->c.echo_b_delay;
    double up = b_tx, v;
    /* B hears it, with its noise */
    b->played[b->k++ & (IMP_HIST - 1)] = s;
    *b_rx = b->c.noise_b > 0 ? clip16(s + b->c.noise_b * rng_gauss(&b->rng)) : s;
    /* B's signal and its hybrid's echo of what it heard, then A's noise */
    if (b->c.echo_b != 0)
        up += b->c.echo_b * (0.6 * played_at(b, d + 1) + 0.5 * played_at(b, d + 3) - 0.3 * played_at(b, d + 7));
    v = clip16(up);
    if (b->c.noise_a > 0) v += b->c.noise_a * rng_gauss(&b->rng);
    *a_rx = impair_step(&b->ba, codec(b->c.law, clip16(v)));
}
