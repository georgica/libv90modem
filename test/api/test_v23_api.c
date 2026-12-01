/* V.23 through the public API: V90M_MOD_V23 and its options, a caller
 * against an answerer back to back (4-wire, one sample each way), the
 * rates in v90m_state, mode 1 by the rate ceilings, half duplex turned
 * round with v90m_v23_rts and seen with v90m_v23_turn, and the defaults
 * left as they were. */
#include <stdio.h>
#include <string.h>
#include "v90modem.h"
#include "test.h"

typedef struct { v90m_t *m; v90m_async_t *a; char got[128]; size_t n; int connects; } end_t;
static int  get_bit(void *u) { return v90m_async_getbit(((end_t *)u)->a); }
static void put_bit(void *u, int bit) { v90m_async_putbit(((end_t *)u)->a, bit); }
static void on_event(void *u, v90m_event ev) { if (ev == V90M_EV_CONNECTED) ((end_t *)u)->connects++; }

static end_t cl, an;
static int16_t cl_rx, an_rx;

static int open_end(end_t *e, v90m_role role, unsigned mods, int max_down, int max_up)
{
    v90m_cfg c;
    int err;
    memset(e, 0, sizeof *e);
    e->a = v90m_async_create(&err);
    v90m_cfg_default(&c);
    c.role = role; c.modulations = mods; c.max_down_bps = max_down; c.max_up_bps = max_up;
    c.getbit = get_bit; c.putbit = put_bit; c.on_event = on_event; c.user = e;
    e->m = v90m_create(&c, &err);
    return err;
}
static void close_ends(void)
{
    v90m_destroy(cl.m); v90m_async_destroy(cl.a);
    v90m_destroy(an.m); v90m_async_destroy(an.a);
}

static void step(long n)
{
    while (n-- > 0) {
        int16_t ct, at;
        v90m_process_linear(cl.m, &cl_rx, &ct, 1);
        v90m_process_linear(an.m, &an_rx, &at, 1);
        an_rx = ct; cl_rx = at;
        cl.n += v90m_async_read(cl.a, (uint8_t *)cl.got + cl.n, sizeof cl.got - 1 - cl.n);
        an.n += v90m_async_read(an.a, (uint8_t *)an.got + an.n, sizeof an.got - 1 - an.n);
    }
}

static long to_data(long max)
{
    long k;
    v90m_state a, b;
    for (k = 0; k < max; k += 80) {
        step(80);
        v90m_get_state(cl.m, &a); v90m_get_state(an.m, &b);
        if (a.connected && b.connected) return k;
        if (a.end || b.end) return -1;
    }
    return -1;
}

static const char *to_an = "3615 CODE", *to_cl = "page 1 of the service";

static void asym(const char *what, unsigned cmods, unsigned amods, int c_down, int c_up, int a_down, int a_up,
                 int want_ctx, int want_crx)
{
    v90m_state sc, sa;
    long k;
    cl_rx = an_rx = 0;
    CHECK_EQ_I(open_end(&cl, V90M_ROLE_ORIGINATE, cmods, c_down, c_up), V90M_OK);
    CHECK_EQ_I(open_end(&an, V90M_ROLE_ANSWER, amods, a_down, a_up), V90M_OK);
    k = to_data(8000L * 20);
    v90m_get_state(cl.m, &sc); v90m_get_state(an.m, &sa);
    printf("%s: data at %.2f s; caller %s %d/%d, answerer %s %d/%d; V.8 %d\n", what, k / 8000.0, v90m_conn_name(sc.modulation),
           sc.tx_bps, sc.rx_bps, v90m_conn_name(sa.modulation), sa.tx_bps, sa.rx_bps, sc.used_v8);
    CHECK(k > 0);
    CHECK_EQ_I(sc.modulation, V90M_CONN_V23); CHECK_EQ_I(sa.modulation, V90M_CONN_V23);
    CHECK_EQ_I(sc.tx_bps, want_ctx); CHECK_EQ_I(sc.rx_bps, want_crx);
    CHECK_EQ_I(sa.tx_bps, want_crx); CHECK_EQ_I(sa.rx_bps, want_ctx);
    CHECK_EQ_I(cl.connects, 1); CHECK_EQ_I(an.connects, 1);
    CHECK_EQ_I(v90m_v23_rts(cl.m, 1), V90M_ESTATE);           /* not half duplex */
    CHECK(v90m_v23_turn(cl.m) < 0);
    v90m_async_write(cl.a, (const uint8_t *)to_an, strlen(to_an));
    v90m_async_write(an.a, (const uint8_t *)to_cl, strlen(to_cl));
    step(8000L * 5);
    cl.got[cl.n] = an.got[an.n] = 0;
    printf("  caller got \"%s\", answerer got \"%s\"\n", cl.got, an.got);
    CHECK(!strcmp(cl.got, to_cl)); CHECK(!strcmp(an.got, to_an));
    close_ends();
}

