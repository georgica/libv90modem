/* The Courier's V.42 stage before HST (see v42xid.h). */
#include <string.h>
#include "v42xid.h"

const uint8_t hx_xid_rec[HX_XID_LEN] = {
    0x03, 0xAF, 0x82,
    0x80, 0x00, 0x13, 0x03, 0x03, 0x8E, 0x89, 0x00, 0x05, 0x02, 0x07, 0xA0, 0x06, 0x02, 0x07, 0xA0,
    0x07, 0x01, 0x0F, 0x08, 0x01, 0x0F,
    0xF0, 0x00, 0x0F, 0x00, 0x03, 0x56, 0x34, 0x32, 0x01, 0x01, 0x03, 0x02, 0x02, 0x08, 0x00, 0x03, 0x01, 0x20,
    0xFF, 0xFF, 0x03, 0x48, 0x53, 0x54, 0xC0, 0x02, 0x07, 0xFC, 0xF1, 0x01, 0x06
};
#define REC_BASE 25            /* address, control, FI and the parameter group */
#define REC_COMP 18            /* the 0xF0 group */

/* x^16 + x^12 + x^5 + 1, bits least significant first (V.42 8.1.1.6) */
static uint16_t fcs16(const uint8_t *d, int n)
{
    uint16_t c = 0xFFFFu;
    int i, b;
    for (i = 0; i < n; i++)
        for (b = 0; b < 8; b++) {
            unsigned x = (c ^ (unsigned)(d[i] >> b)) & 1u;
            c = (uint16_t)(x ? (c >> 1) ^ 0x8408u : c >> 1);
        }
    return (uint16_t)~c;
}

void hx_v42_defaults(hx_v42_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->flags = 0x07; c->rates = 0xFC; c->f1 = 0x06;
}

int hx_v42_xid(const hx_v42_cfg *c, uint8_t *f)
{
    int n = REC_BASE;
    memcpy(f, hx_xid_rec, REC_BASE);
    if (!c->no_comp) { memcpy(f + n, hx_xid_rec + REC_BASE, REC_COMP); n += REC_COMP; }
    if (!c->no_set) {
        f[n++] = 0xFF;                                    /* GI user data: no length */
        f[n++] = 0xFF; f[n++] = 3; f[n++] = 'H'; f[n++] = 'S'; f[n++] = 'T';
        f[n++] = 0xC0; f[n++] = 2; f[n++] = c->flags; f[n++] = c->rates;
        if (!c->no_f1) { f[n++] = 0xF1; f[n++] = 1; f[n++] = c->f1; }
    }
    return n;
}

static long bits_of(const hx_v42_t *v, int ms) { return (long)ms * v->cfg.bps / 1000; }

static void enter(hx_v42_t *v, int st)
{
    v->state = st; v->t_state = v->ms;
    if (st == HX_SABME_SENT) v->sabme_due = 1;
}

void hx_v42_init(hx_v42_t *v, const hx_v42_cfg *c)
{
    memset(v, 0, sizeof *v);
    v->cfg = *c;
    if (v->cfg.bps <= 0) v->cfg.bps = 2400;
    if (v->cfg.dm_ms <= 0) v->cfg.dm_ms = 70;
    if (v->cfg.off_ms <= 0) v->cfg.off_ms = 113;
    v->odp_bit = -1;
    v->due_dm = v->dm_end = v->dm_end_ms = -1;
    v->got_set = 0; v->got_flags = v->got_rates = v->got_f1 = -1;
    v->t401 = -1;
    enter(v, HX_ODP);
}

/* ---------------- transmit ---------------- */
static void frame(hx_v42_t *v, const uint8_t *body, int n, int bad_fcs)
{
    uint8_t f[300];
    uint16_t c = fcs16(body, n);
    int i, b, ones = 0;
    if (bad_fcs) c = (uint16_t)~c;
    memcpy(f, body, (size_t)n);
    f[n] = (uint8_t)c; f[n + 1] = (uint8_t)(c >> 8);
    v->fb_n = v->fb_i = 0;
    for (b = 0; b < 8; b++) v->fb[v->fb_n++] = (uint8_t)((0x7E >> b) & 1);
    for (i = 0; i < n + 2; i++)
        for (b = 0; b < 8; b++) {
            int x = (f[i] >> b) & 1;
            v->fb[v->fb_n++] = (uint8_t)x;
            ones = x ? ones + 1 : 0;
            if (ones == 5) { v->fb[v->fb_n++] = 0; ones = 0; }
        }
    for (b = 0; b < 8; b++) v->fb[v->fb_n++] = (uint8_t)((0x7E >> b) & 1);
}

