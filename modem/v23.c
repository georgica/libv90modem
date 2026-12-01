/* See v23.h. The start (who raises a carrier first, held at mark before
 * it is believed) and the half-duplex turnaround (quiet waits, preamble,
 * hang, fade, clamp) are ported from BinModem (crates/datapump/src/v23.rs,
 * by ArcLamp, with the author's permission) into fixed point. */
#include "v23.h"
#include "sintab.h"
#include "v23_bpf.h"
#include "v23h_bpf.h"

#define MS(ms) ((int32_t)(ms) * (V23_FS / 1000))

/* the start (v23.h). Circuit 109 OFF to ON during call establishment is
 * 300 to 700 ms (Table 3/V.23): the far carrier at mark this long before
 * the listening end answers it */
#define V23_CARRIER_HELD_MS 450
/* the far end at mark this long more before data may flow */
#define V23_MARK_HELD_MS    200
/* the received line signal detector: on above -43 dBm, off below -48 dBm,
 * at least 2 dB of hysteresis (8.4); a peak amplitude of 110 is about -46
 * dBm0 (as V.21's, modem/ans_legacy.c), off 3 dB below that. Circuit 109
 * OFF to ON 10 to 20 ms, ON to OFF 5 to 15 ms outside call establishment
 * (Table 3/V.23) */
#define V23_CD_ON_AMP       110
#define V23_CD_OFF_AMP       78
#define V23_CD_ON_MS         10
#define V23_CD_OFF_MS        10
/* ... and a carrier comes up at mark (every one does: the start, a turn's
 * 30 ms preamble, of which the line delay and our filters leave some 15
 * ms): believed once it has held mark this long, which hiss
 * near the threshold does not (after BinModem) */
#define V23_CD_MARK_MS       10
/* asymmetric data mode: the far carrier gone this long ends the call */
#define V23_LOSS_MS         400
/* half duplex (BinModem's timings): the quiet before a turn, the calling
 * end and the answering end, which defers; circuit 105 to 106 with no
 * protection against line echoes, 20 to 40 ms (Table 3/V.23 a): mark
 * before the first bit; mark held after the last; the fade (V.23 has no
 * turn-off tone: the far receiver sees the level fall while its
 * discriminator still reads mark); and our receiver held at mark after our
 * carrier is gone. 8.5 i) makes that clamp optional and gives it 150 +/- 25
 * ms; a far end starts its turn 45 ms after ours at the earliest (15 ms of
 * quiet and 30 ms of mark), so it is held only long enough for our own
 * echo to die away */
#define V23_QUIET_CALLING_MS    15
#define V23_QUIET_ANSWERING_MS  60
#define V23_PREAMBLE_MS         30
#define V23_HANG_MS             20
#define V23_FADE_MS             20
#define V23_CLAMP_MS            30
#if V23_BPF_N != V23H_BPF_N
#error "the two V.23 receive band-passes share one loop"
#endif

/* ---- the correlator: modem/v21.c's, one bit long, products scaled one
 * bit further down (a 107-sample window of full-scale products fits 32
 * bits, the sum of the four squares 64) ---- */
static uint32_t phase_inc(int f) { return (uint32_t)(((uint64_t)(uint32_t)f << 32) / V23_FS); }
static int32_t tab_sin(uint32_t ph) { return sintab[(ph >> 22) & SIN_MASK]; }
static int32_t tab_cos(uint32_t ph) { return sintab[((ph >> 22) + SIN_N / 4) & SIN_MASK]; }

void v23dem_init(v23dem_t *d, int f_mark, int f_space, int baud)
{
    int i;
    d->pmark = d->pspace = 0;
    d->dmark = phase_inc(f_mark);
    d->dspace = phase_inc(f_space);
    /* a fifth longer than a bit (1200 baud: 8 samples, 600: 16; 75: the
     * most there is, 107, one bit): at 1200 baud the space tone sits
     * nearer the mark correlator's null, and fewer chars are lost to noise
     * (measured: about 3 dB less noise needed than with one bit) */
    d->win = (V23_FS * 6 / 5 + baud / 2) / baud;
    if (d->win > V23_MAXWIN) d->win = V23_MAXWIN;
    for (i = 0; i < V23_MAXWIN; i++) d->mi[i] = d->mq[i] = d->si[i] = d->sq[i] = 0;
    d->smi = d->smq = d->ssi = d->ssq = 0;
    d->wpos = 0;
    d->energy = 0;
}

int v23dem_tick(v23dem_t *d, int16_t xin)
{
    int32_t x = xin, w = d->wpos;
    int32_t pmi = (x * tab_cos(d->pmark)) >> 7, pmq = (x * tab_sin(d->pmark)) >> 7;
    int32_t psi = (x * tab_cos(d->pspace)) >> 7, psq = (x * tab_sin(d->pspace)) >> 7;
    int64_t mp, sp;
    d->smi += pmi - d->mi[w]; d->mi[w] = pmi;
    d->smq += pmq - d->mq[w]; d->mq[w] = pmq;
    d->ssi += psi - d->si[w]; d->si[w] = psi;
    d->ssq += psq - d->sq[w]; d->sq[w] = psq;
    if (++d->wpos >= d->win) d->wpos = 0;
    d->pmark += d->dmark; d->pspace += d->dspace;
    mp = (int64_t)d->smi * d->smi + (int64_t)d->smq * d->smq;
    sp = (int64_t)d->ssi * d->ssi + (int64_t)d->ssq * d->ssq;
    d->energy = mp + sp;
    return mp > sp;
}

