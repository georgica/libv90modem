/* V.32bis rate renegotiation (8), either mode, either role, and data mode's
 * decisions (the policy hook of v32.h).
 *
 *   initiating (8.1)   preamble 56 + 8 T, R4 ......... (R5 read, R4 >= 64 T) E, B1 24 T, data
 *   responding (8.2)   (preamble heard, R4 read) preamble 56 + 8 T, R5 64 T, E, B1 24 T, data
 *
 * The preamble is AA then CC from the calling modem, AC then CA from the
 * answering one; the far one is found by its phase reversal (the answering
 * receiver's 1800 Hz detector, the calling receiver's AC detector, v32_rx.c),
 * which a retrain's AA or AC does not have before 128 T. Each end clamps 104
 * from the far preamble until 24 T after the far E, and sends data again 24 T
 * after its own E. Both ends beginning at once (8.1's parenthesis) is the
 * same exchange with two R4s: each reads the other's as its R5.
 *
 * Every decision to begin one (or to retrain, or give up) is the policy's,
 * asked every 10 ms of data mode (v32rn_watch); the far end's requests are
 * followed whatever it says.
 */
#include <stddef.h>
#include "v32_priv.h"

/* ---------------- helpers ---------------- */

static int far_pre(const v32_t *m) { return m->call ? m->rx.ac_rev != 0 : m->rx.rev_count != 0; }
static void far_pre_clear(v32_t *m) { if (m->call) m->rx.ac_rev = 0; else m->rx.rev_count = 0; }
/* 7.1 / 7.2: the far end's AC or AA for more than 128 T asks for a retrain */
static int far_retrain(const v32_t *m) { return (m->call ? m->rx.ac_pure : m->rx.pure_run) > 2 * 128 + 16; }

/* round trip, samples, as the start-up measured it (less the far end's 64 T) */
static uint32_t rtd(const v32_t *m)
{
    int32_t t = (m->call ? m->nt : m->mt) - SYM2SAMP(64);
    return t > 0 ? (uint32_t)t : 0;
}

/* the receiver, trained, reads rate signals again from the next symbol */
static void rate_search(v32rx_t *r)
{
    v32rx_set_mode(r, V32_RX_DD4);
    r->frame_bit = -1; r->nbits = 0; r->bits = 0;
    r->rate_word = 0; r->rate_seen = 0; r->e_word = 0;
}

static int top_rate(unsigned rates)
{
    int k, top = -1;
    for (k = 0; k < V32_NRATES; k++) if (rates & (1u << k)) top = k;
    return top;
}

/* the highest rate of `have` whose threshold (v32_rate_mse) an error of mse
 * meets with 3 dB times `room` to spare; the lowest of have when none does
 * (-1: have is empty) */
static int fit_rate(unsigned have, int32_t mse, int room)
{
    int k, top = -1, low = -1;
    for (k = 0; k < V32_NRATES; k++)
        if (have & (1u << k)) {
            if (low < 0) low = k;
            if (((int64_t)mse << room) <= v32_rate_mse[k]) top = k;
        }
    return top >= 0 ? top : low;
}

/* R5 (8.2): the rates of `have` up to the one an error of mse allows (the
 * lowest at least) */
static unsigned rates_up_to(unsigned have, int32_t mse)
{
    int top = fit_rate(have, mse, 0);
    return top < 0 ? 0 : have & ((2u << top) - 1);
}

/* 10 log10(a / b), a >= b > 0, in tenths of a dB, 0 .. 600 */
static int32_t db10_fine(int64_t a, int64_t b)
{
    int32_t d = 0;
    while (b * 10 <= a && d < 600) { b *= 10; d += 100; }
    while (b * 161 / 128 <= a && d < 600) { b = b * 161 / 128; d += 10; }     /* 1 dB */
    while (b * 16765 / 16384 <= a && d < 600) { b = b * 16765 / 16384; d++; } /* 0.1 dB */
    return d;
}