static void u_frame(hx_v42_t *v, uint8_t addr, uint8_t ctl, int bad)
{
    uint8_t b[2];
    b[0] = addr; b[1] = ctl;
    frame(v, b, 2, bad);
}

/* LAPM data: the next frame due, if any */
static int lapm_next(hx_v42_t *v)
{
    uint8_t b[4 + HX_I_N401];
    int outstanding = (v->vs - v->va) & 127;
    if (v->rr_due) {
        b[0] = 0x01; b[1] = (uint8_t)(v->rej_sent == 1 ? 0x09 : 0x01); b[2] = (uint8_t)(v->vr << 1);
        if (v->rej_sent == 1) v->rej_sent = 2;
        v->rr_due = 0;
        frame(v, b, 3, 0);
        return 1;
    }
    if (v->nxt != v->vs) {                                   /* again, after a go-back */
        int s = v->nxt;
        b[0] = 0x03; b[1] = (uint8_t)(s << 1); b[2] = (uint8_t)(v->vr << 1);
        memcpy(b + 3, v->win[s], (size_t)v->win_n[s]);
        frame(v, b, 3 + v->win_n[s], 0);
        v->nxt = (v->nxt + 1) & 127;
        if (v->t401 < 0) v->t401 = v->ms;
        return 1;
    }
    if (v->txq_n > 0 && outstanding < HX_K) {
        int s = v->vs, n = 0;
        while (n < HX_I_N401 && v->txq_n > 0) {
            v->win[s][n++] = v->txq[v->txq_h];
            v->txq_h = (v->txq_h + 1) % HX_RING; v->txq_n--;
        }
        v->win_n[s] = n;
        v->vs = (v->vs + 1) & 127; v->nxt = v->vs;
        b[0] = 0x03; b[1] = (uint8_t)(s << 1); b[2] = (uint8_t)(v->vr << 1);
        memcpy(b + 3, v->win[s], (size_t)n);
        frame(v, b, 3 + n, 0);
        if (v->t401 < 0) v->t401 = v->ms;
        return 1;
    }
    return 0;
}

/* a frame due now, at a flag boundary */
static void next_frame(hx_v42_t *v)
{
    if (v->state == HX_FLAGS && !v->xid_sent && v->flags_rx >= 2
        && v->txb - v->flags_from >= bits_of(v, 250)) {
        uint8_t f[64];
        int n = hx_v42_xid(&v->cfg, f);
        frame(v, f, n, 0);
        v->xid_sent = 1;
        enter(v, HX_XID_WAIT);
        return;
    }
    if (v->state == HX_XID_WAIT && v->due_dm >= 0 && v->txb >= v->due_dm) {
        u_frame(v, 0x01, 0x0F, v->cfg.lose_dm);              /* DM: a response, F 0 */
        v->due_dm = -1;
        v->dm_framed = 1;
        enter(v, HX_DM_SENT);
        return;
    }
    if (v->state == HX_SABME_SENT && v->sabme_due) {
        u_frame(v, 0x03, 0x7F, 0);                          /* SABME, P 1 */
        v->sabme_due = 0; v->sabmes++; v->sabme_ms = v->ms;
        return;
    }
    if (v->state == HX_LAPM_UP) (void)lapm_next(v);
}

