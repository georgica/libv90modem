/* See k56c.h. Written from docs/history/k56-facts.md and the clean-room
 * spec; no code of D-Modem, courier-emu or cryan209. */
#include <string.h>
#include "k56c.h"
#include "clock.h"

#define MS(ms) ((int32_t)(ms) * 8)
#define T_TRAIN_MS 20000        /* (C5) the server's training: C6 receives it */

void k56c_init(k56c_t *c, const k56c_cfg *cfg)
{
    memset(c, 0, sizeof *c);
    c->cfg = *cfg;
    c->state = K56CL_WAIT;
}

int16_t k56c_tick(k56c_t *c, int16_t rx)
{
    (void)rx;
    c->now = clk_sat_inc(c->now);
    c->t = clk_sat_inc(c->t);
    if (c->state == K56CL_WAIT && c->t > MS(T_TRAIN_MS)) { c->error = K56C_ERR_TRAIN; c->state = K56CL_ENDED; }
    return 0;
}