int64_t v23dem_energy_of(const v23dem_t *d, int amp)
{
    /* the window's sum of amp * cos^2, scaled as the tick: win * amp * 32767 / 2 / 128 */
    int64_t s = ((int64_t)d->win * amp * 32767) >> 8;
    return s * s;
}

/* ---- one end ---- */
static int receives_fwd(const v23_t *v) { return v->cfg.plan != V23_SEND_FWD; }

void v23_init(v23_t *v, const v23_cfg *cfg)
{
    int i, fb, sends_fwd;
    v->cfg = *cfg;
    fb = cfg->mode1 ? 600 : 1200;
    sends_fwd = cfg->plan != V23_SEND_BWD;
    if (sends_fwd) v21mod_init(&v->mod, V23H_MARK, cfg->mode1 ? V23H1_SPACE : V23H_SPACE, V23_FS, fb, (int16_t)cfg->amp);
    else v21mod_init(&v->mod, V23L_MARK, V23L_SPACE, V23_FS, 75, (int16_t)cfg->amp);
    if (receives_fwd(v)) {
        v23dem_init(&v->dem, V23H_MARK, cfg->mode1 ? V23H1_SPACE : V23H_SPACE, fb);
        arx_init(&v->uart, V23_FS, fb);
        v->taps = v23h_bpf;
    } else {
        v23dem_init(&v->dem, V23L_MARK, V23L_SPACE, 75);
        arx_init(&v->uart, V23_FS, 75);
        v->taps = v23_bpf;
    }
    for (i = 0; i < 128; i++) v->bpf[i] = 0;
    v->bpos = 0;
    v->th_on = v23dem_energy_of(&v->dem, V23_CD_ON_AMP);
    v->th_off = v23dem_energy_of(&v->dem, V23_CD_OFF_AMP);
    v->cd_on = v->cd_off = 0; v->carrier = 0; v->mark_run = 0; v->lv = 7;
    v->held = 0; v->t = 0; v->end = V23_END_NONE;
    v->fbit = 1; v->rts = 0;
    v->turn = V23T_QUIET; v->turn_t = 0; v->quiet = 0; v->since_own = MS(V23_CLAMP_MS);
    v->tx_bps = sends_fwd ? fb : 75;
    v->rx_bps = receives_fwd(v) ? fb : 75;
    v->connected = 0;
    if (cfg->plan == V23_HALF) { v->state = V23S_DATA; v->connected = 1; }
    else v->state = cfg->start == V23_START_LISTEN ? V23S_LISTEN : V23S_MARK;
}

void v23_rts(v23_t *v, int on) { v->rts = on != 0; }

int v23_turn(const v23_t *v)
{
    if (v->turn != V23T_QUIET) return 1;
    return v->carrier && v->since_own >= MS(V23_CLAMP_MS) ? 2 : 0;
}

/* the receive band-pass: keeps our own channel's echo out (asymmetric),
 * and the band outside the channel received */
static int16_t bandpass(v23_t *v, int16_t x)
{
    int32_t acc = 0;
    int k;
    v->bpf[v->bpos] = x;
    for (k = 0; k < V23_BPF_N; k++) acc += (int32_t)v->bpf[(v->bpos - k) & 127] * v->taps[k] >> 4;
    v->bpos = (v->bpos + 1) & 127;
    acc >>= 11;
    return (int16_t)(acc > 32767 ? 32767 : acc < -32768 ? -32768 : acc);
}

static void enter(v23_t *v, int state) { v->state = state; v->t = 0; v->held = 0; }

/* the start, the far carrier held at mark (V23S_LISTEN, V23S_MARK) */
static void start_tick(v23_t *v, int level)
{
    /* at mark it counts; at space (the answer tone, 2100 Hz, is mode 2's
     * space) it counts down eight times as fast; gone, from nothing */
    if (!v->carrier) v->held = 0;
    else if (level) { if (v->held < MS(60000)) v->held++; }
    else v->held = v->held > 8 ? v->held - 8 : 0;
    if (v->state == V23S_LISTEN && v->held >= MS(V23_CARRIER_HELD_MS)) { enter(v, V23S_MARK); return; }
    if (v->state == V23S_MARK && v->held >= MS(V23_MARK_HELD_MS)) {
        enter(v, V23S_DATA);
        v->connected = 1;
        arx_init(&v->uart, V23_FS, v->rx_bps);
        return;
    }
}