int hx_v42_tx_bit(hx_v42_t *v)
{
    int bit;
    v->txb++;
    switch (v->state) {
    case HX_ODP:
        /* DC1 with even (0x11) and odd (0x91) parity, each with 8 ones after */
        if (v->odp_bit < 0) v->odp_bit = 0;
        {
            int ch = (v->odp_i & 1) ? 0x91 : 0x11, k = v->odp_bit++;
            if (k == 0) bit = 0;
            else if (k <= 8) bit = (ch >> (k - 1)) & 1;
            else bit = 1;                                   /* stop bit and 8 ones */
            if (v->odp_bit == 18) {
                v->odp_bit = 0; v->odp_i++;
                if (v->adps >= 2) { enter(v, HX_FLAGS); v->flags_from = v->txb; v->flag_i = 0; }
            }
        }
        return bit;
    case HX_OFF: case HX_FAILED:
        return 1;
    default:
        break;
    }
    if (v->fb_i >= v->fb_n && v->flag_i == 0) next_frame(v);
    if (v->fb_i < v->fb_n) {
        bit = v->fb[v->fb_i++];
        if (v->fb_i == v->fb_n && v->dm_framed) {
            v->dm_framed = 0;
            v->dm_end = v->txb; v->dm_end_ms = v->ms;
        }
        return bit;
    }
    if (v->state == HX_DM_SENT && v->dm_end >= 0 && v->txb >= v->dm_end + bits_of(v, v->cfg.off_ms)) {
        enter(v, HX_OFF);
        return 1;
    }
    bit = (0x7E >> v->flag_i) & 1;
    v->flag_i = (v->flag_i + 1) & 7;
    return bit;
}

/* ---------------- receive ---------------- */
/* the user data subfield: the USR set (PI 0xFF "HST", then 0xC0 and 0xF1) */
static void parse_resp(hx_v42_t *v, const uint8_t *f, int n)
{
    int pos = 3, in_set = 0;
    v->got_set = 0; v->got_flags = v->got_rates = v->got_f1 = -1;
    if (n < 3 || f[2] != 0x82) return;
    while (pos < n) {
        int gi = f[pos], gl;
        if (gi == 0xFF) { pos++; break; }
        if (pos + 3 > n) return;
        gl = f[pos + 1] << 8 | f[pos + 2];
        pos += 3 + gl;
    }
    while (pos + 2 <= n) {
        int pi = f[pos], pl = f[pos + 1];
        const uint8_t *pv = f + pos + 2;
        if (pos + 2 + pl > n) break;
        if (pi == 0xFF) {
            in_set = pl == 3 && pv[0] == 'H' && pv[1] == 'S' && pv[2] == 'T';
            if (in_set) v->got_set = 1;
        } else if (pi == 0x40) {
            in_set = 0;
        } else if (in_set && pi == 0xC0 && pl == 2) {
            v->got_flags = pv[0]; v->got_rates = pv[1];
        } else if (in_set && pi == 0xF1 && pl >= 1) {
            v->got_f1 = pv[0];
        }
        pos += 2 + pl;
    }
}

static void lapm_nr(hx_v42_t *v, int nr)
{
    if (((nr - v->va) & 127) > ((v->vs - v->va) & 127)) return;
    v->va = nr;
    if (((v->nxt - v->va) & 127) > ((v->vs - v->va) & 127)) v->nxt = v->va;
    v->t401 = v->va == v->vs ? -1 : v->ms;
}

static void on_frame(hx_v42_t *v, const uint8_t *f, int n)
{
    if (n < 2) return;
    switch (v->state) {
    case HX_XID_WAIT:
        if (f[0] == 0x03 && (f[1] & 0xEF) == 0xAF && v->resp_len == 0 && v->due_dm < 0) {
            v->resp_len = n < (int)sizeof v->resp ? n : (int)sizeof v->resp;
            memcpy(v->resp, f, (size_t)v->resp_len);
            v->resp_end = v->txb;
            parse_resp(v, f, n);
            if (v->got_set && !v->cfg.sabme) v->due_dm = v->txb + bits_of(v, v->cfg.dm_ms);
            else enter(v, HX_SABME_SENT);
        }
        return;
    case HX_SABME_SENT:
        if (f[0] == 0x03 && f[1] == 0x73) {
            enter(v, HX_LAPM_UP);
            v->vs = v->va = v->vr = v->nxt = 0;
        }
        return;
    case HX_LAPM_UP:
        if (f[0] != 0x01 && f[0] != 0x03) return;
        if ((f[1] & 1) == 0 && n >= 3) {                     /* I */
            int ns = f[1] >> 1;
            lapm_nr(v, f[2] >> 1);
            if (ns == v->vr) {
                int i;
                for (i = 3; i < n && v->rxq_n < HX_RING; i++) {
                    v->rxq[(v->rxq_h + v->rxq_n) % HX_RING] = f[i];
                    v->rxq_n++;
                }
                v->vr = (v->vr + 1) & 127;
                v->rej_sent = 0;
            } else if (!v->rej_sent) {
                v->rej_sent = 1;
            }
            v->rr_due = 1;
        } else if ((f[1] & 3) == 1 && n >= 3) {              /* RR, RNR, REJ */
            lapm_nr(v, f[2] >> 1);
            if ((f[1] & 0x0C) == 0x08) v->nxt = v->va;       /* REJ: go back */
            if (f[2] & 1) v->rr_due = 1;                     /* a poll */
        }
        return;
    default:
        return;
    }
}

