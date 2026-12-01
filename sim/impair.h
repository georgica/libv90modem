/* A packet bearer's faults on a simulated line (test side only; double):
 * one direction of G.711 audio between the sender's clock and a receiver's
 * playout, at 8000 samples a second, through a jitter buffer, with
 *
 *  - lost packets: a packet's audio replaced by fill, the timing kept (an
 *    underrun whose late packet is thrown away; RTP loss);
 *  - late packets played late: fill inserted, the rest of the stream
 *    later by as much (a playout that waits, or re-times, for a late packet);
 *  - clock jerks: many samples dropped or repeated at once (a clock set:
 *    Grandstream HT802v2's hourly SNTP sync);
 *
 * The jitter buffer holds `depth` samples; drops eat into it and
 * insertions add to it. When it runs dry it plays fill and fills itself
 * again to `depth` (an underrun); past 3 x depth (and a packet) it throws
 * away the excess (a re-centre). Every fault is counted in impair_stats.
 *
 * Events come at sample counts of the input (the sender's clock), each
 * kind every `period` samples from its `at` (period 0: once; at < 0:
 * never). Deterministic: the noise fill from a seed of its own.
 *
 * The part of 0.8.0's sim/impair (line D) that 0.7.7's frame-alignment
 * tests need, with its names: lost, late and jerk events, the two-way
 * bearer. */
#ifndef V90D_SIM_IMPAIR_H
#define V90D_SIM_IMPAIR_H
#include <stdint.h>
#include "noise.h"

enum { IMP_FILL_ZERO = 0, IMP_FILL_NOISE, IMP_FILL_REPEAT };

#define IMP_FIFO   16384        /* the jitter buffer's room, samples (2 s) */
#define IMP_HIST   1024         /* the playout's history (a packet repeated) */

typedef struct {
    int      frame;         /* samples a packet: 80 (10 ms), 160 (20 ms); 0 = 80 */
    int      depth;         /* the jitter buffer's depth, samples; 0 = two packets */
    int      fill;          /* IMP_FILL_*: what plays where audio is missing (a
                               repeat: the packet played last, again) */
    double   fill_rms;      /* IMP_FILL_NOISE: its RMS, 16-bit units; 0 = 50
                               (comfort noise at about -50 dBm0 on G.711's
                               Table 1 scale, where 0 dBm0 is RMS 15775) */
    uint32_t seed;
    /* lost packets: loss_n of them in a row */
    long     loss_at, loss_period; int loss_n;
    /* late packets played late: late_len samples of fill inserted */
    long     late_at, late_period; int late_len;
    /* jerks: jerk_len samples dropped at once (> 0) or repeated (< 0) */
    long     jerk_at, jerk_period; int jerk_len;
} impair_cfg;

typedef struct {
    long lost, late, jerks;
    long underruns, recentres;
    long filled;            /* samples of fill played (or repeated) in all */
    long dropped;           /* samples thrown away in all */
} impair_stats;

typedef struct {
    impair_cfg c;
    rng_t    rng;
    int16_t  fifo[IMP_FIFO]; long r, w;     /* w - r: the buffer's fill */
    int16_t  hist[IMP_HIST]; long h;        /* what was played */
    long     n;             /* input samples so far */
    long     gap_left;      /* samples to read and play as fill */
    long     ins_left;      /* samples to play as fill without reading */
    long     rep_left;      /* samples to play from the history without reading */
    int      rep_span;      /* ... each the one played this many before it */
    impair_stats st;
} impair_t;

/* every event off (at -1), the defaults otherwise */
void impair_cfg_clear(impair_cfg *c);
void impair_init(impair_t *p, const impair_cfg *c);
/* one sample of the sender in, one of the playout out */
int16_t impair_step(impair_t *p, int16_t in);
/* the buffer's fill now, samples (the stream's delay through it) */
long impair_delay(const impair_t *p);

/* Both directions of a call between end A (the network side) and end B
 * (on an analogue line behind the bearer's gateway), in linear samples:
 * A's signal through the network codec (law >= 0) and the A -> B bearer,
 * then B's loop and its noise; B's signal and the echo of what B was
 * played (B's hybrid, after the bearer: it moves when the playout moves)
 * and noise, through the codec and the B -> A bearer. */
typedef struct {
    impair_cfg ab, ba;
    int      law;           /* -1 none, 0 mu-law, 1 A-law: each direction quantised once */
    double   noise_a;       /* RMS, 16-bit units, heard by A: added to B's signal before the codec */
    double   noise_b;       /* RMS at B's receiver */
    double   echo_b;        /* B's hybrid: the echo's gain (taps 0.6, 0.5, -0.3 of it) */
    int      echo_b_delay;  /* its delay, samples (0..IMP_HIST - 8) */
    uint32_t seed;
} bearer_cfg;
typedef struct {
    bearer_cfg c;
    impair_t ab, ba;
    rng_t    rng;
    double   played[IMP_HIST]; long k;      /* what B was played */
} bearer_t;
void bearer_cfg_clear(bearer_cfg *c);
void bearer_init(bearer_t *b, const bearer_cfg *c);
/* the samples each end sent now; what each receives next */
void bearer_step(bearer_t *b, int16_t a_tx, int16_t b_tx, int16_t *a_rx, int16_t *b_rx);

#endif
