/* Single tone watch. See tonedet.h. */
#include <string.h>
#include "tonedet.h"
#include "sintab.h"

void tonedet_init(tonedet_t *t, uint32_t dph)
{
    memset(t, 0, sizeof *t);
    t->dph = dph;
}

int tonedet_tick(tonedet_t *t, int16_t x)
{
    int32_t c = sintab[((t->ph >> 22) + SIN_N / 4) & SIN_MASK], s = sintab[(t->ph >> 22) & SIN_MASK];
    t->ph += t->dph;
    /* (each term is at most 2^15 and a block 80 of them: no overflow) */
    t->re += (x * c) >> 15; t->im += (x * s) >> 15;
    t->pw += (int32_t)x * x;
    if (t->dph == TONEDET_2400) {
        /* Tone A's guard tone, on the block's own phase (its start does
         * not matter to |sum|) */
        uint32_t g = (uint32_t)t->n * TONEDET_GUARD;
        t->gre += (x * sintab[((g >> 22) + SIN_N / 4) & SIN_MASK]) >> 15;
        t->gim += (x * sintab[(g >> 22) & SIN_MASK]) >> 15;
    }
    if (++t->n < TONEDET_BLOCK) return 0;
    {
        /* a tone's share of the block's power is 2 |sum|^2 / (N pw) */
        int64_t m = (int64_t)t->re * t->re + (int64_t)t->im * t->im;
        int64_t mg = (int64_t)t->gre * t->gre + (int64_t)t->gim * t->gim;
        int64_t npw = t->pw * TONEDET_BLOCK;
        int on = t->pw > (int64_t)TONEDET_BLOCK * 400
                 && (m * 4 > npw                                    /* more than half */
                     || (m * 20 > npw * 3 && (m + mg) * 5 > npw * 2));  /* over 30 %, with the guard over 80 % */
        t->blocks = on ? (t->blocks < INT32_MAX ? t->blocks + 1 : t->blocks) : 0;
        t->n = 0; t->re = t->im = t->gre = t->gim = 0; t->pw = 0;
    }
    return t->blocks >= TONEDET_BLOCKS;
}