/* 0.1 dB from mse up to the threshold thr: below 0 (by 0.1 dB at least) when over it */
static int32_t margin_db10(int32_t mse, int32_t thr)
{
    int32_t d;
    if (mse < 1) mse = 1;
    if (mse <= thr) return db10_fine(thr, mse);
    d = db10_fine(mse, thr);
    return d > 0 ? -d : -1;
}

/* what the policy may ask for: our rates; calling, within the answerer's R1
 * (its rates as enabled); with a V.32 peer 4800 alone. The rate in use always */
static unsigned avail(const v32_t *m)
{
    unsigned a = m->cfg.rates;
    if (m->call && m->r1_word) a &= v32_word_rates(m->r1_word);
    if (m->v32_only) a &= V32_R4800;
    return a | (m->rate >= 0 ? 1u << m->rate : 0u);
}

/* our preamble (8): AA / AC for 56 T, then CC / CA */
static void preamble(v32_t *m)
{
    v32_go(m, V32S_RN_PRE1);
    v32tx_set_mode(&m->tx, m->call ? V32_TX_AA : V32_TX_AC);
}

static void e_begin(v32_t *m)
{
    v32_go(m, V32S_RN_E);
    m->tx.rword = (uint16_t)(v32_rate_word(m->rn_rate >= 0 ? 1u << m->rn_rate : 0) | V32_RW_E);
}

/* both rate signals known: the highest rate common to them (-1: none, or one
 * of them calling for a cleardown: 8 Note 2) */
static void common_rate(v32_t *m)
{
    m->rn_rate = top_rate(v32_word_rates(m->r4_word) & v32_word_rates(m->r5_word));
}

/* 8.1: ours, R4 up to `rate` */
static int begin(v32_t *m, int rate, int why)
{
    unsigned r4;
    if (m->state != V32S_DATA || !m->connected || m->retraining || m->rn || m->v32_only || rate < 0) return -1;
    if (rate >= V32_NRATES) rate = V32_NRATES - 1;
    r4 = m->cfg.rates & ((2u << rate) - 1);
    if (!r4) return -1;
    m->rn = 1; m->rn_init = 1; m->rn_why = why; m->rn_heard = 0;
    m->rn_from = m->rate; m->rn_t0 = m->nsamp;
    m->reneg_ours++;
    m->rx_e_seen = 0;
    m->r4_word = v32_rate_word(r4); m->r5_word = 0; m->rn_rate = -1;
    m->tx_ready = 0;                                    /* 106 OFF; 104 stays until the far preamble */
    far_pre_clear(m);
    preamble(m);
    return 0;
}

/* ---------------- the modem's side ---------------- */

void v32rn_init(v32_t *m)
{
    m->rn = 0; m->rn_init = 0; m->rn_why = V32_WHY_FAR; m->rn_heard = 0; m->rn_from = -1; m->rn_t0 = 0;
    m->renegotiations = 0; m->reneg_ours = 0; m->reneg_deaf = 0;
    m->r4_word = m->r5_word = 0; m->rn_rate = -1; m->mse_data = 0;
    m->policy = NULL; m->policy_ctx = NULL;
    v32pol_init(&m->pol);
    m->pol_div = (int)MS(10); m->data_ms = 0; m->mse_avg = 0;
    m->pol_ev = V32_PEV_NONE; m->pol_ev_from = -1; m->pol_ev_far = 0;
}

int v32_renegotiate(v32_t *m, int rate) { return begin(m, rate, V32_WHY_OURS); }

void v32_set_policy(v32_t *m, v32_policy_fn fn, void *ctx)
{
    m->policy = fn; m->policy_ctx = fn ? ctx : NULL;
}

