/* A bit error-rate tester for a synchronous bit pump (test side only): the
 * O.150 pseudo-random sequence of period 2^15 - 1 (x^15 + x^14 + 1) to send,
 * and a checker for what comes back that finds the sequence by itself
 * (no reference to the sender, so data that stops and starts again, a
 * retrain, a lost or repeated sample, is found again), then counts each
 * wrong bit once.
 *
 * The checker: out of lock it predicts each bit from the 15 it received
 * last, and locks after BERT_LOCK_RUN right in a row; in lock it runs its own
 * copy of the generator and compares, and falls out of lock when
 * BERT_LOSE_ERRS of the last BERT_WINDOW bits were wrong (a burst so dense
 * it is no longer the same sequence: a slip, a retrain's new data). */
#ifndef V90D_SIM_BERT_H
#define V90D_SIM_BERT_H
#include <stdint.h>

#define BERT_LOCK_RUN   64
#define BERT_WINDOW     128
#define BERT_LOSE_ERRS  24

typedef struct { uint32_t s; } bert_gen_t;
void bert_gen_init(bert_gen_t *g, uint32_t seed);   /* seed 0 is taken as 1 */
int  bert_gen_bit(bert_gen_t *g);

typedef struct {
    uint32_t sr;            /* the last 15 bits, received or (locked) predicted */
    int      run;           /* right in a row, out of lock */
    int      locked;
    uint32_t win[BERT_WINDOW / 32];     /* in lock: which of the last BERT_WINDOW bits were wrong */
    int      wpos, wcount;
    long     bits;          /* checked in lock */
    long     errs;          /* wrong in lock */
    long     unlocked;      /* received out of lock */
    long     locks;         /* times it locked */
    long     losses;        /* times it fell out of lock */
    long     burst_errs;    /* wrong bits in the bursts that broke a lock: not in errs */
} bert_chk_t;
void bert_chk_init(bert_chk_t *c);
void bert_chk_bit(bert_chk_t *c, int bit);

#endif
