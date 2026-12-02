/* sim/impair (a packet bearer's faults: lost, late and duplicated packets,
 * clock slips and jerks, lateness spikes re-timed past a threshold, the
 * jitter buffer's underrun and re-centre, the named profiles, the two-way
 * bearer with its echo) and sim/bert (the O.150 2^15 - 1 sequence and its
 * self-locking checker). The input is a count, so that each output sample
 * says which input it was. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "../sim/impair.h"
#include "../sim/bert.h"

/* run n samples of the count from *k; the delay (input index - output
 * value) of the last output, or -1 for fill */
static long run(impair_t *p, long *k, long n, int16_t *last)
{
    long i;
    int16_t o = 0;
    for (i = 0; i < n; i++) { o = impair_step(p, (int16_t)(1 + (*k % 30000))); (*k)++; }
    *last = o;
    if (o == 0) return -1;
    return (*k - 1) % 30000 + 1 - o;
}

static void t_clean(void)
{
    static impair_t p; impair_cfg c; long k = 0; int16_t o;
    impair_cfg_clear(&c);
    impair_init(&p, &c);
    CHECK_EQ_I(impair_delay(&p), 160);              /* two 10 ms packets */
    CHECK_EQ_I(run(&p, &k, 1000, &o), 160);
    CHECK_EQ_I(p.st.filled, 0);
    printf("  clean: delay %ld samples (two packets)\n", impair_delay(&p));
}

static void t_loss(void)
{
    static impair_t p; impair_cfg c; long k = 0, i, fill = 0; int16_t o;
    impair_cfg_clear(&c);
    c.loss_at = 1000; c.loss_n = 2;
    impair_init(&p, &c);
    run(&p, &k, 1000, &o);
    for (i = 0; i < 160; i++) { run(&p, &k, 1, &o); fill += o == 0; }
    CHECK_EQ_I(fill, 160);                          /* two packets of silence */
    CHECK_EQ_I(run(&p, &k, 10, &o), 160);           /* and the timing kept */
    CHECK_EQ_I(p.st.lost, 2);
    printf("  loss: 2 packets, %ld samples of fill, delay after %ld\n", p.st.filled, impair_delay(&p));
}

static void t_late_dup(void)
{
    static impair_t p; impair_cfg c; long k = 0, i, fill = 0; int16_t o, before;
    impair_cfg_clear(&c);
    c.late_at = 1000; c.late_len = 160;
    impair_init(&p, &c);
    run(&p, &k, 1000, &o);
    for (i = 0; i < 160; i++) { run(&p, &k, 1, &o); fill += o == 0; }
    CHECK_EQ_I(fill, 160);
    CHECK_EQ_I(run(&p, &k, 10, &o), 320);           /* the stream 20 ms later */
    CHECK_EQ_I(p.st.late, 1);
    printf("  late: 20 ms of fill, delay after %ld (was 160)\n", impair_delay(&p));

    impair_cfg_clear(&c);
    c.dup_at = 1000;
    impair_init(&p, &c);
    k = 0;
    run(&p, &k, 1000, &before);
    for (i = 0; i < 80; i++) {
        int16_t want = p.hist[(p.h - 80) & (IMP_HIST - 1)];
        run(&p, &k, 1, &o);
        if (o != want) break;
    }
    CHECK_EQ_I(i, 80);                              /* the packet before, again */
    CHECK_EQ_I(run(&p, &k, 10, &o), 240);
    printf("  dup: a packet again, delay after %ld\n", impair_delay(&p));
}