int v32rn_heard(v32_t *m)
{
    if (!far_pre(m)) return 0;
    /* 8.2: clamp 104, read R4 */
    m->rn = 1; m->rn_init = 0; m->rn_why = V32_WHY_FAR; m->rn_heard = 1;
    m->rn_from = m->rate; m->rn_t0 = m->nsamp;
    m->renegotiations++; m->reneg_deaf = 0;           /* (it renegotiates: ours may be answered after all) */
    m->rx_ready = 0; m->rx_e_seen = 0;
    m->r4_word = m->r5_word = 0; m->rn_rate = -1;
    rate_search(&m->rx);
    v32_go(m, V32S_RN_HEARD);
    return 1;
}

void v32rn_watch(v32_t *m)
{
    v32rx_t *r = &m->rx;
    v32_meas x;
    v32_act a;
    /* the error before a far preamble began (R5 is made of it) */
    if ((m->call ? r->ac_run : r->tone_run) == 0) m->mse_data = r->mse;
    if (--m->pol_div > 0) return;
    m->pol_div = (int)MS(10);
    m->data_ms += 10;
    if (m->mse_avg == 0) m->mse_avg = r->mse > 0 ? r->mse : 1;
    else m->mse_avg += (r->mse - m->mse_avg) >> 4;
    if (m->cfg.no_auto_retrain) { m->pol_ev = V32_PEV_NONE; return; }
    x.ms = m->data_ms;
    x.rate = m->rate;
    x.rates = avail(m);
    x.mse = r->mse;
    x.mse_avg = m->mse_avg;
    x.margin_db10 = margin_db10(r->mse, v32_retrain_mse[m->rate]);
    x.fit = fit_rate(x.rates, m->mse_avg, 0);
    x.fit3 = fit_rate(x.rates, m->mse_avg, 1);
    x.can_reneg = !m->v32_only && !m->reneg_deaf;
    x.ev = m->pol_ev; x.ev_from = m->pol_ev_from; x.ev_far = m->pol_ev_far;
    m->pol_ev = V32_PEV_NONE;
    a = m->policy ? m->policy(m->policy_ctx, &x) : v32_policy_default(&m->pol, &x);
    switch (a.op) {
    case V32_ACT_RENEG:
        begin(m, a.rate, a.why == V32_WHY_RX_ERRORS ? V32_WHY_RX_ERRORS : V32_WHY_OURS);
        break;
    case V32_ACT_RETRAIN:
        v32_restart(m, a.why == V32_WHY_RX_ERRORS ? V32_WHY_RX_ERRORS : V32_WHY_OURS);
        break;
    case V32_ACT_GIVE_UP:
        v32_fail(m, V32_ERR_CARRIER);
        break;
    default:
        break;
    }
}

void v32rn_tx(v32_t *m)
{
    v32tx_t *t = &m->tx;
    switch (m->state) {
    case V32S_RN_PRE1:
        if (m->seg >= 56) { v32_go(m, V32S_RN_PRE2); v32tx_set_mode(t, m->call ? V32_TX_CC : V32_TX_CA); }
        break;
    case V32S_RN_PRE2:
        if (m->seg >= 8) {
            /* 8: the rate signal with the scrambler from zero, the
             * differential encoder from the preamble's last symbol */
            v32_go(m, m->rn_init ? V32S_RN_R4 : V32S_RN_R5);
            t->scr.reg = 0;
            t->rword = m->rn_init ? m->r4_word : m->r5_word;
            v32tx_set_mode(t, V32_TX_RATE);
        }
        break;
    case V32S_RN_R4:
        /* 8.1: once R5 is read and R4 has gone on 64 T, complete the
         * current sequence, then E naming the highest rate common to both */
        if (m->r5_word && m->seg >= 64 && t->rbit == 0) e_begin(m);
        break;
    case V32S_RN_R5:
        /* 8.2: R5 for 64 T, then E */
        if (m->seg >= 64 && t->rbit == 0) e_begin(m);
        break;
    case V32S_RN_E:
        if (m->rn_rate < 0) {
            /* Note 2 of 8: nothing in common, E repeated for 64 T or more, then a cleardown */
            if (m->seg >= 64 && t->rbit == 0) v32_fail(m, V32_ERR_NO_RATE);
        } else if (m->seg >= 8) {
            /* ones at the new rate for 24 T, the encoder's delay elements from zero */
            v32_go(m, V32S_RN_B1);
            m->rate = m->rn_rate;
            t->rate = m->rate;
            v32tx_set_mode(t, V32_TX_ONES);
        }
        break;
    case V32S_RN_B1:
        if (m->seg >= 24) {
            v32_go(m, V32S_DATA);
            v32tx_set_mode(t, V32_TX_DATA);
            m->tx_ready = 1;
        }
        break;
    default:
        break;
    }
}

