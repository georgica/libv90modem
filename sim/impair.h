/* A packet bearer's faults on a simulated line (test side only; double):
 * one direction of G.711 audio between the sender's clock and a receiver's
 * playout, at 8000 samples a second, through a jitter buffer, with
 *
 *  - lost packets: a packet's audio replaced by fill, the timing kept (an
 *    underrun whose late packet is thrown away; RTP loss);
 *  - late packets played late: fill inserted, the rest of the stream
 *    later by as much (a playout that waits, or re-times, for a late packet);
 *  - duplicated packets: a packet's audio played twice, the stream a packet
 *    later from then on;
 *  - clock slips: a sample dropped (the sender's clock fast) or repeated
 *    (slow) every so many samples, as clock drift of +-100 ppm gives;
 *  - clock jerks: many samples dropped or repeated at once (a clock set);
 *  - spikes of lateness a playout absorbs up to a threshold and re-times
 *    beyond it (an AudioCodes-style gateway);
 *
 * and named profiles of real bearers (impair_profile). The jitter buffer
 * holds `depth` samples; drops eat into it and repeats or insertions add
 * to it. When it runs dry it plays fill and fills itself again to `depth`
 * (an underrun); past 3 x depth (and a packet) it throws away the excess
 * (a re-centre). Every fault is counted in impair_stats.
 *
 * Events come at sample counts of the input (the sender's clock), each
 * kind every `period` samples from its `at` (period 0: once; at < 0:
 * never). Deterministic: the noise fill from a seed of its own. */
#ifndef V90D_SIM_IMPAIR_H
#define V90D_SIM_IMPAIR_H
#include <stdint.h>
#include "noise.h"

enum { IMP_FILL_ZERO = 0, IMP_FILL_NOISE, IMP_FILL_REPEAT };

#define IMP_FIFO   16384        /* the jitter buffer's room, samples (2 s) */
#define IMP_HIST   1024         /* the playout's history (a packet repeated) */
#define IMP_LP_TAPS 64          /* bearer_cfg.lowpass: its ring (63 taps used) */
#define IMP_SPIKES 8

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
    /* duplicated packets */
    long     dup_at, dup_period;
    /* slips: one sample every |slip_every| samples, dropped (> 0) or
     * repeated (< 0); 0 = none. 10000 is 100 ppm */
    long     slip_every;
    /* jerks: jerk_len samples dropped at once (> 0) or repeated (< 0) */
    long     jerk_at, jerk_period; int jerk_len;
    /* lateness spikes: the next of spike_ms[0 .. nspikes) each time; one up
     * to retime_ms is absorbed by the buffer, one over it re-timed: its
     * lateness inserted as fill (the stream that much later) */
    long     spike_at, spike_period; int nspikes; int spike_ms[IMP_SPIKES]; int retime_ms;
} impair_cfg;

typedef struct {
    long lost, late, dups, slips_drop, slips_rep, jerks, spikes_absorbed, spikes_retimed;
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
    long     slip_cnt;
    int      spike_k;
    impair_stats st;
} impair_t;

/* every event off (at -1), the defaults otherwise */
void impair_cfg_clear(impair_cfg *c);
void impair_init(impair_t *p, const impair_cfg *c);
/* one sample of the sender in, one of the playout out */
int16_t impair_step(impair_t *p, int16_t in);
/* the buffer's fill now, samples (the stream's delay through it) */
long impair_delay(const impair_t *p);

/* A named profile into c (cleared first), its periodic events beginning at
 * sample `first` (so that a test meets an hourly event in its first minute):
 *   clean            nothing
 *   ht802v2-sntp     HT802v2: its clock set at each hourly SNTP sync, seen
 *                    as a jerk of 40 samples (5 ms) dropped (the size is
 *                    not known: a guess, a parameter)
 *   ht802v2-wrap     HT802v2: one packet lost at each RTP sequence wrap,
 *                    65536 packets of 10 ms (655.36 s)
 *   ht802v2          both, the first wrap 10 s after the first jerk
 *   audiocodes       20 ms packets, a 40 ms buffer; a lateness spike every
 *                    20 s of 20, 30, 40, 50 ms in turn, re-timed over 35 ms
 *                    (AudioCodes MP-114: the 40 and 50 ms ones move the
 *                    stream, and the echo behind it)
 *   drift+100        the sender's clock 100 ppm fast: a sample dropped
 *                    every 10000
 *   drift-100        ... slow: a sample repeated every 10000
 *   loss             two 10 ms packets lost every 15 s, comfort noise
 *                    in their place, the timing kept
 *   late             a 20 ms underrun every 15 s, the late packet played
 *                    after it (the stream 20 ms later each time, until
 *                    the buffer re-centres)
 *   dup              a 10 ms packet played twice every 15 s
 * Return 0, or -1 for a name it does not know. */
int  impair_profile(impair_cfg *c, const char *name, long first);
/* the names, NULL-terminated */
extern const char *const impair_profiles[];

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
    int      lowpass;       /* 1: B hears through a low-pass to 3400 Hz, the band edge of
                               the codecs and the loop (63 taps, 31 samples of delay);
                               a PCM downstream to a B on its own clock needs one */
    uint32_t seed;
} bearer_cfg;
typedef struct {
    bearer_cfg c;
    impair_t ab, ba;
    rng_t    rng;
    double   played[IMP_HIST]; long k;      /* what B was played */
    double   lph[IMP_LP_TAPS], lp[IMP_LP_TAPS]; long lpk;
} bearer_t;
void bearer_cfg_clear(bearer_cfg *c);
void bearer_init(bearer_t *b, const bearer_cfg *c);
/* the samples each end sent now; what each receives next */
void bearer_step(bearer_t *b, int16_t a_tx, int16_t b_tx, int16_t *a_rx, int16_t *b_rx);
/* the same in four steps, for a B whose sample clock is not the network's
 * (a resampler between): A's sample to what the network plays toward B
 * (network clock); that as B hears it, with B's noise (B's clock); B's
 * sample with its hybrid's echo of what it heard (B's clock); that as A
 * receives it, with A's noise (network clock) */
int16_t bearer_to_b(bearer_t *b, int16_t a_tx);
int16_t bearer_b_hear(bearer_t *b, int16_t s);
int16_t bearer_b_send(bearer_t *b, int16_t b_tx);
int16_t bearer_to_a(bearer_t *b, int16_t up);

#endif