static void half(void)
{
    v90m_state sc;
    long k;
    int t;
    cl_rx = an_rx = 0;
    CHECK_EQ_I(open_end(&cl, V90M_ROLE_ORIGINATE, V90M_MOD_V23 | V90M_OPT_V23_HALF, 0, 0), V90M_OK);
    CHECK_EQ_I(open_end(&an, V90M_ROLE_ANSWER, V90M_MOD_V23 | V90M_OPT_V23_HALF | V90M_MOD_V22, 0, 0), V90M_OK);
    CHECK_EQ_I(v90m_v23_rts(cl.m, 1), V90M_ESTATE);           /* not yet in V.23 */
    k = to_data(8000L * 20);
    v90m_get_state(cl.m, &sc);
    printf("half duplex: data at %.2f s, %s %d/%d\n", k / 8000.0, v90m_conn_name(sc.modulation), sc.tx_bps, sc.rx_bps);
    CHECK(k > 0); CHECK_EQ_I(sc.tx_bps, 1200); CHECK_EQ_I(sc.rx_bps, 1200);
    CHECK_EQ_I(v90m_v23_turn(cl.m), V90M_V23_QUIET);
    v90m_async_write(cl.a, (const uint8_t *)to_an, strlen(to_an));
    CHECK_EQ_I(v90m_v23_rts(cl.m, 1), V90M_OK);
    step(8000 / 5);             /* the calling end's 150 ms of quiet and 30 ms of mark */
    t = v90m_v23_turn(an.m);
    printf("  the caller's turn: caller %d, answerer %d\n", v90m_v23_turn(cl.m), t);
    CHECK_EQ_I(v90m_v23_turn(cl.m), V90M_V23_SENDING); CHECK_EQ_I(t, V90M_V23_RECEIVING);
    for (k = 0; k < 8000 && v90m_async_tx_pending(cl.a); k++) step(1);
    CHECK_EQ_I(v90m_v23_rts(cl.m, 0), V90M_OK);
    step(8000 / 5);
    CHECK_EQ_I(v90m_v23_turn(cl.m), V90M_V23_QUIET); CHECK_EQ_I(v90m_v23_turn(an.m), V90M_V23_QUIET);
    v90m_async_write(an.a, (const uint8_t *)to_cl, strlen(to_cl));
    CHECK_EQ_I(v90m_v23_rts(an.m, 1), V90M_OK);
    for (k = 0; k < 8000 && v90m_async_tx_pending(an.a); k++) step(1);
    v90m_v23_rts(an.m, 0);
    step(8000 / 5);
    cl.got[cl.n] = an.got[an.n] = 0;
    printf("  caller got \"%s\", answerer got \"%s\"\n", cl.got, an.got);
    CHECK(!strcmp(cl.got, to_cl)); CHECK(!strcmp(an.got, to_an));
    {
        /* a heard call stays up however long nobody sends (a page read) */
        v90m_state sa;
        int16_t at, z = 0;
        for (k = 0; k < 8000L * 61; k++) v90m_process_linear(an.m, &z, &at, 1);
        v90m_get_state(an.m, &sa);
        printf("  the caller silent 61 s after it was heard: answerer connected %d, end %d\n", sa.connected, sa.end);
        CHECK_EQ_I(sa.connected, 1); CHECK_EQ_I(sa.end, V90M_END_NONE);
    }
    close_ends();
    {
        /* a caller without V.8 that is never heard: 60 s of nothing in V.23
         * half duplex ends the call, and then there is no turn to ask for */
        v90m_state sa;
        int16_t at, z = 0;
        CHECK_EQ_I(open_end(&an, V90M_ROLE_ANSWER, V90M_MOD_V23 | V90M_OPT_V23_HALF, 0, 0), V90M_OK);
        for (k = 0; k < 8000L * 75; k++) v90m_process_linear(an.m, &z, &at, 1);
        v90m_get_state(an.m, &sa);
        printf("  a silent caller without V.8: answerer connected %d, end %d after 75 s\n", sa.connected, sa.end);
        CHECK_EQ_I(sa.connected, 0); CHECK_EQ_I(sa.end, V90M_END_FAILED);
        CHECK_EQ_I(v90m_v23_rts(an.m, 1), V90M_ESTATE);
        CHECK_EQ_I(v90m_v23_turn(an.m), V90M_ESTATE);
        v90m_destroy(an.m); v90m_async_destroy(an.a);
    }
}

