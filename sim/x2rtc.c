/* Test peer: an x2 client's side of a retrain's Phase 2. See x2rtc.h.
 * Written from spec X1 and V.90 9.2.2.1; no code of anyone's. */
#include <string.h>
#include "x2rtc.h"
#include "../modem/p2ans.h"

#define MS(ms) ((int32_t)(ms) * 8)
#define L1_ON   ((int64_t)40 * 300 * 300)   /* a 40-sample block louder than RMS 300: L1 */

void x2rtc_init(x2rtc_t *c, const x2rtc_cfg *cfg)
{
    memset(c, 0, sizeof *c);
    c->cfg = *cfg;
    if (!c->cfg.marker) c->cfg.marker = 0x69;
    if (!c->cfg.gap_ms) c->cfg.gap_ms = 75;
    c->rev1_at = c->rev2_at = c->l1_on = c->l1_off = -1;
    dpsktx_init(&c->tx, DPSK_FC_A, cfg->level, 1);
    dpskrx_init(&c->rx, DPSK_FC_B);
    c->nbits = p2ans_x2_info_frame((uint8_t)c->cfg.marker, c->bits);
    if (cfg->answering) { dpsktx_on(&c->tx); c->ta_at = 0; c->state = X2RTC_TONEA; }
    else c->state = X2RTC_SIL;
}

int16_t x2rtc_tick(x2rtc_t *c, int16_t rx)
{
    int ev = dpskrx_tick(&c->rx, rx);
    c->t++;
    switch (c->state) {
    case X2RTC_SIL:
        if (c->t >= MS(70)) { dpsktx_on(&c->tx); c->ta_at = c->t; c->state = X2RTC_TONEA; }
        break;
    case X2RTC_TONEA:
        /* Tone B steady 50 ms, our Tone A 50 ms (V.90 9.2.2.1.3) */
        if (!c->cfg.no_rev && c->rx.carrier && c->rx.steady >= MS(50) && c->t - c->ta_at >= MS(50)) {
            dpsktx_reverse(&c->tx); c->rev1_at = c->t;
            dpskrx_init(&c->rx, DPSK_FC_B);         /* (its reversal only from here) */
            c->state = X2RTC_WAIT_REV;
        }
        break;
    case X2RTC_WAIT_REV:
        if (ev & DPSK_EV_REVERSAL) {
            /* ours on the line 40 ms after its at our port (9.2.2.1.5) */
            c->at = c->t - DPSK_RX_REV_DELAY + MS(40) - DPSK_TX_DELAY;
            if (c->at <= c->t) c->at = c->t + 1;
            c->state = X2RTC_REV2;
        }
        break;
    case X2RTC_REV2:
        if (c->t >= c->at) { dpsktx_reverse(&c->tx); c->rev2_at = c->t; c->state = X2RTC_TAIL; }
        break;
    case X2RTC_TAIL:
        if (c->t >= c->rev2_at + MS(10)) { dpsktx_off(&c->tx); c->state = X2RTC_WAIT_L1; }
        break;
    case X2RTC_WAIT_L1:
    case X2RTC_L1:
        /* the server's L1, by its power in 5 ms blocks */
        c->pw += (int64_t)rx * rx;
        if (++c->pn == 40) {
            int on = c->pw > L1_ON;
            c->pw = 0; c->pn = 0;
            if (c->state == X2RTC_WAIT_L1) {
                if (on && ++c->loud >= 4) { c->l1_on = c->t - 160; c->state = X2RTC_L1; }
                else if (!on) c->loud = 0;
            } else if (!on) {
                c->l1_off = c->t - 40; c->at = c->l1_off + MS(c->cfg.gap_ms); c->state = X2RTC_GAP;
            }
        }
        break;
    case X2RTC_GAP:
        if (c->t >= c->at) { dpsktx_send(&c->tx, c->bits, c->nbits); c->at = -1; c->state = X2RTC_MARK; }
        break;
    case X2RTC_MARK:
        if (c->at < 0 && !dpsktx_busy(&c->tx)) c->at = c->t + 60;     /* the last bit out */
        if (c->at >= 0 && c->t >= c->at) { dpsktx_off(&c->tx); c->state = X2RTC_DONE; }
        break;
    default:
        break;
    }
    return dpsktx_tick(&c->tx);
}
