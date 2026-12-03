/* A packet bearer's faults through whole data-mode runs: each modulation
 * (V.32bis, V.22bis, V.34, V.90) between two of this library's modems,
 * each named profile of sim/impair on both directions (the B -> A side 3 s
 * behind), data both ways checked (test/bearerrun.h):
 *   clean, loss, late, dup       the reference; lost packets (comfort noise
 *                                in their place); a 20 ms underrun with the
 *                                late packet played after; a packet twice;
 *                                each every 15 s
 *   drift+100, drift-100         a sample dropped or repeated every 1.25 s
 *   ht802v2                      Grandstream HT802v2: a clock jerk (its
 *                                hourly SNTP sync) and a packet lost (its RTP
 *                                sequence wrap), the events brought into the run
 *   audiocodes                   lateness spikes re-timed over 35 ms, the echo
 *                                moving with them
 * 60 s of data mode each (TEST_SHORT: three profiles); the first
 * events 15 s into the call. Each run prints whether the call stayed up, its
 * restarts and what share of the data arrived right; the check is that it
 * stays up, but where the list below says it is lost today (XLOST,
 * docs/limits.md "A packet bearer's faults").
 *
 * -DBEARER_SOAK (`make bearer-soak`): 900 s of data each, the HT802v2
 * events at their own times (the SNTP jerk 300 s into the call, the
 * sequence wrap at 655.36 s, as for a stream starting at sequence 0), all
 * profiles; it reports, and fails only if the clean line does not hold.
 * Not part of make check. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "bearerrun.h"

/* the runs lost today: modulation/profile. V.90/loss came off in 0.8.0
 * (line E2: the calling receiver holds through comfort noise); V.90/late
 * and V.90/dup shift the PCM stream by a packet (E11); V.34/drift+100 came
 * off with 3429 (0.8.0 F19: up at 14400 / 12000, 22.7 % delivered right,
 * where at 3200 no data mode came); V.32bis/drift+100 came off with its
 * rate renegotiation (0.9.0: up at 9600, 83.8 % delivered right, where it
 * retrained three times and was lost after 31 s) */
static const char *const XLOST[] = {
    "V.90/late", "V.90/dup", "V.90/drift+100", "V.90/drift-100",
};

static inline int is_xlost(const char *key)
{
    size_t i;
    for (i = 0; i < sizeof XLOST / sizeof XLOST[0]; i++) if (XLOST[i] && !strcmp(XLOST[i], key)) return 1;
    return 0;
}

int main(void)
{
#ifdef BEARER_SOAK
    static const char *const PROF[] = { "clean", "loss", "late", "dup", "drift+100", "drift-100",
                                        "ht802v2-sntp", "ht802v2-wrap", "audiocodes" };
    const double secs = 900;
#elif defined(TEST_SHORT)
    static const char *const PROF[] = { "loss", "drift+100", "ht802v2" };
    const double secs = 60;
#else
    static const char *const PROF[] = { "clean", "loss", "late", "dup", "drift+100", "drift-100", "ht802v2", "audiocodes" };
    const double secs = 60;
#endif
    int mi;
    size_t pi;
    printf("bearer: a packet bearer's faults through %.0f s of data mode, both directions\n", secs);
    for (mi = 0; mi < BR_NMODS; mi++)
        for (pi = 0; pi < sizeof PROF / sizeof PROF[0]; pi++) {
            br_res_t r;
            char key[64];
            long first = 8000L * 15;
#ifdef BEARER_SOAK
            if (!strcmp(PROF[pi], "ht802v2-sntp")) first = 8000L * 300;
            if (!strcmp(PROF[pi], "ht802v2-wrap")) first = 65536L * 80;
#endif
            if (br_run(&BR_MODS[mi], PROF[pi], 0, first, secs, &r)) { CHECK(0); continue; }
            br_print(&BR_MODS[mi], PROF[pi], &r);
            snprintf(key, sizeof key, "%s/%s", BR_MODS[mi].name, PROF[pi]);
#ifndef BEARER_SOAK
            if (is_xlost(key)) {
                int up = r.data && r.up;
                printf("      (%s)\n", up ? "UNEXPECTEDLY UP: take it off XLOST" : "lost, as expected today");
                CHECK(!up);
            } else { CHECK(r.data); CHECK(r.up); }
#else
            /* the soak reports; only the clean line must hold */
            if (!strcmp(PROF[pi], "clean")) { CHECK(r.data); CHECK(r.up); }
#endif
        }
    T_REPORT("bearer");
}