int main(void)
{
    v90m_cfg c;
    v90m_t *m;
    int err;

    /* the numbers: appended */
    CHECK_EQ_I(V90M_MOD_V23, 0x0800);
    CHECK_EQ_I(V90M_OPT_V23_HALF, 0x20000000); CHECK_EQ_I(V90M_OPT_V23_CALLER_FWD, 0x40000000);
    CHECK_EQ_I(V90M_CONN_V23, V90M_CONN_HST + 1);
    CHECK(!strcmp(v90m_conn_name(V90M_CONN_V23), "V.23"));
    /* off by default, either role */
    v90m_cfg_default(&c);
    CHECK(!(c.modulations & V90M_MOD_V23));
    CHECK(!(c.modulations & (V90M_OPT_V23_HALF | V90M_OPT_V23_CALLER_FWD)));
    c.role = V90M_ROLE_ORIGINATE;
    m = v90m_create(&c, &err); CHECK(m != NULL); v90m_destroy(m);
    /* alone, either role */
    c.modulations = V90M_MOD_V23;
    m = v90m_create(&c, &err); CHECK(m != NULL); CHECK_EQ_I(err, V90M_OK); v90m_destroy(m);
    c.role = V90M_ROLE_ANSWER;
    m = v90m_create(&c, &err); CHECK(m != NULL); CHECK_EQ_I(err, V90M_OK);
    CHECK_EQ_I(v90m_v23_rts(m, 1), V90M_ESTATE);
    CHECK(v90m_v23_turn(m) < 0);
    v90m_destroy(m);
    CHECK_EQ_I(v90m_v23_rts(NULL, 1), V90M_EINVAL);
    CHECK_EQ_I(v90m_v23_turn(NULL), V90M_EINVAL);
    /* the options alone are no modulation */
    c.modulations = V90M_OPT_V23_HALF;
    m = v90m_create(&c, &err); CHECK(m == NULL); CHECK_EQ_I(err, V90M_EINVAL);
    /* without V.23 they change nothing */
    c.modulations = V90M_MOD_V21 | V90M_OPT_V23_HALF | V90M_OPT_V23_CALLER_FWD;
    m = v90m_create(&c, &err); CHECK(m != NULL); v90m_destroy(m);

    asym("V.8, the videotex way", V90M_MOD_V23, V90M_MOD_V23 | V90M_MOD_V22 | V90M_MOD_V21, 0, 0, 0, 0, 75, 1200);
    asym("V.8, the caller sends forward", V90M_MOD_V23 | V90M_OPT_V23_CALLER_FWD,
         V90M_MOD_V23 | V90M_OPT_V23_CALLER_FWD, 0, 0, 0, 0, 1200, 75);
    /* mode 1: the ceiling of the forward channel's direction under 1200 */
    asym("V.8, mode 1", V90M_MOD_V23, V90M_MOD_V23, 0, 600, 600, 0, 75, 600);
    half();
    T_REPORT("v23_api");
}
