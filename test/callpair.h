/* A call between two of this library's modems through the public API (the
 * answerer, end A, on the network side of a packet bearer; the caller, end
 * B, on an analogue line behind it: sim/impair's bearer_t), each sending
 * the O.150 sequence through its bit pump and checking the other's
 * (sim/bert). Test side only. (The part of 0.8.0's test/callpair.h that
 * 0.7.7's tests need: both ends on the network's clock.) */
#ifndef V90D_TEST_CALLPAIR_H
#define V90D_TEST_CALLPAIR_H
#include <stdio.h>
#include <string.h>
#include "v90modem.h"
#include "../sim/bert.h"
#include "../sim/impair.h"

typedef struct {
    v90m_t *m;
    bert_gen_t g;
    bert_chk_t k;
    v90m_state s, s0;       /* now, the sample before */
    long stops;             /* moving 1 -> 0 after data mode */
    long still;             /* samples not moving after data mode */
    long held_max;          /* the longest such stretch */
    long cur;
} cp_end_t;

static inline int cp_get(void *u) { return bert_gen_bit(&((cp_end_t *)u)->g); }
static inline void cp_put(void *u, int b) { bert_chk_bit(&((cp_end_t *)u)->k, b); }

typedef struct {
    cp_end_t a, b;          /* answerer (network side), caller (analogue side) */
    bearer_t line;
    int16_t a_rx, b_rx;
    long k;                 /* samples so far */
    long t_data;            /* the sample both first moved in conn; -1 before */
    v90m_conn conn;
} cpair_t;

static inline int cp_end_init(cp_end_t *e, v90m_role role, unsigned mods, uint32_t seed, int alaw)
{
    v90m_cfg c; int err;
    memset(e, 0, sizeof *e);
    bert_gen_init(&e->g, seed); bert_chk_init(&e->k);
    v90m_cfg_default(&c);
    c.role = role; c.modulations = mods; c.alaw = alaw;
    c.getbit = cp_get; c.putbit = cp_put; c.user = e;
    e->m = v90m_create(&c, &err);
    return e->m ? 0 : -1;
}

/* mods_a answering, mods_b calling, conn the modulation looked for */
static inline int cp_init(cpair_t *p, unsigned mods_a, unsigned mods_b, v90m_conn conn, const bearer_cfg *line)
{
    memset(p, 0, sizeof *p);
    if (cp_end_init(&p->a, V90M_ROLE_ANSWER, mods_a, 0x1234, line->law == 1)) return -1;
    if (cp_end_init(&p->b, V90M_ROLE_ORIGINATE, mods_b, 0x4321, line->law == 1)) { v90m_destroy(p->a.m); return -1; }
    bearer_init(&p->line, line);
    p->t_data = -1; p->conn = conn;
    return 0;
}

static inline void cp_free(cpair_t *p) { v90m_destroy(p->a.m); v90m_destroy(p->b.m); }

static inline void cp_watch(cp_end_t *e, int after)
{
    e->s0 = e->s;
    v90m_get_state(e->m, &e->s);
    if (!after) return;
    if (e->s0.moving && !e->s.moving) e->stops++;
    if (!e->s.moving) { e->still++; e->cur++; if (e->cur > e->held_max) e->held_max = e->cur; }
    else e->cur = 0;
}

/* one sample; 1 while both ends go on */
static inline int cp_step(cpair_t *p)
{
    int16_t a_tx, b_tx;
    v90m_process_linear(p->a.m, &p->a_rx, &a_tx, 1);
    v90m_process_linear(p->b.m, &p->b_rx, &b_tx, 1);
    bearer_step(&p->line, a_tx, b_tx, &p->a_rx, &p->b_rx);
    cp_watch(&p->a, p->t_data >= 0); cp_watch(&p->b, p->t_data >= 0);
    if (p->t_data < 0 && p->a.s.moving && p->b.s.moving && p->a.s.modulation == p->conn && p->b.s.modulation == p->conn)
        p->t_data = p->k;
    p->k++;
    return p->a.s.end == V90M_END_NONE && p->b.s.end == V90M_END_NONE;
}

/* to data mode in conn, within `limit` samples: 0, or -1 */
static inline int cp_to_data(cpair_t *p, long limit)
{
    while (p->t_data < 0 && p->k < limit) if (!cp_step(p)) return -1;
    return p->t_data >= 0 ? 0 : -1;
}

/* BER counters at a moment, and the difference since */
typedef struct { long bits, errs, unlocked, losses, burst; } cp_ber_t;
static inline cp_ber_t cp_ber(const cp_end_t *e)
{
    cp_ber_t r;
    r.bits = e->k.bits; r.errs = e->k.errs; r.unlocked = e->k.unlocked; r.losses = e->k.losses; r.burst = e->k.burst_errs;
    return r;
}
static inline cp_ber_t cp_ber_since(const cp_end_t *e, cp_ber_t t0)
{
    cp_ber_t r = cp_ber(e);
    r.bits -= t0.bits; r.errs -= t0.errs; r.unlocked -= t0.unlocked; r.losses -= t0.losses; r.burst -= t0.burst;
    return r;
}

#endif
