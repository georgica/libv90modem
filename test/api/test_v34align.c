/* The V.34 receiver out of step with its data frames (0.7.7, Bug A of
 * 0.8.0's line D): a packet bearer that plays a late packet after the fill
 * it played in its place (the stream that much later), or a clock jerk that
 * drops samples at once (Grandstream HT802v2's hourly SNTP sync), shifts
 * the stream by whole symbols. The equaliser and the slicer see nothing
 * wrong; only the count of 4D symbols, mapping frames and data frames is
 * off. Before 0.7.7 the call stayed up and data moved with 5 to 40 % of the
 * bits wrong for the rest of the call, and nothing noticed. The receiver
 * now watches its frame alignment (v34/README.md, "Resynchronisation") and
 * retrains when it is lost (cause rx_frames).
 *
 * Two of this library's modems through the public API (test/callpair.h:
 * the answerer on the network side of the bearer, the caller behind it,
 * each sending the O.150 sequence and checking the other's), V.34 (both
 * ends' V.34 receivers) and V.90 (the answerer's V.34 upstream receiver;
 * the caller's PCM receiver retrains by itself, as before):
 *   late    10, 20, 40, 60 ms of zero or comfort noise (-50 dBm0) inserted
 *           2 s into data mode, heard by either end; 12 s on, the last 2 s
 *           of data must be error free (the call held or recovered by a
 *           retrain or renegotiation), not GARBLED;
 *   jerk    40 samples (5 ms) dropped at once, then 40 repeated, either end;
 *   lost    the same fills with the timing kept (no shift): held, and no
 *           restart of ours for the frames (no false alarm);
 *   clean   60 s of data with noise and echo at each end and no fault: no
 *           restart at all, no error;
 *   noise   the far signal gone, white noise at about -20 dBm0 in its
 *           place for 3 s, then the far signal again and 20 s on: the
 *           call up and data again, the last 2 s error free, not a
 *           restart for the frames. (Answering V.90: our renegotiation's
 *           Rd that the noise hid from us retrains once before the caller
 *           is taken for gone, 0.8.0 line E3; between the 0.7.7 merge
 *           and E3 that call was ended, V90M_STOP_SIGNAL.)
 * Each case prints the hearing end's share of wrong bits during the run
 * after the fault and in the last 2 s (bits the checker could not lock on
 * counted as wrong), each end's renegotiations / retrains and the cause of
 * its last one, how many restarts of either end were for the frames (every
 * one, watched sample by sample), and the verdict. Linked with the
 * development archive alone (sim/impair, sim/bert). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"

typedef struct { const char *name; unsigned mods; v90m_conn conn; } mod_t;
static const mod_t MODS[] = {
    { "V.34", V90M_MOD_V34 | V90M_MOD_V22, V90M_CONN_V34 },
    { "V.90", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90 },
};
enum { LOST, LATE, JERK_DROP, JERK_REP, CLEAN, NOISE };
static const char *const FORM[] = { "lost", "late", "jerk-", "jerk+", "clean", "noise" };
enum { HELD, RECOVERED, GARBLED, ENDED };
static const char *const VERDICT[] = { "held", "recovered", "GARBLED", "LOST" };

static int tally[2][6][4];
static long frames_rt[2];       /* cases with a restart for the frames, per modulation */

/* share of wrong bits, per thousand: bits the checker could not lock on as wrong */
static long wrong_pm(cp_ber_t b)
{
    long all = b.bits + b.unlocked;
    return all > 0 ? (b.errs + b.unlocked) * 1000 / all : 0;
}

static int is_frames(v90m_cause c) { return !strcmp(v90m_cause_name(c), "rx_frames"); }

/* every restart of either end, not only the last: v90m_restarts.last after
 * each sample (no two begin in one sample); n_frames counts those whose
 * cause was rx_frames */
