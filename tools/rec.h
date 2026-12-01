/* The recording format of v90m-replay and the scanners (tools/README.md),
 * read in one place: blocks of 80 samples, 80 octets heard then 80 sent
 * (G.711 of the line's law); or "V90DLIN1", then blocks of 80 16-bit
 * little-endian linear samples heard and 80 octets sent. Header only: each
 * tool includes it once. */
#ifndef V90D_TOOLS_REC_H
#define V90D_TOOLS_REC_H
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "../v90/v90_pcm.h"

/* d: the first block; n: samples; bs: a block's octets; txo: where its
 * sent octets start; lin: heard as 16-bit linear */
typedef struct { const uint8_t *d; long n, bs, txo; int lin; } rec_t;

/* the file at path into buf (size octets), a warning on stderr, as `tool`,
 * when it is longer; its length, or -1 when it cannot be opened */
static inline long rec_read(const char *tool, const char *path, uint8_t *buf, size_t size)
{
    FILE *f = fopen(path, "rb");
    long len;
    if (!f) return -1;
    len = (long)fread(buf, 1, size, f);
    if (len == (long)size && fgetc(f) != EOF)
        fprintf(stderr, "%s: %s is longer than the %ld octets read; the rest is left out\n", tool, path, len);
    fclose(f);
    return len;
}

/* r over the len octets read into buf */
static inline void rec_open(rec_t *r, const uint8_t *buf, long len)
{
    memset(r, 0, sizeof *r);
    r->d = buf; r->bs = 160; r->txo = 80;
    if (len >= 8 && !memcmp(buf, "V90DLIN1", 8)) { r->lin = 1; r->bs = 240; r->txo = 160; r->d = buf + 8; len -= 8; }
    r->n = len / r->bs * 80;
}

/* sample i: the octet sent; the octet heard (companded recordings); the
 * linear sample heard (linear recordings); the linear sample heard of
 * either (alaw: the law of a companded one) */
static inline uint8_t rec_sent(const rec_t *r, long i) { return r->d[(i / 80) * r->bs + r->txo + i % 80]; }
static inline uint8_t rec_heard_octet(const rec_t *r, long i) { return r->d[(i / 80) * r->bs + i % 80]; }
static inline int16_t rec_heard_lin(const rec_t *r, long i)
{
    const uint8_t *q = r->d + (i / 80) * r->bs + 2 * (i % 80);
    return (int16_t)(uint16_t)(q[0] | (q[1] << 8));
}
static inline int16_t rec_heard(const rec_t *r, long i, int alaw)
{
    return r->lin ? rec_heard_lin(r, i) : (int16_t)v90_octet_linear(alaw, rec_heard_octet(r, i));
}

/* a silent octet of the law (either sign) */
static inline int rec_silent(int alaw, uint8_t c) { return alaw ? (c & 0x7F) == 0x55 : (c & 0x7F) == 0x7F; }

/* the answer tone sent: the first sound after 200 ms of silence, more than
 * a second into the recording; -1: none */
static inline long rec_answer(const rec_t *r, int alaw)
{
    long i, run = 0;
    for (i = 0; i < r->n; i++) {
        if (rec_silent(alaw, rec_sent(r, i))) run++;
        else { if (run >= 1590 && run <= 1612 && i > 8000) return i; run = 0; }
    }
    return -1;
}

#endif
