/* Test peer: a USR Courier V.Everything CALLING for HST through a V.42 XID,
 * as the public recording shows it (the recording report, [REC]): V.8 with
 * a CM offering V.22/V.22bis only, V.22bis at 2400, V.42's ODP and ADP, an
 * LAPM XID exchange with the USR "HST" set, DM, its carrier off, 969 ms of
 * silence, its HST back channel, then MNP with no LR. x86 test side.
 *
 * Made of sim/callpeer (V.8 and V.22bis on the modem's primitives, as every
 * V.22bis caller of the tests), sim/v42xid on its line bits (the V.42 stage,
 * written from V.42 and the report) and sim/hstcall in xid_start mode (the
 * HST caller of hst-facts.md): nothing of v42/ or of the HST pump. At
 * v42xid's HX_OFF callpeer stops being ticked and the caller is silent;
 * hstcall starts at that sample (its xid_gap_ms from there).
 *
 * hstxid_t holds a hstcall_t (about 150 KB): keep it static or on the heap.
 * No allocation and no global state. */
#ifndef V90D_SIM_HSTXID_H
#define V90D_SIM_HSTXID_H
#include <stddef.h>
#include <stdint.h>
#include "callpeer.h"
#include "v42xid.h"
#include "hstcall.h"

typedef struct {
    hx_v42_cfg  v42;
    int         no_v8;        /* no V.8: a V.22bis caller from the start */
    int         v22_1200;     /* V.22bis not allowed: V.22 at 1200 */
    int         gap_ms;       /* its back channel after its carrier off: 0 969 [REC]; -1 on our AB */
    int         no_back;      /* hstcall never starts its back transmitter */
    int         level;        /* callpeer's level (0: 3000) */
    hstcall_cfg hc;
} hstxid_cfg;

/* hx_v42_defaults; hc: hstcall_defaults with xid_start, ln_nsa_fixed,
 * bpre_syms 17, courier_train, rates 0xFC and flags 0x07 (the set's), LN
 * 0x35 at 4300 ms, 0x36 at 6230 and 0x37 at 8150 ms from its carrier off
 * (3.33, 5.26 and 7.18 s after its back channel began, plus 969 ms [REC]),
 * idle LA every 1850 ms [REC] */
void hstxid_defaults(hstxid_cfg *c);

enum { HXP_V22, HXP_GAP, HXP_HST, HXP_LAPM, HXP_FAILED };

typedef struct {
    hstxid_cfg  cfg;
    int         phase;
    long        n;            /* samples since init */
    long        off_at;       /* the sample its V.22bis stopped, -1 not yet */
    callpeer_t  cp;
    hx_v42_t    v42;
    hstcall_t   hc;
} hstxid_t;

void    hstxid_init(hstxid_t *x, const hstxid_cfg *c);
int16_t hstxid_tick(hstxid_t *x, int16_t rx);
/* data: through LAPM (HXP_LAPM) or MNP (HXP_GAP, HXP_HST); 0 before */
size_t  hstxid_write(hstxid_t *x, const uint8_t *d, size_t n);
size_t  hstxid_read(hstxid_t *x, uint8_t *d, size_t max);
int     hstxid_phase(const hstxid_t *x);
hstcall_t *hstxid_hst(hstxid_t *x);

#endif