void v32rn_rx(v32_t *m)
{
    v32rx_t *r = &m->rx;
    uint32_t t = m->nsamp - m->rn_t0;
    if (far_retrain(m)) { v32_restart(m, V32_WHY_FAR); return; }
    if (t > T_RN + rtd(m)) { v32_restart(m, V32_WHY_OURS); return; }
    switch (m->state) {
    case V32S_RN_HEARD:
        if (r->mode == V32_RX_DD4 && r->rate_seen >= 2) {
            /* R4: 106 OFF, our preamble, then R5: the rate our receiver
             * wants (by its error in data mode) and those below it that we
             * have, whatever R4 says */
            m->r4_word = r->rate_word;
            m->r5_word = v32_rate_word(rates_up_to(m->cfg.rates, m->mse_data));
            common_rate(m);
            m->tx_ready = 0;
            preamble(m);
        }
        break;
    case V32S_RN_PRE1: case V32S_RN_PRE2: case V32S_RN_R4:
        if (!m->rn_init) break;
        if (!m->rn_heard) {
            /* 8.1: the far preamble: clamp 104, read R5 (or, both ends
             * having begun, the far end's R4) */
            if (far_pre(m)) { m->rn_heard = 1; m->rx_ready = 0; rate_search(r); }
            else if (t > T_RN_ANS + rtd(m)) {
                /* unanswered (8 Note 3): a retrain, and no more of ours */
                m->reneg_deaf = 1;
                v32_restart(m, V32_WHY_OURS);
            }
        } else if (!m->r5_word && r->mode == V32_RX_DD4 && r->rate_seen >= 2) {
            m->r5_word = r->rate_word;
            common_rate(m);
        }
        break;
    default:
        break;
    }
}

void v32rn_tail(v32_t *m)
{
    v32rx_t *r = &m->rx;
    if (m->rn && m->rn_heard && r->e_word && !m->rx_e_seen && m->state != V32S_FAILED) {
        /* 8.1, 8.2: the far E: data at its rate, 104 unclamped after 24 T */
        m->rx_e_seen = 1;
        if (r->mode == V32_RX_DATA) r->clamp = 24;
        else if (m->state == V32S_DATA) v32_fail(m, V32_ERR_NO_RATE);    /* E naming no rate, ours sent */
    }
    if (!m->rx_ready && r->mode == V32_RX_DATA && r->clamp == 0) m->rx_ready = 1;
    if (m->tx_ready && m->rx_ready && m->state == V32S_DATA && (!m->connected || m->retraining || m->rn)) {
        if (m->rn || m->retraining) {
            m->pol_ev = m->rn ? V32_PEV_RENEG : V32_PEV_RETRAIN;
            m->pol_ev_from = m->rn_from; m->pol_ev_far = m->rn ? !m->rn_init : m->rt_why == V32_WHY_FAR;
        }
        m->connected = 1; m->retraining = 0; m->rn = 0;
        m->bitrate = V32_BITRATE(m->rate);
        m->pw_data = r->pw_raw;
        m->mse_avg = 0;
        far_pre_clear(m);
    }
}

/* ---------------- the default policy ---------------- */