static long n_frames;
static v90m_cause last_a, last_b;
static unsigned ms_a, ms_b;
static void see(const v90m_t *m, v90m_cause *last, unsigned *ms)
{
    v90m_restarts r;
    v90m_get_restarts(m, &r);
    if (r.last != V90M_CAUSE_NONE && (r.last != *last || r.last_ms != *ms) && is_frames(r.last)) n_frames++;
    *last = r.last; *ms = r.last_ms;
}
static int step(cpair_t *p)
{
    int up = cp_step(p);
    see(p->a.m, &last_a, &ms_a); see(p->b.m, &last_b, &ms_b);
    return up;
}

/* one case: the fault `form` of `ms` ms (fill zero or noise) heard by the
 * caller (hears 1) or the answerer, 2 s into data mode */
static void one(int mi, int hears, int form, int ms, int fill)
{
    static cpair_t p;
    const mod_t *m = &MODS[mi];
    bearer_cfg bc;
    impair_t *st;
    cp_end_t *e;
    cp_ber_t t0, mid, tail;
    v90m_stats sa, sb;
    v90m_restarts ra, rb;
    long k_end, run = form == CLEAN ? 60 : form == NOISE ? 20 : 12;
    int verdict, pass = 1, fr;

    bearer_cfg_clear(&bc);
    if (form == CLEAN || form == NOISE) {
        /* noise at each end some 45 dB under the signal, B's hybrid's echo */
        bc.noise_a = bc.noise_b = 20; bc.echo_b = 0.1; bc.echo_b_delay = 16;
    }
    n_frames = 0; last_a = last_b = V90M_CAUSE_NONE; ms_a = ms_b = 0;
    if (cp_init(&p, m->mods, m->mods, m->conn, &bc)) { CHECK(0); return; }
    if (cp_to_data(&p, 8000L * 40)) { printf("  %s: no data mode\n", m->name); CHECK(0); cp_free(&p); return; }
    k_end = p.k + 8000L * 2;
    while (p.k < k_end) step(&p);
    st = hears ? &p.line.ab : &p.line.ba;
    e = hears ? &p.b : &p.a;
    st->c.fill = fill ? IMP_FILL_NOISE : IMP_FILL_ZERO;
    switch (form) {
    case LOST: st->c.loss_at = st->n; st->c.loss_n = ms / 10; break;
    case LATE: st->c.late_at = st->n; st->c.late_len = ms * 8; break;
    case JERK_DROP: st->c.jerk_at = st->n; st->c.jerk_len = ms * 8; break;
    case JERK_REP: st->c.jerk_at = st->n; st->c.jerk_len = -ms * 8; break;
    case NOISE: st->c.fill = IMP_FILL_NOISE; st->c.loss_at = st->n; st->c.loss_n = 300; break;
    default: break;
    }
    /* the far signal gone: noise at about -20 dBm0 for 3 s */
    if (form == NOISE) st->c.fill_rms = 1600;
    t0 = cp_ber(e);
    k_end = p.k + 8000L * run;
    while (p.k < k_end && step(&p)) ;
    mid = cp_ber_since(e, t0);
    t0 = cp_ber(e);
    k_end = p.k + 8000L * 2;
    while (p.k < k_end && step(&p)) ;
    tail = cp_ber_since(e, t0);
    v90m_get_stats(p.a.m, &sa); v90m_get_stats(p.b.m, &sb);
    v90m_get_restarts(p.a.m, &ra); v90m_get_restarts(p.b.m, &rb);

    if (p.a.s.end != V90M_END_NONE || p.b.s.end != V90M_END_NONE) verdict = ENDED;
    else if (tail.bits == 0 || tail.errs || tail.losses || tail.unlocked) verdict = GARBLED;
    else if (p.a.stops || p.b.stops || sa.retrains || sb.retrains || sa.renegotiations || sb.renegotiations) verdict = RECOVERED;
    else verdict = HELD;
    fr = n_frames > 0;
    tally[mi][form][verdict]++;
    if (fr) frames_rt[mi]++;

    printf("  %-4s %-8s hears %2d ms %-5s %-5s: wrong %3ld.%ld %% in the %ld s after, %3ld.%ld %% in the last 2 s;"
           " data stopped %ldx; answerer %u/%u %s %s, caller %u/%u %s %s; %ld for the frames -> %s\n",
           m->name, hears ? "caller" : "answerer", ms, form >= CLEAN ? "-" : fill ? "noise" : "zero", FORM[form],
           wrong_pm(mid) / 10, wrong_pm(mid) % 10, run, wrong_pm(tail) / 10, wrong_pm(tail) % 10,
           p.a.stops + p.b.stops,
           ra.reneg_ours + ra.reneg_far, ra.retrain_ours + ra.retrain_far,
           ra.last == V90M_CAUSE_NONE ? "-" : ra.last_retrain ? "retrain" : "reneg", v90m_cause_name(ra.last),
           rb.reneg_ours + rb.reneg_far, rb.retrain_ours + rb.retrain_far,
           rb.last == V90M_CAUSE_NONE ? "-" : rb.last_retrain ? "retrain" : "reneg", v90m_cause_name(rb.last),
           n_frames,
           VERDICT[verdict]);

    switch (form) {
    case LATE: case JERK_DROP: case JERK_REP:
        /* out of step: back in step, by any means, the call up */
        pass = verdict == HELD || verdict == RECOVERED;
        break;
    case LOST:
        /* no shift: no retrain for the frames */
        pass = (verdict == HELD || verdict == RECOVERED) && !fr;
        break;
    case CLEAN:
        pass = verdict == HELD && ra.retrain_ours + ra.reneg_ours + rb.retrain_ours + rb.reneg_ours == 0;
        break;
    case NOISE:
        /* the far end came back: the call up and recovered; and the
         * hearing end's status after its retrain or renegotiation keeps
         * the round trip Phase 2 measured (0.8.0, E15: it read 0), its
         * SNR now apart from the one its last MP was built on */
        pass = !fr && (verdict == HELD || verdict == RECOVERED);
        {
            v90m_stats st; int mp;
            v90m_get_stats(e->m, &st); mp = v90m_get_mp_snr(e->m);
            printf("      its status: round trip %d samples, SNR %d.%d dB; its last MP's SNR %d.%d dB\n", st.rtd,
                   st.snr_db10 / 10, st.snr_db10 % 10, mp / 10, mp < 0 ? 0 : mp % 10);
            if (st.rtd <= 0) pass = 0;
            if (hears == 0 && mp <= 0) pass = 0;      /* (the answerer: V.34 and V.90 report it) */
        }
        break;
    }
    if (!pass) printf("      FAILED\n");
    CHECK(pass);
    cp_free(&p);
}

