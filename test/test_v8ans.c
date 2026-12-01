/* End-to-end V.8: our answer side against a calling-modem peer, through the
 * PSTN channel simulator (mu-law both ways, hybrid echo, noise). */
#include <string.h>
#include <math.h>
#include "test.h"
#include "../modem/v8ans.h"
#include "../sim/v8call.h"
#include "../sim/channel.h"
#include "../sim/g711.h"

#define FS 8000
#define AMP 5600          /* about -12 dBm0 */

typedef struct {
    int ans_result, selected, done_at;
    int first_tx, ansam_start, jm_start, post_start, jm_end;
    int cm_sent_at_jm, caller_done, quiet_ok, post_quiet;
    v8_menu_t cm, jm_seen;
    int caller_got_jm;
    int x2;                 /* v8ans_x2() at the end */
    int njm_tx;             /* JM samples sent (in jm_tx) */
    int neg_first, neg_last;    /* JM samples (from the JM's start) sent with jm_sign -1 */
    int wrap[64], nwrap;    /* indices into jm_tx where a JM begins again */
    int cj_end;             /* the caller's carrier ended (CJ, or g_cm_stop): sample, -1 */
} outcome;

/* x2 (modem/v8ans, docs/history/x2-facts.md "Phase 1"): 0 not offered,
 * 1 offered on a mu-law line, 2 offered on an A-law line */
static int g_x2;
/* 1: the caller cannot take an inverted JM (v8rx jm_flip 0), as a hardware
 * V.34 modem's strict V.8 receiver */
static int g_strict;
#define JM_MAX (5 * FS)
static int16_t jm_tx[2][JM_MAX];
static int g_slot;          /* which jm_tx the run fills */
/* the caller's v8call cj_cut and cm_stop (sim/v8call.h), 0 off */
static int g_cj_cut, g_cm_stop;
static unsigned g_seed = 4242;  /* the channel's noise */

static void run(const v8_menu_t *caller_cm, const v8_menu_t *local,
                double noise_dbfs, double echo, int max_s, outcome *o)
{
    static const double one[1] = {1.0};
    channel_cfg cfg; channel_t ch;
    v8ans_t ans; v8call_t call;
    int16_t atx = 0, ctx = 0, arx, crx;
    v8a_state prev = V8A_SILENCE, st;
    int n;

    memset(&cfg, 0, sizeof cfg);
    cfg.ds_pad_db = 0; cfg.ds_noise_dbfs = noise_dbfs; cfg.us_noise_dbfs = noise_dbfs;
    cfg.ds_taps = one; cfg.ds_ntaps = 1; cfg.us_taps = one; cfg.us_ntaps = 1;
    cfg.echo_gain = echo; cfg.echo_delay = 37; cfg.full_scale = 32124.0; cfg.seed = g_seed;
    channel_init(&ch, &cfg);
    v8ans_init(&ans, FS, AMP, local);
    if (g_x2 == 1) v8ans_offer_x2(&ans);     /* (2: an A-law line, x2 not offered) */
    if (caller_cm) {
        v8call_init(&call, FS, AMP, caller_cm); if (g_strict) call.rx.jm_flip = 0;
        call.cj_cut = g_cj_cut; call.cm_stop = g_cm_stop;
    }
    memset(o, 0, sizeof *o);
    o->first_tx = o->ansam_start = o->jm_start = o->post_start = o->done_at = o->jm_end = -1;
    o->cj_end = -1;
    o->neg_first = o->neg_last = -1;
    o->quiet_ok = 1; o->post_quiet = 1;

    for (n = 0; n < max_s * FS; n++) {
        double client_rx; uint8_t srv;
        channel_tick(&ch, linear_to_ulaw(atx), (double)ctx, &client_rx, &srv);
        arx = (int16_t)ulaw_to_linear(srv);
        crx = (int16_t)lround(client_rx);
        if (caller_cm) {
            v8c_state cs = call.state;
            v8call_tick(&call, crx, &ctx);
            if (cs != V8C_POST && call.state == V8C_POST) o->cj_end = n;
        }
        { int was_post = (ans.state == V8A_POST), was_jm = (ans.state == V8A_JM), pos = ans.jmpos;
          st = v8ans_tick(&ans, arx, &atx);
          if (was_post && atx != 0) o->post_quiet = 0;
          if (was_jm && o->njm_tx < JM_MAX) {
              if (pos != 0 && ans.jmpos == 0 && o->nwrap < 64) o->wrap[o->nwrap++] = o->njm_tx + 1;
              if (ans.jm_sign < 0) { if (o->neg_first < 0) o->neg_first = o->njm_tx; o->neg_last = o->njm_tx; }
              jm_tx[g_slot][o->njm_tx++] = atx;
          } }
        if (atx != 0 && o->first_tx < 0) o->first_tx = n;
        if (st != prev) {
            if (prev == V8A_JM) o->jm_end = n;
            if (st == V8A_ANSAM) o->ansam_start = n;
            if (st == V8A_JM) { o->jm_start = n; o->cm_sent_at_jm = caller_cm ? call.cm_sent : 0; }
            if (st == V8A_POST) o->post_start = n;
            if (st == V8A_DONE) o->done_at = n;
            prev = st;
        }
        if (st == V8A_DONE) break;
    }
    o->ans_result = ans.result; o->selected = ans.selected; o->cm = ans.cm;
    o->x2 = v8ans_x2(&ans);
    if (caller_cm) {
        /* let the caller finish its own 75 ms */
        int k; for (k = 0; k < FS && call.state != V8C_DONE; k++) v8call_tick(&call, 0, &ctx);
        o->caller_done = (call.state == V8C_DONE);
        o->caller_got_jm = call.got_jm; o->jm_seen = call.jm;
    }
}