void v32pol_init(v32pol_t *p)
{
    p->bad = 0; p->up_run = 0; p->good = 0; p->auto_rt = 0;
    p->hold_ms = V32POL_HOLD0_MS; p->hold_until = V32POL_HOLD0_MS;
    p->raised_at = 0; p->asked = -1;
}

/* no raise for the hold-off from now */
static void hold(v32pol_t *p, uint32_t ms)
{
    if ((int32_t)(ms + p->hold_ms - p->hold_until) > 0) p->hold_until = ms + p->hold_ms;
}

/* a raise of ours that did not hold: the hold-off doubles */
static void raise_failed(v32pol_t *p, uint32_t ms)
{
    p->hold_ms = p->hold_ms * 2 > V32POL_HOLD_MAX_MS ? V32POL_HOLD_MAX_MS : p->hold_ms * 2;
    p->hold_until = ms + p->hold_ms;
    p->raised_at = 0;
}

v32_act v32_policy_default(void *ctx, const v32_meas *x)
{
    v32pol_t *p = ctx;
    v32_act a;
    int k;
    a.op = V32_ACT_NONE; a.rate = -1; a.why = V32_WHY_OURS;
    if (x->ev != V32_PEV_NONE) {
        p->bad = 0; p->up_run = 0;
        if (p->asked >= 0 && x->ev == V32_PEV_RENEG && !x->ev_far) {
            /* our raise: refused by the far R5 (8 Note 1) is a failed one */
            if (x->rate <= x->ev_from) raise_failed(p, x->ms);
            else { p->raised_at = x->ms ? x->ms : 1; p->hold_until = x->ms + p->hold_ms; }
        } else if (x->ev == V32_PEV_RETRAIN || x->rate < x->ev_from) {
            /* a drop, or a retrain (either end's): no raise for a while */
            p->raised_at = 0;
            hold(p, x->ms);
        }
        p->asked = -1;
    }
    /* a raise that has held: the hold-off halves */
    if (p->raised_at && x->ms - p->raised_at >= V32POL_JUDGE_MS) {
        p->raised_at = 0;
        p->hold_ms = p->hold_ms / 2 < V32POL_HOLD0_MS ? V32POL_HOLD0_MS : p->hold_ms / 2;
    }
    /* reception too poor for the rate (leaky, as long as it lasts) */
    if (x->margin_db10 < 0) p->bad++;
    else {
        if (p->bad > 0) p->bad--;
        if (p->auto_rt > 0 && ++p->good > V32POL_FORGIVE) { p->auto_rt--; p->good = 0; }
    }
    if (p->bad > V32POL_BAD_TICKS) {
        p->bad = 0; p->up_run = 0;
        if (p->raised_at && x->ms - p->raised_at < V32POL_JUDGE_MS) raise_failed(p, x->ms);
        else hold(p, x->ms);
        /* down to what the line carries now, one rate at least */
        k = x->fit;
        if (k >= x->rate) for (k = x->rate - 1; k >= 0 && !(x->rates & (1u << k)); k--) ;
        if (x->can_reneg && k >= 0) { a.op = V32_ACT_RENEG; a.rate = k; a.why = V32_WHY_RX_ERRORS; return a; }
        /* no lower rate, or the far end does not renegotiate: retrain (7) */
        if (p->auto_rt >= V32POL_RT_MAX) { a.op = V32_ACT_GIVE_UP; return a; }
        p->auto_rt++; p->good = 0;
        a.op = V32_ACT_RETRAIN; a.why = V32_WHY_RX_ERRORS;
        return a;
    }
    /* room for a higher rate, 3 dB to spare, for 10 s, past the hold-off */
    if (x->can_reneg && x->fit3 > x->rate && (int32_t)(x->ms - p->hold_until) >= 0) {
        if (++p->up_run >= V32POL_UP_TICKS) {
            p->up_run = 0;
            p->asked = x->fit3;
            a.op = V32_ACT_RENEG; a.rate = x->fit3;
            return a;
        }
    } else p->up_run = 0;
    return a;
}
