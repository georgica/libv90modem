#include <string.h>
#include "bert.h"

#define BERT_MASK 0x7FFFu

static int bert_next(uint32_t s) { return (int)(((s >> 14) ^ (s >> 13)) & 1u); }

void bert_gen_init(bert_gen_t *g, uint32_t seed)
{
    g->s = seed & BERT_MASK;
    if (!g->s) g->s = 1;
}

int bert_gen_bit(bert_gen_t *g)
{
    int b = bert_next(g->s);
    g->s = ((g->s << 1) | (uint32_t)b) & BERT_MASK;
    return b;
}

void bert_chk_init(bert_chk_t *c) { memset(c, 0, sizeof *c); }

void bert_chk_bit(bert_chk_t *c, int bit)
{
    int want = bert_next(c->sr), wrong = (bit & 1) != want;
    if (!c->locked) {
        c->unlocked++;
        /* the register is what came, right or wrong: an all-zero register
         * predicts zeros, which is no lock (a dead line) */
        c->sr = ((c->sr << 1) | (uint32_t)(bit & 1)) & BERT_MASK;
        c->run = wrong || c->sr == 0 ? 0 : c->run + 1;
        if (c->run >= BERT_LOCK_RUN) {
            c->locked = 1; c->locks++;
            memset(c->win, 0, sizeof c->win); c->wpos = 0; c->wcount = 0;
        }
        return;
    }
    c->sr = ((c->sr << 1) | (uint32_t)want) & BERT_MASK;
    c->bits++;
    {
        uint32_t m = 1u << (c->wpos & 31);
        uint32_t *w = &c->win[c->wpos >> 5];
        if (*w & m) c->wcount--;
        if (wrong) { *w |= m; c->wcount++; c->errs++; } else *w &= ~m;
        c->wpos = (c->wpos + 1) % BERT_WINDOW;
    }
    if (c->wcount >= BERT_LOSE_ERRS) {
        /* the burst that broke it is not counted as errors of the lock */
        long back = BERT_WINDOW < c->bits ? BERT_WINDOW : c->bits;
        c->errs -= c->wcount; c->bits -= back; c->unlocked += back;
        c->burst_errs += c->wcount;
        c->locked = 0; c->losses++; c->run = 0;
    }
}