/* half duplex: our turn (v23.h) */
static void turn_tick(v23_t *v)
{
    int32_t wait = v->cfg.answering ? MS(V23_QUIET_ANSWERING_MS) : MS(V23_QUIET_CALLING_MS);
    if (v->turn_t < MS(60000)) v->turn_t++;
    switch (v->turn) {
    case V23T_QUIET:
        if (v->since_own < MS(60000)) v->since_own++;
        /* counted only while there is something to send */
        v->quiet = v->carrier || !v->rts ? 0 : v->quiet + 1;
        if (v->rts && v->quiet >= wait) { v->turn = V23T_PREAMBLE; v->turn_t = 0; }
        break;
    case V23T_PREAMBLE:
        if (v->turn_t >= MS(V23_PREAMBLE_MS)) {
            v->turn_t = 0;
            if (v->rts) {
                /* the first bit starts on this sample */
                v->turn = V23T_SEND; v->mod.baud_acc = 0;
                v->fbit = v->cfg.getbit(v->cfg.user) & 1;
            } else v->turn = V23T_HANG;
        }
        break;
    case V23T_HANG:
        if (v->turn_t >= MS(V23_HANG_MS)) { v->turn = V23T_FADE; v->turn_t = 0; }
        break;
    case V23T_FADE:
        if (v->turn_t >= MS(V23_FADE_MS)) { v->turn = V23T_QUIET; v->turn_t = 0; v->quiet = 0; v->since_own = 0; }
        break;
    default:            /* V23T_SEND: bit by bit, in v23_tick */
        break;
    }
}

int16_t v23_tick(v23_t *v, int16_t rx)
{
    int level, c, i, done, live;
    int16_t out = 0;
    int64_t e;

    if (v->t < MS(60000)) v->t++;
    if (v->state == V23S_FAILED) return 0;

    /* the receiver and its carrier detector; the level a median of three
     * (a lone sample of the wrong level in noise is no start bit) */
    level = v23dem_tick(&v->dem, bandpass(v, rx));
    v->lv = (v->lv << 1 | level) & 7;
    level = (v->lv & 1) + ((v->lv >> 1) & 1) + ((v->lv >> 2) & 1) >= 2;
    e = v->dem.energy;
    if (e >= v->th_on) { if (v->cd_on < MS(60000)) v->cd_on++; v->cd_off = 0; }
    else if (e < v->th_off) { if (v->cd_off < MS(60000)) v->cd_off++; v->cd_on = 0; }
    if (v->cd_off == 0 && level) { if (v->mark_run < MS(60000)) v->mark_run++; } else v->mark_run = 0;
    if (!v->carrier && v->cd_on >= MS(V23_CD_ON_MS) && v->mark_run >= MS(V23_CD_MARK_MS)) v->carrier = 1;
    else if (v->carrier && v->cd_off >= MS(V23_CD_OFF_MS)) v->carrier = 0;

    if (v->state != V23S_DATA) {
        start_tick(v, level);
        if (v->state != V23S_DATA && v->t > v->cfg.wait) {
            v->end = V23_END_NO_CARRIER; v->state = V23S_FAILED;
            return 0;
        }
        if (v->state == V23S_MARK || v->state == V23S_DATA) out = v21mod_tick(&v->mod, 1, &done);
        return out;
    }

    if (v->cfg.plan == V23_HALF) {
        turn_tick(v);
        live = v->turn == V23T_QUIET && v->since_own >= MS(V23_CLAMP_MS);
    } else {
        live = 1;
        if (v->cd_off > MS(V23_LOSS_MS)) {
            v->end = V23_END_LOST; v->state = V23S_FAILED; v->connected = 0;
            return 0;
        }
    }

    /* received characters, handed on as start-stop bits; held at mark
     * under the squelch (and the fading far carrier's last samples) and
     * while clamped */
    c = arx_tick(&v->uart, live && v->carrier && e >= v->th_off ? level : 1);
    if (c >= 0) {
        v->cfg.putbit(v->cfg.user, 0);
        for (i = 0; i < 8; i++) v->cfg.putbit(v->cfg.user, (c >> i) & 1);
        v->cfg.putbit(v->cfg.user, 1);
    }

    if (v->cfg.plan != V23_HALF) {
        out = v21mod_tick(&v->mod, v->fbit, &done);
        if (done) v->fbit = v->cfg.getbit(v->cfg.user) & 1;
        return out;
    }
    switch (v->turn) {
    case V23T_QUIET:
        return 0;
    case V23T_SEND:
        out = v21mod_tick(&v->mod, v->fbit, &done);
        if (done) {
            if (v->rts) v->fbit = v->cfg.getbit(v->cfg.user) & 1;
            else { v->turn = V23T_HANG; v->turn_t = 0; v->fbit = 1; }
        }
        return out;
    case V23T_FADE:
        out = v21mod_tick(&v->mod, 1, &done);
        return (int16_t)((int32_t)out * (MS(V23_FADE_MS) - v->turn_t) / MS(V23_FADE_MS));
    default:            /* the preamble, the hang: mark */
        return v21mod_tick(&v->mod, 1, &done);
    }
}
