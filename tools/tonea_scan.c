/* tonea-scan: x2d's data-mode Tone A detector (modem/tonedet, TONEDET_2400:
 * the client's retrain, spec X1) over a whole recording, for the false-
 * detection evidence of 0.8.0 Task 7 (Review Focus 1). Only through
 * tools/replay-proof.sh scan.
 *
 *   tonea-scan [-a] [-x] [-g [-s SENT]] FILE
 *
 * FILE: as v90m-replay reads it (its heard side scanned: what the answerer
 * heard, the client's signal; its sent side watched), or with -g a bare
 * one-direction G.711 file (a Gough channel), -s the other direction's.
 * -a: A-law; -x: the sides swapped (the answerer's own signal scanned).
 * Prints each run of 2 blocks or more (10 ms each) with the tone
 * on, its start and length, "FIRES" when it reaches TONEDET_BLOCKS (x2d
 * would take it for a retrain), and "echo" when the answerer was sending
 * Tone A itself within the 640 ms before it began and while it lasted (its
 * own Phase 2 or retrain tone coming back: before x2d's data mode, where
 * the detector does not run). Then the totals; "fires" counts runs that
 * reached TONEDET_BLOCKS and are not echo. Exits 0, 2 on a file it cannot
 * read. Host tool, not installed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../modem/tonedet.h"
#include "../v90/v90_pcm.h"
#include "rec.h"

static uint8_t file[(24 << 20) + 64], sent[(24 << 20) + 64];
#define ECHO_WIN 5120           /* 640 ms */

int main(int argc, char **argv)
{
    int alaw = 0, bare = 0, swap = 0, i, longest = 0, fires = 0, echoes = 0, runs = 0, prev = 0, echo = 0;
    long len, slen = 0, n, k, run_at = 0, s_on = -ECHO_WIN - 1;
    const char *sname = NULL;
    rec_t r;
    tonedet_t td, ts;
    for (i = 1; i < argc - 1; i++) {
        if (!strcmp(argv[i], "-a")) alaw = 1;
        else if (!strcmp(argv[i], "-g")) bare = 1;
        else if (!strcmp(argv[i], "-s") && i + 2 < argc) sname = argv[++i];
        else if (!strcmp(argv[i], "-x")) swap = 1;
        else break;
    }
    if (i != argc - 1 || (sname && !bare)) { fprintf(stderr, "usage: tonea-scan [-a] [-g [-s SENT]] FILE\n"); return 2; }
    len = rec_read("tonea-scan", argv[i], file, sizeof file);
    if (len < 0) { fprintf(stderr, "tonea-scan: cannot read %s\n", argv[i]); return 2; }
    if (sname && (slen = rec_read("tonea-scan", sname, sent, sizeof sent)) < 0) {
        fprintf(stderr, "tonea-scan: cannot read %s\n", sname); return 2;
    }
    if (!bare) rec_open(&r, file, len);
    n = bare ? len : r.n;
    tonedet_init(&td, TONEDET_2400); tonedet_init(&ts, TONEDET_2400);
    for (k = 0; k < n; k++) {
        int16_t x = bare ? (int16_t)v90_octet_linear(alaw, file[k]) : rec_heard(&r, k, alaw);
        int have_s = !bare || k < slen;
        int16_t y = !have_s ? 0 : bare ? (int16_t)v90_octet_linear(alaw, sent[k]) : (int16_t)v90_octet_linear(alaw, rec_sent(&r, k));
        if (swap) { int16_t z = x; x = y; y = z; }
        (void)tonedet_tick(&td, x);
        (void)tonedet_tick(&ts, y);
        if (ts.blocks > 0) s_on = k;
        if (td.blocks > prev && prev == 0) { run_at = k; echo = k - s_on <= ECHO_WIN; }
        if (td.blocks > 0 && k - s_on > ECHO_WIN) echo = 0;
        if (td.blocks == 0 && prev >= 2) {
            runs++;
            printf("  run at %ld (%.3f s): %d blocks%s%s\n", run_at, run_at / 8000.0, prev,
                   prev >= TONEDET_BLOCKS ? " FIRES" : "", echo ? " (echo)" : "");
            if (prev >= TONEDET_BLOCKS) { if (echo) echoes++; else fires++; }
        }
        if (td.blocks > longest) longest = td.blocks;
        prev = td.blocks;
    }
    if (prev >= 2) {
        runs++;
        printf("  run at %ld (%.3f s): %d blocks to the end%s%s\n", run_at, run_at / 8000.0, prev,
               prev >= TONEDET_BLOCKS ? " FIRES" : "", echo ? " (echo)" : "");
        if (prev >= TONEDET_BLOCKS) { if (echo) echoes++; else fires++; }
    }
    printf("tonea-scan: %ld samples, %d runs of 2 blocks or more, longest %d blocks, echo %d, fires %d\n", n, runs, longest,
           echoes, fires);
    return 0;
}
