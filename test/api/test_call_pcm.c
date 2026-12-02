/* The x2 and K56flex clients through the public API (0.8.0 calling plan;
 * review I1): a caller offering V.34, V.90 and K56flex against answerers
 * without K56flex (V.90's, V.34's): v90m_get_k56 on the caller reads
 * nothing of the union V.34 or V.90 took over (all 0: no V.8bis came);
 * against a K56flex answerer: agreed, version 2, V90M_CONN_K56FLEX; and x2
 * both ends: V90M_CONN_X2, v90m_get_x2 from our side. test/callpair.h's
 * clean bearer. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"

static void k56_zero(const v90m_k56 *k)
{
    CHECK_EQ_I(k->offered, 0); CHECK_EQ_I(k->exchanged, 0); CHECK_EQ_I(k->chosen, 0);
    CHECK_EQ_I(k->declined, 0); CHECK_EQ_I(k->agreed, 0); CHECK_EQ_I(k->profile, 0);
    CHECK_EQ_I(k->law, 0); CHECK_EQ_I(k->trn1b, 0); CHECK_EQ_I(k->js_words, 0);
}

static void call(const char *what, unsigned mods_a, unsigned mods_b, v90m_conn conn, int k56_agreed, int x2)
{
    cpair_t p;
    bearer_cfg bc;
    v90m_k56 k;
    v90m_x2 x;
    bearer_cfg_clear(&bc);
    if (cp_init(&p, mods_a, mods_b, conn, &bc)) { CHECK(0); return; }
    if (cp_to_data(&p, 8000L * 60)) { printf("  %s: no data mode\n", what); CHECK(0); cp_free(&p); return; }
    v90m_get_k56(p.b.m, &k);
    v90m_get_x2(p.b.m, &x);
    printf("  %s: connection %s, %d down / %d up; k56 offered %d exchanged %d chosen %d agreed %d; x2 marker %d index %d\n",
           what, v90m_conn_name(p.b.s.modulation), p.b.s.rx_bps, p.b.s.tx_bps, k.offered, k.exchanged, k.chosen, k.agreed,
           x.marker, x.asked_index);
    CHECK_EQ_I(p.b.s.modulation, conn);
    if (k56_agreed) {
        CHECK_EQ_I(k.offered, 2); CHECK_EQ_I(k.exchanged, 1); CHECK_EQ_I(k.chosen, 2); CHECK_EQ_I(k.agreed, 1);
        CHECK_EQ_I(k.trn1b, 1); CHECK_EQ_I(k.js_words, 4);
    } else {
        k56_zero(&k);
    }
    if (x2) { CHECK_EQ_I(x.marker, 0x4d); CHECK(x.asked_index >= 1); CHECK(x.up_bps > 0); }
    else CHECK_EQ_I(x.marker, -1);
    cp_free(&p);
}

int main(void)
{
    unsigned b = V90M_MOD_V34 | V90M_MOD_V90 | V90M_MOD_K56;
    call("V.90 answerer", V90M_MOD_V34 | V90M_MOD_V90, b, V90M_CONN_V90, 0, 0);
    call("V.34 answerer", V90M_MOD_V34, b, V90M_CONN_V34, 0, 0);
    call("K56flex answerer", V90M_MOD_V34 | V90M_MOD_K56, b, V90M_CONN_K56FLEX, 1, 0);
    call("x2 answerer", V90M_MOD_V34 | V90M_MOD_X2, V90M_MOD_V34 | V90M_MOD_X2, V90M_CONN_X2, 0, 1);
    T_REPORT("call_pcm");
}