int main(void)
{
    static const int GAPS[] = { 10, 20, 40, 60 };
    int mi, hears, g, fill, f, v;
    printf("v34align: the V.34 receivers out of step with their frames after a late packet or a clock jerk\n");
    for (mi = 0; mi < 2; mi++) {
        for (hears = 0; hears < 2; hears++)
            for (g = 0; g < 4; g++)
                for (fill = 0; fill < 2; fill++) one(mi, hears, LATE, GAPS[g], fill);
        for (hears = 0; hears < 2; hears++) {
            one(mi, hears, JERK_DROP, 5, 0);
            one(mi, hears, JERK_REP, 5, 0);
        }
        for (hears = 0; hears < 2; hears++)
            for (g = 0; g < 4; g++)
                for (fill = 0; fill < 2; fill++) one(mi, hears, LOST, GAPS[g], fill);
        one(mi, 0, CLEAN, 0, 0);
        for (hears = 0; hears < 2; hears++) one(mi, hears, NOISE, 3000, 1);
    }
    for (mi = 0; mi < 2; mi++) {
        for (f = 0; f < 6; f++) {
            printf("  %-4s %-5s:", MODS[mi].name, FORM[f]);
            for (v = 0; v < 4; v++) printf(" %s %d%s", VERDICT[v], tally[mi][f][v], v < 3 ? "," : "\n");
        }
        printf("  %-4s cases with a restart for the frames: %ld\n", MODS[mi].name, frames_rt[mi]);
    }
    T_REPORT("v34align");
}
