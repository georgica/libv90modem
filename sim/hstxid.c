/* A Courier calling for HST through a V.42 XID (see hstxid.h). */
#include <string.h>
#include "hstxid.h"

void hstxid_defaults(hstxid_cfg *c)
{
    memset(c, 0, sizeof *c);
    hx_v42_defaults(&c->v42);
    hstcall_defaults(&c->hc);
    c->hc.xid_start = 1;
    c->hc.ln_nsa_fixed = 1;
    c->hc.bpre_syms = 17;
    c->hc.courier_train = 1;
    c->hc.rates = 0xFC;
    c->hc.flags = 0x07;
    c->hc.force_kind = 0x30; c->hc.force_rate_code = 5; c->hc.force_rate_at_ms = 4300;
    c->hc.force_more[0].kind = 0x30; c->hc.force_more[0].code = 6; c->hc.force_more[0].at_ms = 6230;
    c->hc.force_more[1].kind = 0x30; c->hc.force_more[1].code = 7; c->hc.force_more[1].at_ms = 8150;
    c->hc.idle_la_ms = 1850;
}

static int v42_get(void *u) { return hx_v42_tx_bit((hx_v42_t *)u); }
static void v42_put(void *u, int b) { hx_v42_rx_bit((hx_v42_t *)u, b); }

void hstxid_init(hstxid_t *x, const hstxid_cfg *c)
{
    hx_v42_cfg v;
    x->cfg = *c;
    x->phase = HXP_V22;
    x->n = 0;
    x->off_at = -1;
    v = c->v42;
    if (c->v22_1200 && v.bps == 0) v.bps = 1200;
    hx_v42_init(&x->v42, &v);
    callpeer_init(&x->cp, !c->no_v8, V8_MOD_V22, !c->v22_1200, c->level > 0 ? c->level : 3000);
    callpeer_set_pump(&x->cp, v42_get, v42_put, &x->v42);
}

int16_t hstxid_tick(hstxid_t *x, int16_t rx)
{
    int16_t tx = 0;
    x->n++;
    switch (x->phase) {
    case HXP_V22:
    case HXP_LAPM:
        tx = callpeer_tick(&x->cp, rx);
        /* v42xid's clock (its bounds) from the V.22bis connection on */
        if (x->n % 8 == 0 && x->cp.connected) hx_v42_tick(&x->v42, 1);
        switch (hx_v42_state(&x->v42)) {
        case HX_OFF: {
            /* its carrier stops: silent, then HST from this sample */
            hstcall_cfg h = x->cfg.hc;
            h.xid_start = 1;
            h.xid_gap_ms = x->cfg.no_back ? (1 << 30) : x->cfg.gap_ms == 0 ? 969 : x->cfg.gap_ms < 0 ? -1 : x->cfg.gap_ms;
            hstcall_init(&x->hc, &h);
            x->off_at = x->n;
            x->phase = HXP_GAP;
            return 0;
        }
        case HX_LAPM_UP: x->phase = HXP_LAPM; break;
        case HX_FAILED: x->phase = HXP_FAILED; break;
        default: break;
        }
        if (x->cp.phase == CP_FAILED) x->phase = HXP_FAILED;
        return tx;
    case HXP_GAP:
    case HXP_HST:
        tx = hstcall_tick(&x->hc, rx);
        if (x->phase == HXP_GAP && hstcall_state(&x->hc) != HC_XWAIT) x->phase = HXP_HST;
        return tx;
    default:
        return 0;
    }
}

size_t hstxid_write(hstxid_t *x, const uint8_t *d, size_t n)
{
    if (x->phase == HXP_LAPM) return hx_v42_write(&x->v42, d, n);
    if (x->phase == HXP_GAP || x->phase == HXP_HST) return hstcall_write(&x->hc, d, n);
    return 0;
}

size_t hstxid_read(hstxid_t *x, uint8_t *d, size_t max)
{
    if (x->phase == HXP_LAPM) return hx_v42_read(&x->v42, d, max);
    if (x->phase == HXP_GAP || x->phase == HXP_HST) return hstcall_read(&x->hc, d, max);
    return 0;
}

int hstxid_phase(const hstxid_t *x) { return x->phase; }
hstcall_t *hstxid_hst(hstxid_t *x) { return &x->hc; }
