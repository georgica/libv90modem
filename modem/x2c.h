/* x2 calling side: the analogue client of an x2 server (U.S. Robotics,
 * 1997), from the moment V.34's Phase 2 shows an x2 server to data mode.
 * Written from docs/history/x2-facts.md and the clean-room spec
 * (x2-k56-gap-spec.md X6, X1, X2, X4); sim/x2call is our test peer of the
 * same side and a check, never a source.
 *
 * Phase 1 is V.8 as a V.34 caller whose CM is an x2 client's (v8orig
 * cfg.x2_cm: ten marks of carrier first, the carrier inverted after each
 * CM). Phase 2 is V.34's (p2call, INFO0c with bit 18, 3200 baud on the high
 * carrier) up to the server's L1. The server is x2 when its INFO0a has bit
 * 24 (CME; bit 23, x2's "symmetric", only together with it: we are
 * analogue, x2c_server_is_x2); on an A-law line only with
 * V90M_OPT_X2_ALAW and the server's bit 21. Then, in place of our L1, L2
 * and INFO1c:
 *
 *   X2CL_MARK_WAIT  silent until 170 ms after the server's L1 began
 *   X2CL_MARKER     the marker: one INFO frame of 7 bits, 0x4d (high carrier,
 *                  index 6, 3200 baud), 600 bit/s DPSK on 1200 Hz, built by
 *                  p2ans_x2_info_frame (the server's own parser's layout);
 *                  70 ms of silence after its last bit
 *   X2CL_P3 ...     Phase 3 (C3)
 *
 * One linear sample in, one out, 8 kHz. Fixed point, no allocation. */
#ifndef V90D_MODEM_X2C_H
#define V90D_MODEM_X2C_H
#include <stdint.h>
#include "dpsk.h"
#include "info.h"

#define X2C_MARKER_BODY 0x4d    /* high carrier, first index 6 (PCM), second 4 (3200 baud) */
#define X2C_MARK_MS     170     /* after the server's L1 began (D-Modem's client; x2-facts "Phase 2 marker") */

/* options (orig_cfg.opts, the V90M_OPT_* they come from) */
#define X2C_OPT_ALAW    0x1u    /* V90M_OPT_X2_ALAW: x2 on an A-law line (spec X4) */
#define X2C_OPT_UP31200 0x2u    /* V90M_OPT_X2_UP31200: 31200 upstream when the record and line allow */

typedef struct {
    int      level;             /* nominal transmit RMS, sample units */
    int      alaw;              /* the line is A-law */
    unsigned opts;              /* X2C_OPT_* */
    int      rtd;               /* Phase 2's round trip, samples */
    int32_t  mark_in;           /* samples from x2c_init until the marker's first sample */
    int      max_tx_bps, max_rx_bps;    /* ceilings, upstream and downstream; 0 none */
    int    (*getbit)(void *user);
    void   (*putbit)(void *user, int bit);
    void    *user;
} x2c_cfg;

typedef enum {
    X2CL_MARK_WAIT,              /* silent, until the marker is due */
    X2CL_MARKER,                 /* the marker, then 70 ms of silence */
    X2CL_P3,                     /* Phase 3 (C3) */
    X2CL_ENDED                   /* see error */
} x2cl_state;

enum {
    X2C_OK = 0
};

typedef struct {
    x2c_cfg   cfg;
    x2cl_state state;
    int       error;
    int32_t   now, t;           /* samples since x2c_init; in this state */
    int32_t   mk_off;           /* X2CL_MARKER: the sample its carrier went off (-1 not yet) */
    dpsktx_t  mk;
} x2c_t;

/* the server's INFO0a, read as an analogue x2 client reads it: 1 when it
 * is an x2 server we may take (bit 24; on an A-law line also bit 21 and
 * X2C_OPT_ALAW in opts), else 0 */
int     x2c_server_is_x2(const info0_t *info0a, int alaw, unsigned opts);
void    x2c_init(x2c_t *c, const x2c_cfg *cfg);
int16_t x2c_tick(x2c_t *c, int16_t rx);

#endif
