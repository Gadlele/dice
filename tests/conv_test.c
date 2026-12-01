/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* conv.c on the computer: every FLAC named on the command line through conv_flac, as the FM-1 would get it (in
 * pieces of a few hundred bytes), checked (a sound, its length, its peak after decoding), and the last one written
 * as a WAV at 22.05 kHz when OUT.wav is given first.   conv_test [-o OUT.wav] [-n MAXN] FILE.flac ... */
#define PLAT_HOST 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../dice/dice.h"
#include "../dice/conv.c"

typedef struct { const uint8_t *p; size_t n, at; } mem_t;
static int mem_rd(void *ctx, void *buf, unsigned n)
{
    mem_t *m = ctx;
    size_t k = n < 300u ? n : 300u;                       /* small pieces, as TLS records would come */
    if (k > m->n - m->at)
        k = m->n - m->at;
    memcpy(buf, m->p + m->at, k);
    m->at += k;
    return (int)k;
}
static void ima_decode(const snd_t *s, int16_t *o)
{
    int32_t pred = 0, idx = 0;
    uint32_t i;
    for (i = 0; i < s->n; i++) {
        int32_t code = i & 1u ? s->d[i >> 1] >> 4 : s->d[i >> 1] & 15, step = IMA_STEP[idx], vd = step >> 3;
        if (code & 4) vd += step;
        if (code & 2) vd += step >> 1;
        if (code & 1) vd += step >> 2;
        pred = code & 8 ? pred - vd : pred + vd;
        pred = pred < -32768 ? -32768 : pred > 32767 ? 32767 : pred;
        idx += IMA_IDX[code & 7];
        idx = idx < 0 ? 0 : idx > 88 ? 88 : idx;
        o[i] = (int16_t)pred;
    }
}
static void wav(const char *path, const int16_t *x, uint32_t n)
{
    FILE *f = fopen(path, "wb");
    uint32_t h[11] = {0x46464952, 36 + n * 2, 0x45564157, 0x20746d66, 16, 0x00010001, 22050, 44100, 0x00100002,
                      0x61746164, n * 2};
    fwrite(h, 4, 11, f);
    fwrite(x, 2, n, f);
    fclose(f);
}
int main(int argc, char **argv)
{
    const char *out = 0;
    uint32_t maxn = 11025, fails = 0, files = 0;
    int a;
    for (a = 1; a < argc; a++) {
        FILE *f;
        mem_t m = {0, 0, 0};
        snd_t s;
        char why[32] = "";
        int16_t *pcm;
        int32_t pk = 0;
        uint32_t i;
        if (!strcmp(argv[a], "-o") && a + 1 < argc) { out = argv[++a]; continue; }
        if (!strcmp(argv[a], "-n") && a + 1 < argc) { maxn = (uint32_t)atoi(argv[++a]); continue; }
        f = fopen(argv[a], "rb");
        if (!f) { printf("FAIL %s: can't open\n", argv[a]); fails++; continue; }
        fseek(f, 0, SEEK_END);
        m.n = (size_t)ftell(f);
        fseek(f, 0, SEEK_SET);
        m.p = malloc(m.n);
        fread((void *)m.p, 1, m.n, f);
        fclose(f);
        files++;
        if (conv_flac(mem_rd, &m, maxn, 256, &s, why, sizeof why)) {
            printf("FAIL %s: %s\n", argv[a], why);
            fails++;
            continue;
        }
        pcm = malloc(s.n * 2u);
        ima_decode(&s, pcm);
        for (i = 0; i < s.n; i++)
            if (abs(pcm[i]) > pk) pk = abs(pcm[i]);
        if (s.n > maxn || pk < 18000 || pk > 32767) { printf("FAIL %s: n %u peak %d\n", argv[a], s.n, pk); fails++; }
        else printf("  ok %-45s %5u samples %4.2f s  %5u B  peak %d\n", argv[a], s.n, s.n / 22050.0, (s.n + 1) / 2, pk);
        if (out) wav(out, pcm, s.n);
        free(pcm);
        free(s.d);
        free((void *)m.p);
    }
    printf("%u files, %u failed\n", files, fails);
    return fails != 0;
}
