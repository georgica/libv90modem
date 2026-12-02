/* tools/burst_sweep.c (0.8.0 F13): one cell of tools/burst-sweep.sh. The V.34
 * upstream receiver (modem/v34up, through the engine that owns it) against
 * a simulated far end, on a line with white noise and the echo of our own
 * signal; 4 s of data mode, cut into 100 ms windows, each with 32 or more
 * wrong bits a burst (line B saw 46 to 113 bits: one or two trellis error
 * events times the descrambler's 3).
 *
 *   burst_sweep p34 SNR ECHO ALIGN SEED   V.90's upstream (modem/p34d against
 *                                         sim/p34a, test/test_p34.c's line)
 *   burst_sweep v34 SNR ECHO ALIGN SEED   V.34 answering (modem/v34dx, answer
 *                                         role, against v34dx in the call
 *                                         role, test/dxline.h's line)
 *   burst_sweep v3429 SNR ECHO ALIGN SEED the same at 3429 symbols a second
 *                                         (0.8.0 F19; v34 is 3200)
 *
 * SNR: the far signal over the noise at our input, dB. ECHO: our signal's
 * echo into our receiver, dB under what we send. ALIGN: samples added to
 * the far signal's delay (where its symbols fall against ours, 0..5).
 * Prints one line: mode snr echo align seed rate trn_snr data_snr bits bad
 * bursts. The rate is the one the engine took at the start-up; built with
 * -DV34UP_RATE_PLUS=n, n steps past what TRN's rule gave (the sweep's
 * "above the cap"). Host only, a development tool: not part of check. */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "dxline.h"
#include "../modem/p34d.h"
#include "../modem/v34dx.h"
#include "../sim/p34a.h"
#include "../sim/noise.h"
#include "../v90/v90_pcm.h"

#define DATA_MS 4000
#define WIN 800                 /* 100 ms */
#define BURST 32

typedef struct { uint32_t s; long n, bad; } prbs_t;
static int prbs_next(prbs_t *p) { p->s = p->s * 1103515245u + 12345u; return (int)((p->s >> 16) & 1); }
static prbs_t src_d, sink_d, src_a, sink_a;
static int  dsrc(void *u) { (void)u; src_d.n++; return prbs_next(&src_d); }
static void dsink(void *u, int bit) { (void)u; sink_d.n++; if (prbs_next(&sink_d) != (bit & 1)) sink_d.bad++; }
static int  asrc(void *u) { (void)u; src_a.n++; return prbs_next(&src_a); }
static void asink(void *u, int bit) { (void)u; sink_a.n++; if (prbs_next(&sink_a) != (bit & 1)) sink_a.bad++; }

typedef struct { int rate, trn, data; long bits, bad, bursts; } res_t;

/* the windows: bits wrong in each 100 ms of data mode */
static void window(long n, long *last_bad, long bad_now, long *bursts)
{
    if (n % WIN == 0) { if (bad_now - *last_bad >= BURST) (*bursts)++; *last_bad = bad_now; }
}

#define MAXD 2048
static int run_p34(double snr, double echo_db, int align, unsigned seed, res_t *o)
{
    static p34d_t d; static p34a_t a;
    static uint8_t dl_o[MAXD]; static double dl_u[MAXD]; static int16_t dl_e[MAXD];
    p34d_cfg dc; p34a_cfg ac; rng_t rng;
    const int d_down = 20, d_up = 24 + align;
    double gain = 2000, nrms = gain / pow(10.0, snr / 20.0), echo = pow(10.0, -echo_db / 20.0);
    uint8_t oct = v90_pcm_octet(0, 0, 1);
    long i, at = -1, last = 0;
    int k, starts = 0;
    memset(&dc, 0, sizeof dc); memset(&ac, 0, sizeof ac); memset(o, 0, sizeof *o);
    memset(dl_u, 0, sizeof dl_u); memset(dl_e, 0, sizeof dl_e);
    for (k = 0; k < MAXD; k++) dl_o[k] = oct;
    src_d.s = 11; sink_a.s = 11; src_a.s = 23; sink_d.s = 23;
    src_d.n = sink_d.n = src_a.n = sink_a.n = sink_d.bad = sink_a.bad = 0;
    dc.sym_rate = 3200; dc.car_num = 3; dc.car_den = 5;
    dc.uinfo = 91; dc.rtd = d_down + d_up; dc.echo_delay = 0;
    dc.getbit = dsrc; dc.putbit = dsink;
    if (p34d_init(&d, &dc) != 0) return -1;
    ac.uinfo = 91; ac.sym_rate = 3200; ac.fc = 1920; ac.gain = gain; ac.sil0 = 224; ac.ntrn = 600; ac.jd_wait = 100;
    ac.dil_syms = 1500; ac.Kt = 12; ac.Mt = 4; ac.Kd = 32; ac.Md = 41; ac.up_rates = 0x1FFF;
    ac.getbit = asrc; ac.putbit = asink;
    p34a_init(&a, &ac);
    rng_seed(&rng, 99 + seed);
    for (i = 0; i < 8000L * 40; i++) {
        double rx = dl_u[(i - d_up + MAXD) % MAXD] + echo * dl_e[(i - 9 + MAXD) % MAXD]
                  + 0.3 * echo * dl_e[(i - 14 + MAXD) % MAXD] + nrms * rng_gauss(&rng);
        if (rx > 32767) rx = 32767;
        if (rx < -32768) rx = -32768;
        oct = p34d_tick(&d, (int16_t)floor(rx + 0.5));
        dl_o[i % MAXD] = oct; dl_e[i % MAXD] = (int16_t)v90_octet_linear(0, oct);
        dl_u[i % MAXD] = p34a_tick(&a, dl_o[(i - d_down + MAXD) % MAXD]);
        if (a.data_starts != starts) { starts = a.data_starts; src_a.s = 23; }   /* (its data pump begun again) */
        if (d.state == P34_FAILED || d.state == P34_RETRAIN) break;
        if (at < 0 && d.state == P34_DATA && d.up.rx_ready) { at = i; o->rate = d.up_rate; o->trn = d.snr_db10; sink_d.s = 23; sink_d.n = sink_d.bad = 0; }
        if (at >= 0) {
            window(i - at, &last, sink_d.bad, &o->bursts);
            if (i - at >= 8L * DATA_MS) break;
        }
    }
    if (at < 0) return -1;
    o->data = v34up_snr_db10(v34up_mse_mean(&d.up));
    o->bits = sink_d.n; o->bad = sink_d.bad;
    return 0;
}