static void t_slips(void)
{
    static impair_t p; impair_cfg c; long k = 0; int16_t o, prev;
    impair_cfg_clear(&c);
    c.slip_every = 10000;
    impair_init(&p, &c);
    CHECK_EQ_I(run(&p, &k, 10000 * 5 + 1, &o), 155);    /* 5 dropped */
    CHECK_EQ_I(p.st.slips_drop, 5);
    c.slip_every = -10000;
    impair_init(&p, &c);
    k = 0;
    run(&p, &k, 10000, &prev);
    run(&p, &k, 1, &o);
    CHECK_EQ_I(o, prev);                            /* the last sample once more */
    CHECK_EQ_I(run(&p, &k, 10, &o), 161);
    CHECK_EQ_I(p.st.slips_rep, 1);
    /* a packet again every 1000 samples: the buffer grows past 3 x depth
     * and a packet, and is brought back to its depth */
    impair_cfg_clear(&c);
    c.dup_at = 0; c.dup_period = 1000;
    impair_init(&p, &c);
    k = 0;
    run(&p, &k, 8000, &o);
    CHECK_EQ_I(p.st.recentres, 1);
    CHECK(impair_delay(&p) >= 160 && impair_delay(&p) <= 3 * 160 + 80);
    c.dup_period = 0; c.dup_at = -1;
    /* 100 ppm fast for 40 s: dry once, an underrun, filled again to depth */
    c.slip_every = 10000;
    impair_init(&p, &c);
    k = 0;
    run(&p, &k, 8000L * 250, &o);
    CHECK(p.st.underruns >= 1);
    printf("  slips: 5 dropped -> delay 155, 1 repeated -> 161; packets again: re-centred; 100 ppm fast 250 s: %ld underrun(s)\n",
           p.st.underruns);
}

/* the calibrated profiles (0.8.0, line E8): each drift profile's slips over
 * 60 s, ppm x 480000 / 10^6 within one; ht802v2-step moves the stream by
 * exactly N at its time, both ways, at 1, 8, 40 and 160 samples */
static void t_calibrated(void)
{
    static const struct { const char *name; double ppm; } D[] = {
        { "drift+100", 100 }, { "drift-100", -100 }, { "drift+60", 60 }, { "drift-60", -60 }, { "drift+20", 20 } };
    static const int N[] = { 1, 8, 40, 160, -1, -8, -40, -160 };
    static impair_t p; impair_cfg c; long k; int16_t o;
    unsigned i;
    char name[32];
    for (i = 0; i < sizeof D / sizeof D[0]; i++) {
        long n;
        CHECK_EQ_I(impair_profile(&c, D[i].name, 0), 0);
        c.depth = 4000;     /* (deep enough not to run dry or re-centre in a minute) */
        impair_init(&p, &c);
        k = 0;
        run(&p, &k, 480000, &o);
        n = D[i].ppm > 0 ? p.st.slips_drop : p.st.slips_rep;
        printf("  %-9s 60 s: %ld slips (%.1f expected)\n", D[i].name, n, fabs(D[i].ppm) * 480000 / 1e6);
        CHECK(fabs((double)n - fabs(D[i].ppm) * 480000 / 1e6) <= 1.0);
    }
    for (i = 0; i < sizeof N / sizeof N[0]; i++) {
        long d0, d1;
        snprintf(name, sizeof name, "ht802v2-step:%d", N[i]);
        CHECK_EQ_I(impair_profile(&c, name, 2000), 0);
        c.depth = 1000;
        impair_init(&p, &c);
        k = 0;
        d0 = run(&p, &k, 2000, &o);
        d1 = run(&p, &k, 400, &o);         /* (a repeat plays out a frame at a time) */
        CHECK_EQ_I(d0 - d1, N[i]); CHECK_EQ_I(p.st.jerks, 1);
        run(&p, &k, 8000L * 10, &o);
        CHECK_EQ_I(p.st.jerks, 1);                  /* once */
    }
    printf("  ht802v2-step: the stream moved by exactly N at its time, once (N = +-1, 8, 40, 160)\n");
    CHECK_EQ_I(impair_profile(&c, "ht802v2-step", 0), 0); CHECK_EQ_I(c.jerk_len, 40);
    CHECK_EQ_I(impair_profile(&c, "ht802v2-step:", 0), -1);
    CHECK_EQ_I(impair_profile(&c, "ht802v2-step:0", 0), -1);
    CHECK_EQ_I(impair_profile(&c, "ht802v2-stepx", 0), -1);
}

