/* `make ber-long` (not in make check: minutes): a million bits each way
 * through data mode of each modulation over an impaired synthetic line, and
 * the count of the wrong ones. Two of this library's modems (the public API,
 * test/callpair.h); the caller behind sim/dschan: the network's G.711
 * through the far codec's and the caller's filters and 2 km of loop, white
 * noise at -65 dBm0, the caller's hybrid echo at -16 dB, the caller's
 * sample clock 25 ppm fast on a mu-law line, then 25 ppm slow on an A-law
 * one; the caller's signal back on to the network clock, noise (RMS 8,
 * about -66 dBm0), the codec.
 * Data both ways is the O.150 2^15 - 1 sequence, checked by a receiver that
 * finds it by itself and counts each wrong bit once (sim/bert).
 *
 * The rule: from data mode on, the line never loses lock: no stop of the
 * data, no retrain, no renegotiation, the checker never out of step, the
 * call up; then the wrong bits are what is counted. Exit 1 when a run
 * breaks the rule or does not reach data mode. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "bearerrun.h"

#define NBITS 1000000L

static void run(const br_mod_t *m, double ppm, int alaw)
{
    static cpair_t p;
    bearer_cfg bc;
    dschan_cfg dc;
    cp_ber_t ta, tb;
    v90m_stats sa, sb;
    long k_max;
    bearer_cfg_clear(&bc);
    bc.law = alaw; bc.noise_a = 8;
    memset(&dc, 0, sizeof dc);
    dc.loop_km = 2; dc.level_db = -6; dc.noise_dbm0 = -65; dc.echo_db = -16; dc.ppm = ppm; dc.phase = 0.3; dc.seed = 7;
    if (cp_init(&p, m->mods, m->mods, m->conn, &bc)) { CHECK(0); return; }
    cp_set_dschan(&p, &dc);
    if (cp_to_data(&p, 8000L * 60)) {
        printf("  %-7s %+4.0f ppm %s: no data mode (ends %d/%d)\n", m->name, ppm, alaw ? "A-law " : "mu-law", (int)p.a.s.end, (int)p.b.s.end);
        CHECK(0); cp_free(&p); return;
    }
    /* each checker has locked once data moves: from then on */
    k_max = p.k + 8000L;
    while (p.k < k_max && (!p.a.k.locked || !p.b.k.locked) && cp_step(&p)) ;
    CHECK(p.a.k.locked && p.b.k.locked);
    ta = cp_ber(&p.a); tb = cp_ber(&p.b);
    p.a.stops = p.b.stops = 0;
    k_max = p.k + 8000L * 900;
    while (p.k < k_max && (p.a.k.bits - ta.bits < NBITS || p.b.k.bits - tb.bits < NBITS) && cp_step(&p)) ;
    ta = cp_ber_since(&p.a, ta); tb = cp_ber_since(&p.b, tb);
    v90m_get_stats(p.a.m, &sa); v90m_get_stats(p.b.m, &sb);
    printf("  %-7s %+4.0f ppm %s: data at %.1f s, %d bit/s down, %d up; %.0f s of data; down %ld bits, %ld wrong (BER %.1e);"
           " up %ld bits, %ld wrong (BER %.1e); lock losses %ld/%ld, data stopped %ld, retrains %u, renegotiations %u, %s\n",
           m->name, ppm, alaw ? "A-law " : "mu-law", p.t_data / 8000.0, p.b.s.rx_bps, p.a.s.rx_bps, (p.k - p.t_data) / 8000.0,
           tb.bits, tb.errs, tb.bits ? (double)tb.errs / tb.bits : 0.0, ta.bits, ta.errs, ta.bits ? (double)ta.errs / ta.bits : 0.0,
           tb.losses, ta.losses, p.a.stops + p.b.stops, sa.retrains + sb.retrains, sa.renegotiations + sb.renegotiations,
           p.a.s.end == V90M_END_NONE && p.b.s.end == V90M_END_NONE ? "up" : "LOST");
    CHECK(ta.bits >= NBITS); CHECK(tb.bits >= NBITS);
    CHECK_EQ_I(ta.losses + tb.losses, 0);
    CHECK_EQ_I(p.a.stops + p.b.stops, 0);
    CHECK_EQ_I(sa.retrains + sb.retrains + sa.renegotiations + sb.renegotiations, 0);
    CHECK(p.a.s.end == V90M_END_NONE && p.b.s.end == V90M_END_NONE);
    cp_free(&p);
}

int main(void)
{
    int mi;
    printf("ber-long: %ld bits each way, 2 km, -65 dBm0, echo -16 dB, the caller's clock +25 ppm (mu-law), -25 ppm (A-law)\n", NBITS);
    for (mi = 0; mi < BR_NMODS; mi++) { run(&BR_MODS[mi], 25, 0); run(&BR_MODS[mi], -25, 1); }
    T_REPORT("ber_long");
}
