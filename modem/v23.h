/* V.23 (ITU-T V.23, 1988): frequency shift keying, a forward channel of
 * up to 1200 baud and a backward channel of up to 75 baud.
 *
 *   forward, mode 2 (up to 1200 baud): mark (1) 1300 Hz, space (0) 2100 Hz
 *   forward, mode 1 (up to  600 baud): mark (1) 1300 Hz, space (0) 1700 Hz
 *   backward         (up to   75 baud): mark (1)  390 Hz, space (0)  450 Hz
 *
 * (clauses 2 and 4; marks are the lower tones). One end of a call, three
 * ways of sharing the line:
 *   V23_SEND_FWD   we send the forward channel and receive the backward one
 *                  (a videotex service: the answering end, normally)
 *   V23_SEND_BWD   we send the backward channel and receive the forward one
 *                  (a videotex terminal: the calling end, normally)
 *   V23_HALF       half duplex: the forward channel both ways, one end at a
 *                  time, turned round by v23_rts (circuit 105)
 *
 * The start, both asymmetric ways: the end that raises its carrier first
 * (V23_START_MARK: the answering end, after its answer tone or V.8) sends
 * its mark and waits for the far carrier at mark for V23_MARK_HELD_MS; the
 * other end (V23_START_LISTEN) waits silent for the far carrier at mark for
 * V23_CARRIER_HELD_MS (circuit 109 OFF to ON during call establishment,
 * 300 to 700 ms: Table 3/V.23), then sends its own mark and is connected
 * once the far mark has held V23_MARK_HELD_MS more. Mark only: ANS and
 * ANSam (2100 Hz) are mode 2's space, so the answer tone is no carrier.
 * Half duplex is connected at once (nothing to hear before the far end has
 * something to say).
 *
 * Turnaround (half duplex; the timings ported from BinModem, see v23.c):
 * with v23_rts on and the line quiet for V23_QUIET_CALLING_MS (the calling
 * end) or V23_QUIET_ANSWERING_MS (the answering end, which defers), our
 * carrier comes up at mark for V23_PREAMBLE_MS (circuit 105 to 106, 20 to
 * 40 ms with no echo protection, Table 3/V.23); then getbit is called once
 * per bit until v23_rts goes off; V23_HANG_MS more of mark, the carrier
 * fades out over V23_FADE_MS, and our receiver stays clamped to mark for
 * V23_CLAMP_MS after it (8.5 i), optional; shorter than its 150 ms, see
 * v23.c).
 *
 * Data: start-stop characters on the line, 8 data bits and one stop bit (a
 * Minitel's 7 bits with even parity cross the same way, the parity as the
 * top bit); each received character goes to putbit as its 10 start-stop
 * bits, as V.21's do. Fixed point, one sample in, one out, 8000 samples/s,
 * no allocation. */
#ifndef V90D_MODEM_V23_H
#define V90D_MODEM_V23_H
#include <stdint.h>
#include "v21.h"
#include "async.h"

#define V23_FS 8000
/* the forward channel's space in mode 1 (mode 2's tones: v21.h, V23H_*) */
#define V23H1_SPACE 1700

/* ---- the receiver's FSK correlator: V.21's (modem/v21.c) with a window
 * up to one bit of the 75 baud channel (8000 / 75 = 107 samples) ---- */
#define V23_MAXWIN 107
typedef struct {
    uint32_t pmark, pspace, dmark, dspace;
    int32_t  win, wpos;
    int32_t  mi[V23_MAXWIN], mq[V23_MAXWIN], si[V23_MAXWIN], sq[V23_MAXWIN];
    int32_t  smi, smq, ssi, ssq;
    int64_t  energy;          /* mark + space correlator power of the last sample */
} v23dem_t;
void    v23dem_init(v23dem_t *d, int f_mark, int f_space, int baud);
/* one sample in; the line level, 1 mark, 0 space */
int     v23dem_tick(v23dem_t *d, int16_t x);
/* d->energy of a tone of peak amplitude amp on mark or space */
int64_t v23dem_energy_of(const v23dem_t *d, int amp);

/* ---- one end ---- */
enum { V23_SEND_FWD, V23_SEND_BWD, V23_HALF };
enum { V23_START_MARK, V23_START_LISTEN };

/* states */
enum { V23S_LISTEN, V23S_MARK, V23S_DATA, V23S_FAILED };
/* half duplex: where our turn is */
enum { V23T_QUIET, V23T_PREAMBLE, V23T_SEND, V23T_HANG, V23T_FADE };
/* why it ended (v23_t.end) */
enum { V23_END_NONE, V23_END_NO_CARRIER, V23_END_LOST };

typedef int  (*v23_getbit_fn)(void *user);
typedef void (*v23_putbit_fn)(void *user, int bit);

typedef struct {
    int           plan;      /* V23_SEND_FWD, V23_SEND_BWD, V23_HALF */
    int           start;     /* V23_START_MARK or V23_START_LISTEN (asymmetric) */
    int           answering; /* half duplex: the answering end defers at a turn */
    int           mode1;     /* the forward channel in mode 1 (600 baud, 1300 / 1700 Hz) */
    int           amp;       /* transmit peak amplitude */
    int32_t       wait;      /* samples to wait for the far carrier before V23_END_NO_CARRIER */
    v23_getbit_fn getbit;
    v23_putbit_fn putbit;
    void         *user;
} v23_cfg;

typedef struct {
    v23_cfg    cfg;
    int        state, turn, end;
    int        connected;
    int        tx_bps, rx_bps;     /* once connected */
    int        rts;                /* half duplex: circuit 105 */
    int        fbit;
    int        lv;                 /* the last three line levels, for their median */
    int32_t    t;                  /* samples in this state (saturates) */
    int32_t    held;               /* samples the far carrier has been there at mark */
    int32_t    mark_run;           /* samples at mark with energy over the off threshold */
    int32_t    cd_on, cd_off;      /* samples the energy has been above / below the detector's
                                      thresholds (far carrier: carrier) */
    int        carrier;            /* the far carrier is there (circuit 109) */
    int32_t    turn_t, quiet, since_own;
    int64_t    th_on, th_off;      /* the detector's thresholds (hysteresis) */
    v21mod_t   mod;
    v23dem_t   dem;
    arx_t      uart;
    int16_t    bpf[128]; int bpos;
    const int16_t *taps;
} v23_t;

void    v23_init(v23_t *v, const v23_cfg *cfg);
int16_t v23_tick(v23_t *v, int16_t rx);
/* half duplex: request to send (circuit 105), 1 on, 0 off */
void    v23_rts(v23_t *v, int on);
/* half duplex: 0 nobody sends, 1 our carrier is up (our turn: preamble,
 * data, hang or fade), 2 the far carrier is heard */
int     v23_turn(const v23_t *v);

#endif