/* Our JM under way and only noise heard (no caller, or one gone): white
 * noise at rms `rms`, linear, straight into v8ans (no channel). 1 if V.8
 * ended with CJ taken (a false CJ), else 0 (JM ran its V8A_JM_MS). */
static int jm_noise(const v8_menu_t *local, double rms, uint32_t seed)
{
    static v8ans_t ans;
    uint8_t oct[V8_MAX_OCTETS];
    v8_menu_t cm;
    int16_t tx;
    long n;
    int no;
    memset(&cm, 0, sizeof cm);
    cm.call_function = V8_CALLF_DATA; cm.modes = V8_MOD_V34 | V8_MOD_V22; cm.n_mod_octets = 3;
    v8ans_init(&ans, FS, AMP, local);
    v8_build_jm(&cm, local, &ans.jm);
    no = v8_encode(&ans.jm, oct, V8_MAX_OCTETS);
    v8ans_send_jm(&ans, oct, no);
    for (n = 0; n < 6L * FS && ans.state == V8A_JM; n++) {
        double u1, u2, g;
        seed = seed * 1664525u + 1013904223u; u1 = ((seed >> 8) + 1.0) / 16777217.0;
        seed = seed * 1664525u + 1013904223u; u2 = (seed >> 8) / 16777216.0;
        g = sqrt(-2.0 * log(u1)) * cos(6.283185307179586 * u2) * rms;
        if (g > 32767) g = 32767;
        if (g < -32768) g = -32768;
        v8ans_tick(&ans, (int16_t)lround(g), &tx);
    }
    return ans.state != V8A_JM && ans.result == V8A_RES_OK;
}