static int run_v34(double snr, double echo_db, int align, unsigned seed, int k, res_t *o)
{
    static v34dx_t A, C;
    static dxline_t line;
    static bend_t ua, uc;
    v34dx_cfg a, c;
    dxline_cfg lc;
    int16_t arx = 0, crx = 0;
    long i, at = -1, last = 0, n0 = 0, e0 = 0;
    memset(&lc, 0, sizeof lc); memset(o, 0, sizeof *o);
    lc.d_ca = 20 + align; lc.d_ac = 24; lc.g_ca = lc.g_ac = 0.5;
    lc.echo_a = pow(10.0, -echo_db / 20.0) / 0.84; lc.echo_c = 0.3;     /* (the echo's taps sum to 0.84 in power, near) */
    lc.noise_a = 0.5 * 3000 / pow(10.0, snr / 20.0);
    memset(&a, 0, sizeof a); memset(&c, 0, sizeof c);
    a.answer = 1; a.sym_rate = c.sym_rate = v34_symbol_rate(k);
    v34_carrier(k, 0, &a.tx_car_num, &a.tx_car_den); c.rx_car_num = a.tx_car_num; c.rx_car_den = a.tx_car_den;
    v34_carrier(k, 1, &c.tx_car_num, &c.tx_car_den); a.rx_car_num = c.tx_car_num; a.rx_car_den = c.tx_car_den;
    a.level = c.level = 3000; a.rtd = c.rtd = lc.d_ca + lc.d_ac; a.lead = 456; a.peer_1664 = c.peer_1664 = 1;
    /* (test/dxline.h's ends: each restarts its sequences with its data pumps) */
    a.getbit = c.getbit = bend_get; a.putbit = c.putbit = bend_put; a.user = &ua; c.user = &uc;
    dxline_init(&line, &lc); rng_seed(&line.rng, 4321 + seed);
    if (v34dx_init(&A, &a) != 0 || v34dx_init(&C, &c) != 0) return -1;
    bend_init(&ua, &A, 0x1234567, 0x7654321); bend_init(&uc, &C, 0x7654321, 0x1234567);
    for (i = 0; i < 8000L * 40; i++) {
        int16_t atx = v34dx_tick(&A, arx), ctx = v34dx_tick(&C, crx);
        dxline_step(&line, atx, ctx, &arx, &crx);
        if (A.state >= DX_RETRAIN || C.state >= DX_RETRAIN) break;
        if (at < 0 && A.state == DX_DATA && C.state == DX_DATA && A.up.rx_ready) {
            at = i; o->rate = A.rx_rate; o->trn = A.snr_db10; n0 = ua.sink.n; e0 = ua.sink.errs;
        }
        if (at >= 0) {
            window(i - at, &last, ua.sink.errs - e0, &o->bursts);
            if (i - at >= 8L * DATA_MS) break;
        }
    }
    if (at < 0) return -1;
    o->data = v34up_snr_db10(v34up_mse_mean(&A.up));
    o->bits = ua.sink.n - n0; o->bad = ua.sink.errs - e0;
    return 0;
}

int main(int argc, char **argv)
{
    res_t o;
    int r;
    if (argc != 6) { fprintf(stderr, "usage: burst_sweep p34|v34|v3429 SNR ECHO ALIGN SEED\n"); return 2; }
    r = !strcmp(argv[1], "p34") ? run_p34(atof(argv[2]), atof(argv[3]), atoi(argv[4]), (unsigned)atoi(argv[5]), &o)
                                : run_v34(atof(argv[2]), atof(argv[3]), atoi(argv[4]), (unsigned)atoi(argv[5]),
                                          !strcmp(argv[1], "v3429") ? 5 : 4, &o);
    if (r != 0) { printf("%s %s %s %s %s nodata\n", argv[1], argv[2], argv[3], argv[4], argv[5]); return 0; }
    printf("%s %s %s %s %s %d %d %d %ld %ld %ld\n", argv[1], argv[2], argv[3], argv[4], argv[5], o.rate, o.trn, o.data, o.bits, o.bad, o.bursts);
    return 0;
}