void hx_v42_rx_bit(hx_v42_t *v, int bit)
{
    bit = bit ? 1 : 0;
    if (v->state == HX_ODP) {
        /* start-stop characters: the ADP, "E" then "C" */
        if (v->rs == 0) { if (!bit) { v->rs = 1; v->rbits = 0; v->rc = 0; } return; }
        if (v->rbits < 8) { v->rc |= (unsigned)bit << v->rbits++; return; }
        v->rs = 0;
        if (!bit) return;                                    /* framing error */
        if (v->rc == 'E') v->adp_e = 1;
        else if (v->rc == 'C' && v->adp_e) { v->adp_e = 0; v->adps++; }
        else v->adp_e = 0;
        return;
    }
    if (v->state == HX_OFF || v->state == HX_FAILED) return;
    /* HDLC: a zero after five ones is an inserted one; a zero after six
     * ones closes a flag; seven ones abort */
    if (v->h_ones == 5 && !bit) { v->h_ones = 0; return; }
    if (bit) {
        if (++v->h_ones >= 7) { v->h_in = 0; return; }
        if (v->h_ones == 6) return;
    } else if (v->h_ones == 6) {
        /* a flag: the frame before it ends (the flag's first six bits are
         * in h_cur, so an aligned frame has h_bits 6 here) */
        v->h_ones = 0;
        v->flags_rx++;
        if (v->h_in && v->h_bits == 6 && v->h_n >= 4) {
            uint16_t want = fcs16(v->hb, v->h_n - 2);
            if (v->hb[v->h_n - 2] == (uint8_t)want && v->hb[v->h_n - 1] == (uint8_t)(want >> 8))
                on_frame(v, v->hb, v->h_n - 2);
            else v->rx_bad++;
        }
        v->h_in = 1; v->h_n = 0; v->h_bits = 0; v->h_cur = 0;
        return;
    } else {
        v->h_ones = 0;
    }
    if (!v->h_in) return;
    v->h_cur |= (uint8_t)(bit << v->h_bits);
    if (++v->h_bits == 8) {
        if (v->h_n < (int)sizeof v->hb) v->hb[v->h_n++] = v->h_cur;
        else v->h_in = 0;
        v->h_bits = 0; v->h_cur = 0;
    }
}

void hx_v42_tick(hx_v42_t *v, unsigned ms)
{
    v->ms += (long)ms;
    switch (v->state) {
    case HX_ODP:
        if (v->ms - v->t_state > 2000) enter(v, HX_FAILED);
        break;
    case HX_XID_WAIT:
        if (v->resp_len == 0 && v->xid_sent && v->ms - v->t_state > 2000) enter(v, HX_FAILED);
        break;
    case HX_SABME_SENT:
        if (v->sabmes > 0 && v->ms - v->sabme_ms > 1000) {
            if (v->sabmes >= 3) enter(v, HX_FAILED);
            else { v->sabme_due = 1; v->sabme_ms = v->ms; }
        }
        break;
    case HX_LAPM_UP:
        if (v->t401 >= 0 && v->ms - v->t401 > 1000) { v->nxt = v->va; v->t401 = v->ms; }
        break;
    default:
        break;
    }
}

int hx_v42_state(const hx_v42_t *v) { return v->state; }

size_t hx_v42_write(hx_v42_t *v, const uint8_t *d, size_t n)
{
    size_t i;
    for (i = 0; i < n && v->txq_n < HX_RING; i++) {
        v->txq[(v->txq_h + v->txq_n) % HX_RING] = d[i];
        v->txq_n++;
    }
    return i;
}

size_t hx_v42_read(hx_v42_t *v, uint8_t *d, size_t max)
{
    size_t i;
    for (i = 0; i < max && v->rxq_n > 0; i++) {
        d[i] = v->rxq[v->rxq_h];
        v->rxq_h = (v->rxq_h + 1) % HX_RING; v->rxq_n--;
    }
    return i;
}
