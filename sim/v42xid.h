/* Test peer: the V.42 stage of a USR Courier that starts HST from a V.22bis
 * call, at bit level, in a call's caller (sim/hstxid). x86 test side.
 *
 * Written from V.42 (03/2002) 7.2, 8.1, 8.3, 12.2 and the recording report
 * (its "The two XID frames" and timeline: ODP, ADP, flags, the XID command
 * with the USR "HST" set, DM, carrier off), never from v42/: it has its own
 * CRC-16 (8.1.1.6, x^16 + x^12 + x^5 + 1), its own HDLC bit layer (zero
 * insertion, flags), its own start-stop characters and its own parser of
 * the answerer's XID response (the sim/v32call.h rule). It includes no
 * library header.
 *
 * The call (each value [REC] unless it says otherwise):
 *  - ODP: DC1 with even and odd parity alternating (0x11, 0x91), each
 *    followed by 8 ones (V.42 7.2.1.1: 8 to 16);
 *  - after two ADPs ("E" then "C", 7.2.1.3), flags; once our flags have been
 *    heard and its own have run 250 ms, the XID command: hx_xid_rec (or a
 *    variant, cfg below);
 *  - the response parsed for the USR set: PI 0xFF with PV exactly "HST"
 *    opens it; 0xC0 with PL 2 gives flags and rates, 0xF1 with PL >= 1 f1,
 *    inside it only;
 *  - with a set: DM (01 0F) dm_ms after the response's closing flag (at the
 *    first flag boundary from there), or SABME with `sabme`; carrier off
 *    off_ms after the DM's closing flag (HX_OFF: the caller's V.22bis stops
 *    and HST follows, sim/hstxid);
 *  - without one: SABME (03 7F), UA (03 73), and a small LAPM data phase
 *    [OURS]: I frames of at most 64 octets, a window of 7, RR after each
 *    I frame taken, REJ on one out of sequence, everything unacknowledged
 *    sent again after 1 s.
 * Timing is counted in the line bits it sends (cfg.bps, 2400 by default),
 * hx_v42_tick in ms for the bounds. HX_FAILED: no ADP within 2 s, no
 * response within 2 s, or no UA after three SABMEs.
 * No allocation, no global state. */
#ifndef V90D_SIM_V42XID_H
#define V90D_SIM_V42XID_H
#include <stddef.h>
#include <stdint.h>

/* the caller's XID command as recorded, address and control included, no
 * FCS (the report's "The two XID frames") */
#define HX_XID_LEN 56
extern const uint8_t hx_xid_rec[HX_XID_LEN];

typedef struct {
    int     no_set;        /* the XID without its user data subfield (43 octets) */
    uint8_t flags, rates, f1;   /* the set's 0xC0 and 0xF1 values (0x07, 0xFC, 0x06) */
    int     no_f1;         /* the set without 0xF1 */
    int     no_comp;       /* the XID without its 0xF0 (V.42 bis) group */
    int     sabme;         /* SABME after a response carrying a set, in place of the DM */
    int     lose_dm;       /* the DM goes with its FCS inverted */
    int     dm_ms;         /* our response's closing flag to the DM (0: 70 [REC]) */
    int     off_ms;        /* the DM's closing flag to the carrier's stop (0: 113 [REC]) */
    int     bps;           /* line bit rate, for the timing (0: 2400) */
} hx_v42_cfg;

enum { HX_ODP, HX_FLAGS, HX_XID_WAIT, HX_DM_SENT, HX_OFF, HX_SABME_SENT, HX_LAPM_UP, HX_FAILED };

#define HX_FBITS 1400              /* one frame on the line, bits (flags and zeros inserted) */
#define HX_RING  8192
#define HX_I_N401 64
#define HX_K     7

typedef struct {
    hx_v42_cfg cfg;
    int      state;
    long     txb;                  /* line bits sent: the clock */
    long     ms;                   /* hx_v42_tick's */
    long     t_state;              /* ms the state began */
    /* transmit */
    int      odp_i, odp_bit;       /* ODP: characters sent; the bit of the one being sent (-1 none) */
    int      flag_i;               /* idle flag's next bit */
    uint8_t  fb[HX_FBITS]; int fb_n, fb_i;   /* the frame on the line */
    long     flags_from;           /* bit our flags began */
    int      xid_sent;
    long     due_dm;               /* the DM's bit, -1 none */
    long     dm_end;               /* bit the DM's closing flag ended, -1 none */
    int      dm_framed, sabmes, sabme_due;
    long     sabme_ms;
    /* receive */
    int      rs, rbits; unsigned rc; int adp_e, adps;   /* start-stop: state, bits, char, "E" seen, ADPs */
    int      h_ones, h_in, h_n, h_bits; uint8_t h_cur;
    uint8_t  hb[600];
    int      flags_rx;
    /* the response */
    uint8_t  resp[64]; int resp_len;
    int      got_set, got_flags, got_rates, got_f1;
    long     resp_end;             /* bit (our clock) its closing flag came */
    long     dm_end_ms;            /* ms the DM's closing flag ended, -1 none */
    /* LAPM data (HX_LAPM_UP) */
    uint8_t  txq[HX_RING]; size_t txq_h, txq_n;
    uint8_t  rxq[HX_RING]; size_t rxq_h, rxq_n;
    uint8_t  win[128][HX_I_N401]; int win_n[128];
    int      vs, va, vr, nxt;      /* modulo 128 */
    int      rr_due, rej_sent;
    long     t401;                 /* ms of the oldest unacknowledged I frame, -1 none */
    unsigned long rx_bad;          /* frames failing their FCS */
} hx_v42_t;

void hx_v42_defaults(hx_v42_cfg *c);
void hx_v42_init(hx_v42_t *v, const hx_v42_cfg *c);
int  hx_v42_tx_bit(hx_v42_t *v);
void hx_v42_rx_bit(hx_v42_t *v, int bit);
void hx_v42_tick(hx_v42_t *v, unsigned ms);
int  hx_v42_state(const hx_v42_t *v);
/* LAPM data (HX_LAPM_UP); what is written before is held */
size_t hx_v42_write(hx_v42_t *v, const uint8_t *d, size_t n);
size_t hx_v42_read(hx_v42_t *v, uint8_t *d, size_t max);
/* the command it sends, for the tests: its octets (no FCS) into f, its length */
int  hx_v42_xid(const hx_v42_cfg *c, uint8_t *f);

#endif
