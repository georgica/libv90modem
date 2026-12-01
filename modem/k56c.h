/* K56flex calling side: the client of a K56flex server (Rockwell / Lucent,
 * 1997), from its flagged INFO1a to data mode. Written from
 * docs/history/k56-facts.md and the clean-room spec (x2-k56-gap-spec.md K1
 * to K8); sim/k56call is our test peer of the same side and a check, never
 * a source.
 *
 * Phase 1 (orig.c): V.8bis as the responding station (modem/v8bis,
 * v8bisr_t): the server's CRe or MRe, our CRd, its CL, our MS with the
 * K56flex block (version 2, and version 1 too with V90M_OPT_K56_V1; the
 * law octet for an A-law line only with V90M_OPT_K56_ALAW), its ACK(1).
 * Then V.8 with a CM that offers V.34 and no PCM. Phase 2 is V.34's
 * (p2call) with INFO1c's frequency offset exactly 0x001 (mu-law) or 0x009
 * (A-law: bit 3); an INFO1a whose offset has bit 0 is the server's K56flex
 * (bit 2: A-law), and the union goes to this engine. A NAK, no CRe within
 * V.8's own wait, or an INFO1a without the flag: V.34 (or V.90) as before.
 * With both x2 and K56flex offered, K56flex by V.8bis first, then x2 by
 * its CM and marker [OURS].
 *
 *   K56CL_WAIT   (C5) silent; the training's reception follows (C6)
 *   K56CL_ENDED  see error
 *
 * One linear sample in, one out, 8 kHz. Fixed point, no allocation. */
#ifndef V90D_MODEM_K56C_H
#define V90D_MODEM_K56C_H
#include <stdint.h>
#include "info.h"

/* options (orig_cfg.opts, from V90M_OPT_K56_*; K56C_OPT_V1_ONLY is the
 * tests' own: our MS selecting version 1 alone) */
#define K56C_OPT_V1      0x10u  /* V90M_OPT_K56_V1: version 1 offered too */
#define K56C_OPT_ALAW    0x20u  /* V90M_OPT_K56_ALAW: K56flex on an A-law line */
#define K56C_OPT_V1_ONLY 0x40u  /* tests only: version 1 alone */

/* INFO1c's frequency offset from a K56flex client (k56-facts.md "Phase 2") */
#define K56C_INFO1C_MU   0x001
#define K56C_INFO1C_ALAW 0x009

typedef struct {
    int      level;             /* nominal transmit RMS, sample units */
    int      alaw;              /* the server's INFO1a said A-law (its offset's bit 2) */
    unsigned opts;              /* K56C_OPT_* */
    int      version;           /* the version our MS selected */
    int      rtd;               /* Phase 2's round trip, samples */
    int      sym_rate;          /* the upstream's symbol rate (INFO1a) */
    int      tx_hi_carrier, tx_preemph, tx_pwr_red;     /* our transmitter (INFO1a) */
    int      md_len;            /* the server's MD, 35 ms units */
    int      max_tx_bps, max_rx_bps;
    int    (*getbit)(void *user);
    void   (*putbit)(void *user, int bit);
    void    *user;
} k56c_cfg;

typedef enum {
    K56CL_WAIT, K56CL_ENDED
} k56cl_state;

enum {
    K56C_OK = 0,
    K56C_ERR_TRAIN              /* the server's training did not come (C6) */
};

typedef struct {
    k56c_cfg    cfg;
    k56cl_state state;
    int         error;
    int32_t     now, t;
} k56c_t;

/* the INFO1c frequency offset our client sends with K56flex agreed */
static inline int k56c_info1c_off(int alaw) { return alaw ? K56C_INFO1C_ALAW : K56C_INFO1C_MU; }
/* the server's INFO1a offset: 1 when it flags K56flex (bit 0) */
static inline int k56c_info1a_k56(int off) { return (off & 1) != 0; }
/* ... and its law: 1 A-law (bit 2) */
static inline int k56c_info1a_alaw(int off) { return (off & 4) != 0; }
void    k56c_init(k56c_t *c, const k56c_cfg *cfg);
int16_t k56c_tick(k56c_t *c, int16_t rx);

#endif
