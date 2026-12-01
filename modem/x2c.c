/* See x2c.h. Written from docs/history/x2-facts.md and the clean-room spec;
 * no code of D-Modem, courier-emu or cryan209. */
#include <string.h>
#include "x2c.h"
#include "p2ans.h"
#include "clock.h"

#define MS(ms) ((int32_t)(ms) * 8)
#define MARK_TAIL 60            /* after the frame's last bit has begun: it is out (DPSK_TX_DELAY
                                   and a bit at 600 bit/s, 13.3 samples, with room) */
#define MARK_QUIET_MS 70        /* silence after the marker, then Phase 3 (V.34 11.2.1.1.7's) */

int x2c_server_is_x2(const info0_t *a, int alaw, unsigned opts)
{
    /* bit 24 (CME): the PCM direction is the server's. Bit 23 alone is
     * symmetric x2, a digital caller's (spec 3.2): not for us [OURS] */
    if (!a->cme) return 0;
    /* A-law (spec X4): the server's bit 21 (max_sr_diff bit 0) and our option */
    if (alaw) return (opts & X2C_OPT_ALAW) && (a->max_sr_diff & 1);
    return 1;
}

static void go(x2c_t *c, x2cl_state s) { c->state = s; c->t = 0; }

void x2c_init(x2c_t *c, const x2c_cfg *cfg)
{
    memset(c, 0, sizeof *c);
    c->cfg = *cfg;
    dpsktx_init(&c->mk, DPSK_FC_B, cfg->level, 0);
    c->mk_off = -1;
    go(c, X2CL_MARK_WAIT);
}

int16_t x2c_tick(x2c_t *c, int16_t rx)
{
    int16_t out = 0;
    (void)rx;
    c->now = clk_sat_inc(c->now);
    c->t = clk_sat_inc(c->t);
    switch (c->state) {
    case X2CL_MARK_WAIT:
        if (c->now >= c->cfg.mark_in) {
            uint8_t bits[64];
            dpsktx_send(&c->mk, bits, p2ans_x2_info_frame(X2C_MARKER_BODY, bits));
            go(c, X2CL_MARKER);
            out = dpsktx_tick(&c->mk);
        }
        break;
    case X2CL_MARKER:
        out = dpsktx_tick(&c->mk);
        if (c->mk_off < 0 && !dpsktx_busy(&c->mk)) c->mk_off = c->now + MARK_TAIL;
        if (c->mk_off >= 0 && c->now == c->mk_off) dpsktx_off(&c->mk);
        if (c->mk_off >= 0 && c->now >= c->mk_off + MS(MARK_QUIET_MS)) go(c, X2CL_P3);
        break;
    case X2CL_P3:
    case X2CL_ENDED:
        break;
    }
    return out;
}