int main(void)
{
    v8_menu_t local, cm;
    outcome o;

    memset(&local, 0, sizeof local);
    local.call_function = V8_CALLF_DATA;
    local.modes = V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21;
    local.pcm = V8_PCM_DIGITAL;
    local.prot = V8_PROT_LAPM;
    local.access = V8_ACC_DIGITAL;

    /* 1. V.90 analogue caller, clean-ish line with hybrid echo */
    memset(&cm, 0, sizeof cm);
    cm.call_function = V8_CALLF_DATA;
    cm.modes = V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21;
    cm.n_mod_octets = 3;
    cm.has_pcm = 1; cm.pcm = V8_PCM_ANALOG;
    cm.has_access = 1;
    cm.has_prot = 1; cm.prot = V8_PROT_LAPM;
    run(&cm, &local, -55.0, 0.2, 15, &o);
    CHECK_EQ_I(o.ans_result, V8A_RES_OK);
    CHECK_EQ_I(o.selected, V8_SEL_V90);
    CHECK(o.done_at > 0);
    CHECK_EQ_I(o.cm.modes, cm.modes);                 /* CM decoded as sent */
    CHECK(o.cm.has_pcm && o.cm.pcm == V8_PCM_ANALOG);
    CHECK(o.first_tx >= FS / 5);                      /* >= 0.2 s initial silence */
    CHECK(o.cm_sent_at_jm >= 2);                      /* JM only after 2 CMs */
    CHECK(o.caller_done && o.caller_got_jm);          /* peer saw 2 identical JMs */
    CHECK(o.jm_seen.has_pcm && o.jm_seen.pcm == V8_PCM_DIGITAL);
    CHECK(o.jm_seen.has_access && (o.jm_seen.access & V8_ACC_DIGITAL));
    CHECK_EQ_I(o.jm_seen.modes, V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21);
    CHECK(o.post_quiet);                              /* silence after CJ ... */
    CHECK_NEAR((o.done_at - o.post_start) * 1000.0 / FS, 75.0, 5.0);   /* ... for 75 +/- 5 ms */

    /* 2. V.22bis-only V.8 caller */
    memset(&cm, 0, sizeof cm);
    cm.call_function = V8_CALLF_DATA; cm.modes = V8_MOD_V22; cm.n_mod_octets = 3;
    run(&cm, &local, -55.0, 0.2, 15, &o);
    CHECK_EQ_I(o.ans_result, V8A_RES_OK);
    CHECK_EQ_I(o.selected, 4);

    /* 3. noisy line (about 20 dB SNR) with strong echo */
    cm.modes = V8_MOD_V34 | V8_MOD_V22; cm.has_pcm = 1; cm.pcm = V8_PCM_ANALOG; cm.has_access = 1;
    run(&cm, &local, -35.0, 0.35, 15, &o);
    CHECK_EQ_I(o.ans_result, V8A_RES_OK);
    CHECK_EQ_I(o.selected, V8_SEL_V90);

    /* 4. no V.8 caller: only echo + noise come back. ANSam runs 5 +/- 1 s, then
     *    75 ms silence, result NO_CM (no false CM from our own echo) */
    run(NULL, &local, -45.0, 0.35, 15, &o);
    CHECK_EQ_I(o.ans_result, V8A_RES_NO_CM);
    CHECK_NEAR((o.post_start - o.ansam_start) / (double)FS, 5.0, 1.0);
    CHECK_NEAR((o.done_at - o.post_start) * 1000.0 / FS, 75.0, 5.0);
    CHECK(o.jm_start < 0);

    /* 5. x2 (docs/history/x2-facts.md "Phase 1"). A caller whose CM offers
     *    V.34 and no PCM, on a mu-law line, with x2 offered: the JM octets as
     *    today, the carrier inverted after each complete JM. */
    {
        outcome o0, o1;
        int k, j, n, same = 1, flip_ok = 1;
        memset(&cm, 0, sizeof cm);
        cm.call_function = V8_CALLF_DATA; cm.modes = V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21; cm.n_mod_octets = 3;
        cm.has_prot = 1; cm.prot = V8_PROT_LAPM;
        g_x2 = 0; g_slot = 0; run(&cm, &local, -55.0, 0.2, 15, &o0);
        g_x2 = 1; g_slot = 1; run(&cm, &local, -55.0, 0.2, 15, &o1);
        CHECK_EQ_I(o0.x2, 0); CHECK_EQ_I(o1.x2, 1);
        CHECK_EQ_I(o1.ans_result, V8A_RES_OK); CHECK_EQ_I(o1.selected, 1);
        CHECK(o1.caller_done && o1.caller_got_jm);
        CHECK(!o1.jm_seen.has_access);                  /* this CM has no access octet */
        CHECK_EQ_I(o1.jm_seen.modes, o0.jm_seen.modes);
        CHECK(o1.nwrap >= 2);
        n = o0.njm_tx < o1.njm_tx ? o0.njm_tx : o1.njm_tx;
        CHECK(n > o1.wrap[1]);
        /* JM number j (from 0) is today's times (-1)^j */
        for (k = 0, j = 0; k < n; k++) {
            int sign;
            while (j < o1.nwrap && k >= o1.wrap[j]) j++;
            sign = (j & 1) ? -1 : 1;
            if (jm_tx[1][k] != sign * jm_tx[0][k]) flip_ok = 0;
        }
        CHECK(flip_ok);
        CHECK_EQ_I(o1.wrap[0], o0.wrap[0]);
        printf("  x2 JM: %d JMs sent, %d samples compared, the sign flips after each\n", o1.nwrap, n);

        /* the CM carries the PSTN access octet (the Courier's 0d): the JM
         * returns it with "DCE on digital network" (the I-modem's 8d) */
        cm.has_access = 1; cm.access = 0;
        g_x2 = 1; g_slot = 1; run(&cm, &local, -55.0, 0.2, 15, &o1);
        CHECK_EQ_I(o1.x2, 1); CHECK_EQ_I(o1.selected, 1);
        CHECK(o1.caller_done && o1.caller_got_jm);
        CHECK(o1.jm_seen.has_access); CHECK_EQ_I(o1.jm_seen.access, V8_ACC_DIGITAL);
        {
            uint8_t oct[V8_MAX_OCTETS]; int no = v8_encode(&o1.jm_seen, oct, V8_MAX_OCTETS);
            CHECK(no >= 1); CHECK_EQ_I(oct[no - 1], 0x8d);
        }
        g_x2 = 0; g_slot = 0; run(&cm, &local, -55.0, 0.2, 15, &o0);
        CHECK_EQ_I(o0.x2, 0); CHECK(!o0.jm_seen.has_access);      /* today: none */

        /* A-law: no x2, JM as today */
        g_x2 = 2; g_slot = 1; run(&cm, &local, -55.0, 0.2, 15, &o1);
        CHECK_EQ_I(o1.x2, 0); CHECK(!o1.jm_seen.has_access);
        CHECK_EQ_I(o1.njm_tx, o0.njm_tx);
        for (k = 0; k < o0.njm_tx && k < o1.njm_tx; k++) if (jm_tx[0][k] != jm_tx[1][k]) same = 0;
        CHECK(same);

        /* a CM with PCM (a V.90 caller): V.90 and the JM as today */
        cm.has_pcm = 1; cm.pcm = V8_PCM_ANALOG;
        g_x2 = 0; g_slot = 0; run(&cm, &local, -55.0, 0.2, 15, &o0);
        g_x2 = 1; g_slot = 1; run(&cm, &local, -55.0, 0.2, 15, &o1);
        CHECK_EQ_I(o1.x2, 0); CHECK_EQ_I(o1.selected, V8_SEL_V90);
        CHECK_EQ_I(o1.njm_tx, o0.njm_tx);
        same = 1;
        for (k = 0; k < o0.njm_tx && k < o1.njm_tx; k++) if (jm_tx[0][k] != jm_tx[1][k]) same = 0;
        CHECK(same);

        /* a CM with digital PCM and V.34 and no analogue PCM: the plan's gate
         * is "V.34 and no PCM", so no x2 */
        cm.has_pcm = 1; cm.pcm = V8_PCM_DIGITAL;
        g_x2 = 1; g_slot = 1; run(&cm, &local, -55.0, 0.2, 15, &o1);
        CHECK_EQ_I(o1.x2, 0);
        g_x2 = 0;
    }

    /* 6. x2 offered, and a caller that cannot take the inverted JM (WebTV
     *    boxes: a CM of V.34, V.32bis, V.22bis, V.23, V.21, no PCM, no access
     *    octet; a strict V.8 receiver). The JM is inverted only at first
     *    (V8A_X2_FLIP_MS), then plain: the caller takes it, sends CJ, V.34. */
    {
        memset(&cm, 0, sizeof cm);
        cm.call_function = V8_CALLF_DATA;
        cm.modes = V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V23 | V8_MOD_V21; cm.n_mod_octets = 3;
        g_strict = 1;
        g_x2 = 0; g_slot = 0; run(&cm, &local, -55.0, 0.2, 15, &o);       /* no x2: as today */
        CHECK_EQ_I(o.ans_result, V8A_RES_OK); CHECK_EQ_I(o.selected, V8_SEL_V34);
        g_x2 = 1; g_slot = 1; run(&cm, &local, -55.0, 0.2, 15, &o);
        printf("  strict caller, x2 offered: result %d, selected %d, x2 %d, JM %d ms, %d JMs\n",
               o.ans_result, o.selected, o.x2, o.jm_end >= 0 ? (o.jm_end - o.jm_start) * 1000 / FS : -1, o.nwrap);
        CHECK_EQ_I(o.ans_result, V8A_RES_OK);
        CHECK_EQ_I(o.selected, V8_SEL_V34);
        CHECK_EQ_I(o.x2, 1);                                    /* Phase 2 still offers x2 */
        CHECK(o.caller_done && o.caller_got_jm);
        CHECK(o.jm_end > 0 && o.jm_end - o.jm_start < FS * 3); /* CJ within ~2.5 s */
        CHECK(o.jm_end - o.jm_start > V8A_X2_FLIP_MS * FS / 1000);
        /* inverted at first; after V8A_X2_FLIP_MS (and the JM then under way)
         * the sign stays + */
        CHECK(o.neg_first >= 0);
        CHECK(o.neg_last >= 0 && o.neg_last < V8A_X2_FLIP_MS * FS / 1000 + (o.wrap[1] - o.wrap[0]));
        g_strict = 0; g_x2 = 0;
    }

    /* 7. A CJ cut short by the caller's carrier (V.8 8.2.3: "In the case
     *    that CJ is not correctly received, other criteria may be used ...
     *    the absence of CM"). conexant-hsfi-31200 (Gough Lui's 2017 V.34
     *    set, left channel): CM, our JM, then two zero octets of CJ, its
     *    V.21(L) carrier gone about a bit before the third octet's stop bit
     *    (that octet read 80), 75 ms of nothing and its INFO0c. We sent JM
     *    on for its full 5 s while it waited in Phase 2. Two zero octets and
     *    then no carrier are a CJ: JM stops there. CJ is 30 bits, 800
     *    samples; the third octet's start bit begins at 533. */
    {
        int cut, bad = 0, runs = 0, worst = 0;
        memset(&cm, 0, sizeof cm);
        cm.call_function = V8_CALLF_DATA;
        cm.modes = V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21; cm.n_mod_octets = 3;
        cm.has_pcm = 1; cm.pcm = V8_PCM_ANALOG; cm.has_access = 1;
        cm.has_prot = 1; cm.prot = V8_PROT_LAPM;
        /* the recording's: the carrier gone in the third octet's bit 7 */
        g_cj_cut = 28 * 8000 / 300 + 8;
        run(&cm, &local, -55.0, 0.2, 15, &o);
        CHECK_EQ_I(o.ans_result, V8A_RES_OK);
        CHECK_EQ_I(o.selected, V8_SEL_V90);
        CHECK(o.cj_end > 0 && o.jm_end >= o.cj_end && o.jm_end - o.cj_end < FS / 50);   /* 20 ms */
        CHECK(o.post_quiet);
        CHECK_NEAR((o.done_at - o.post_start) * 1000.0 / FS, 75.0, 5.0);
        printf("  CJ cut at bit 28: JM ended %.1f ms after the caller's carrier\n",
               o.jm_end >= 0 && o.cj_end >= 0 ? (o.jm_end - o.cj_end) * 1000.0 / FS : -1.0);
        /* anywhere from the third octet's start bit to its end, and on a
         * noisier line */
        for (cut = 533; cut <= 800; cut += 11) {
            int k;
            for (k = 0; k < 2; k++) {
                g_cj_cut = cut;
                run(&cm, &local, k ? -45.0 : -55.0, 0.2, 15, &o);
                runs++;
                if (o.ans_result != V8A_RES_OK || o.cj_end < 0 || o.jm_end < o.cj_end
                    || o.jm_end - o.cj_end >= FS / 50) {
                    bad++;
                    printf("  CJ cut at sample %d (noise %d): result %d, JM end - carrier end %d\n",
                           cut, k ? -45 : -55, o.ans_result, o.jm_end - o.cj_end);
                } else if (o.jm_end - o.cj_end > worst) worst = o.jm_end - o.cj_end;
            }
        }
        printf("  CJ cut inside its third octet: %d of %d runs taken, JM at most %.1f ms longer\n",
               runs - bad, runs, worst * 1000.0 / FS);
        CHECK_EQ_I(bad, 0);
        /* one zero octet, then the carrier gone: not a CJ (JM runs out) */
        for (cut = 0; cut < 500; cut += 61) {
            g_cj_cut = cut + 1;
            run(&cm, &local, -55.0, 0.2, 15, &o);
            CHECK_EQ_I(o.ans_result, V8A_RES_NO_CJ);
        }
        g_cj_cut = 0;

        /* 8. the caller's carrier ends in the middle of its CM, no CJ: not a
         *    CJ, wherever in the CM it stops (one CM of this caller is
         *    20 + 10 x 5 bits, 1867 samples; every 23 samples, two CMs) */
        bad = runs = 0;
        for (cut = 1; cut < 2 * 1867; cut += 23) {
            g_cm_stop = cut;
            run(&cm, &local, -55.0, 0.2, 15, &o);
            runs++;
            if (o.ans_result != V8A_RES_NO_CJ) { bad++; printf("  CM stopped at %d: result %d\n", cut, o.ans_result); }
        }
        printf("  CM stopped without CJ: %d of %d runs with JM to its end\n", runs - bad, runs);
        CHECK_EQ_I(bad, 0);

        /* 8b. the same with strong echo and noise near our squelch: there the
         *     echo of our JM and the noise can make two zero octets and a
         *     dip, and end JM early after the caller has stopped (harmless:
         *     NO_CJ goes on to Phase 2 just as OK does). A CJ taken must
         *     come after the caller's carrier has gone, never during its CM */
        {
            static const double ec[] = { 0.35, 0.42, 0.5 };
            int e, early = 0, during = 0;
            runs = 0;
            for (e = 0; e < 3; e++)
                for (cut = 1; cut < 2 * 1867; cut += 37) {
                    g_cm_stop = cut;
                    g_seed = 5003u + 7u * (unsigned)runs;   /* a noise of its own each run */
                    run(&cm, &local, -45.0, ec[e], 15, &o);
                    runs++;
                    if (o.ans_result == V8A_RES_OK) {
                        early++;
                        if (o.cj_end < 0 || o.jm_end <= o.cj_end) {
                            during++;
                            printf("  CM stopped at %d, echo %.2f: CJ taken while it still sent CM\n", cut, ec[e]);
                        }
                    }
                }
            printf("  CM stopped without CJ, echo 0.35-0.5, -45 dBFS: %d of %d runs ended JM early,"
                   " %d of them while CM was still sent\n", early, runs, during);
            CHECK_EQ_I(during, 0);
            g_seed = 4242;
        }
        g_cm_stop = 0;
    }

    /* 9. no false CJ from noise while our JM is sent: white noise from
     *    below our V.21 squelch (SQUELCH_AMP 110 peak, about 78 rms in
     *    band) to well above it, 5 s each */
    {
        static const double lev[] = { 40, 60, 80, 100, 130, 170, 250, 400, 800, 2000 };
        int i, s2, fal = 0, runs = 0;
        for (i = 0; i < (int)(sizeof lev / sizeof lev[0]); i++)
            for (s2 = 0; s2 < 6; s2++) { fal += jm_noise(&local, lev[i], 1234u + 7919u * (uint32_t)(s2 + 10 * i)); runs++; }
        printf("  JM against noise: %d false CJ in %d runs of 5 s\n", fal, runs);
        CHECK_EQ_I(fal, 0);
    }

    /* 10. a caller that goes on with CM through our whole JM (it never takes
     *     it, never sends CJ), on noisy lines down to about 8 dB SNR and
     *     with strong echo: never a CJ (a bit error in CM is no zero octet
     *     pair, and its carrier stays) */
    {
        static const double nz[] = { -40.0, -33.0, -29.0, -26.0, -24.0 };
        int i, s2, fal = 0, runs = 0, jm = 0;
        memset(&cm, 0, sizeof cm);
        cm.call_function = V8_CALLF_DATA;
        cm.modes = V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21; cm.n_mod_octets = 3;
        cm.has_pcm = 1; cm.pcm = V8_PCM_ANALOG; cm.has_access = 1;
        g_cm_stop = 10 * FS;
        for (i = 0; i < (int)(sizeof nz / sizeof nz[0]); i++)
            for (s2 = 0; s2 < 3; s2++) {
                g_seed = 977u + 131u * (unsigned)(s2 + 3 * i);
                run(&cm, &local, nz[i], 0.35, 15, &o);
                runs++;
                if (o.jm_start >= 0) jm++;
                if (o.ans_result == V8A_RES_OK) { fal++; printf("  CM in noise %.0f dBFS, seed %u: CJ taken\n", nz[i], g_seed); }
            }
        printf("  CM on through JM in noise: %d false CJ in %d runs (%d reached JM)\n", fal, runs, jm);
        CHECK_EQ_I(fal, 0);
        CHECK(jm >= runs / 2);
        g_cm_stop = 0; g_seed = 4242;
    }

    T_REPORT("v8ans");
}
