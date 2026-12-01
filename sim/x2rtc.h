/* Test peer: an x2 client's side of a retrain's Phase 2 (spec X1, the
 * analogue modem's role of V.90 9.2.2.1), from its Tone A to its marker:
 *
 *   started by itself: 70 ms of silence, then Tone A (2400 Hz with the 1800
 *   Hz guard tone); started by the server's Tone B (answering it): Tone A at
 *   once. Once Tone B has been there 50 ms and Tone A 50 ms, a Tone A
 *   reversal; the server's Tone B reversal heard, a second reversal 40 ms
 *   after it at its port, 10 ms more Tone A, silence; the server's L1 heard
 *   and ended, gap_ms later the marker (an INFO frame of 7 bits, the start-up
 *   layout, p2ans_x2_info_frame) on 2400 Hz; then X2RTC_DONE, silent: the
 *   owner's Phase 3 follows.
 *
 * Knobs for the tests: no_rev (never reverses: the server's bound),
 * marker (the body, 0x69 unless set). Test side. */
#ifndef V90D_SIM_X2RTC_H
#define V90D_SIM_X2RTC_H
#include <stdint.h>
#include "../modem/dpsk.h"

typedef enum {
    X2RTC_SIL, X2RTC_TONEA, X2RTC_WAIT_REV, X2RTC_REV2, X2RTC_TAIL, X2RTC_WAIT_L1, X2RTC_L1, X2RTC_GAP,
    X2RTC_MARK, X2RTC_DONE
} x2rtc_state;

typedef struct {
    int level;          /* transmit RMS, sample units */
    int marker;         /* the marker's body; 0 = 0x69 */
    int answering;      /* 1: the server's Tone B began it: Tone A at once */
    int no_rev;         /* never reverses (it keeps sending Tone A) */
    int gap_ms;         /* the server's L1 end to its marker; 0 = 75 */
} x2rtc_cfg;

typedef struct {
    x2rtc_cfg   cfg;
    x2rtc_state state;
    int32_t     t;              /* samples since init */
    int32_t     ta_at;          /* Tone A's start */
    int32_t     rev1_at, rev2_at;   /* its reversals commanded (t), -1 none */
    int32_t     at;             /* the next step's time */
    int32_t     l1_on, l1_off;  /* the server's L1 heard (t), -1 none */
    int64_t     pw; int pn;     /* 40-sample block power */
    int         loud;           /* blocks of L1 in a row */
    dpsktx_t    tx;
    dpskrx_t    rx;
    uint8_t     bits[64]; int nbits;
} x2rtc_t;

void    x2rtc_init(x2rtc_t *c, const x2rtc_cfg *cfg);
int16_t x2rtc_tick(x2rtc_t *c, int16_t rx);

#endif