static void t_jerk_spikes(void)
{
    static impair_t p; impair_cfg c; long k = 0, i, fill = 0; int16_t o;
    CHECK_EQ_I(impair_profile(&c, "ht802v2-sntp", 1000), 0);
    impair_init(&p, &c);
    CHECK_EQ_I(run(&p, &k, 1001, &o), 120);         /* 40 samples dropped at once */
    CHECK_EQ_I(p.st.jerks, 1);
    CHECK_EQ_I(impair_profile(&c, "audiocodes", 1000), 0);
    impair_init(&p, &c);
    k = 0;
    CHECK_EQ_I(run(&p, &k, 1000 + 8000L * 20 * 2, &o), 320);  /* 20, 30 ms: absorbed */
    CHECK_EQ_I(p.st.spikes_absorbed, 2); CHECK_EQ_I(p.st.spikes_retimed, 0);
    for (i = 0; i < 400; i++) { run(&p, &k, 1, &o); fill += o == 0; }
    CHECK_EQ_I(fill, 320);                          /* 40 ms: re-timed */
    CHECK_EQ_I(run(&p, &k, 1, &o), 640);
    CHECK_EQ_I(p.st.spikes_retimed, 1);
    printf("  jerk: 40 samples; audiocodes: 2 absorbed, the 40 ms one re-timed, delay 320 -> 640\n");
    CHECK_EQ_I(impair_profile(&c, "ht802v2", 0), 0);
    CHECK_EQ_I(c.loss_period, 65536L * 80); CHECK_EQ_I(c.loss_at, 80000); CHECK_EQ_I(c.jerk_period, 8000L * 3600);
    CHECK_EQ_I(impair_profile(&c, "nonesuch", 0), -1);
    for (i = 0; impair_profiles[i]; i++) CHECK_EQ_I(impair_profile(&c, impair_profiles[i], 0), 0);
    CHECK_EQ_I(i, 14);
}

static void t_bearer(void)
{
    static bearer_t b; bearer_cfg c; long k; int16_t ar, br;
    long first = -1, moved = -1;
    /* the echo B's hybrid sends back follows the playout: a re-timed 40 ms
     * moves it 320 samples */
    bearer_cfg_clear(&c);
    c.echo_b = 0.5; c.echo_b_delay = 20; c.law = 0;
    c.ab.late_at = 4000; c.ab.late_len = 320;
    bearer_init(&b, &c);
    for (k = 0; k < 8000; k++) {
        bearer_step(&b, (int16_t)(k == 100 || k == 6000 ? 10000 : 0), 0, &ar, &br);
        if (ar != 0 && first < 0) first = k;
        if (ar != 0 && k > 6000 && moved < 0) moved = k;
    }
    CHECK_EQ_I(first - 100, 2 * 160 + 21);          /* both buffers, the hybrid */
    CHECK_EQ_I(moved - 6000, 2 * 160 + 21 + 320);
    printf("  bearer: echo %ld samples late, %ld after a 40 ms re-time\n", first - 100, moved - 6000);
}

static void t_bert(void)
{
    bert_gen_t g; bert_chk_t c; long i, first_unl; int first[32];
    bert_gen_init(&g, 1);
    for (i = 0; i < 32; i++) first[i] = bert_gen_bit(&g);
    for (i = 32; i < 32767; i++) bert_gen_bit(&g);
    for (i = 0; i < 32; i++) if (bert_gen_bit(&g) != first[i]) break;
    CHECK_EQ_I(i, 32);                              /* period 2^15 - 1 */
    bert_chk_init(&c);
    for (i = 0; i < 10000; i++) bert_chk_bit(&c, bert_gen_bit(&g));
    CHECK_EQ_I(c.locks, 1); CHECK_EQ_I(c.errs, 0); CHECK(c.unlocked <= 15 + BERT_LOCK_RUN);
    first_unl = c.unlocked;
    for (i = 0; i < 10000; i++) bert_chk_bit(&c, bert_gen_bit(&g) ^ (i % 1000 == 0));
    CHECK_EQ_I(c.errs, 10);                         /* each wrong bit once */
    CHECK_EQ_I(c.losses, 0);
    bert_gen_bit(&g);                               /* a bit lost: a slip */
    for (i = 0; i < 10000; i++) bert_chk_bit(&c, bert_gen_bit(&g));
    CHECK_EQ_I(c.losses, 1); CHECK_EQ_I(c.locks, 2);
    for (i = 0; i < 1000; i++) bert_chk_bit(&c, 0);    /* a dead line: no lock */
    CHECK_EQ_I(c.locks, 2); CHECK_EQ_I(c.locked, 0);
    printf("  bert: period 32767; locked after %ld bits; 10 errors counted 10; a slip then a dead line: %ld lock losses, %ld errors in their bursts\n",
           first_unl, c.losses, c.burst_errs);
}

int main(void)
{
    printf("impair: a bearer's faults; bert\n");
    t_clean();
    t_loss();
    t_late_dup();
    t_slips();
    t_jerk_spikes();
    t_calibrated();
    t_bearer();
    t_bert();
    T_REPORT("impair");
}
