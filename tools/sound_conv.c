/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* One sound for the FM-1, ready: a FLAC through dice/conv.c (the pipeline the firmware used to run itself: mono,
 * 22.05 kHz, the silence before it gone, at most the lane's length, its peak at the lane's level, IMA ADPCM) into a
 * .dice file (dice/sounds.h: a 48-byte header, then the ADPCM data).
 *   sound_conv IN.flac OUT.dice LANE MAXN LEVEL NAME SOURCE      prints the samples kept
 * tools/make_sounds.py runs it for every sound (ffmpeg makes the FLAC from whatever the source has). */
#define PLAT_HOST 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../dice/dice.h"
#include "../dice/sounds.h"
#include "../dice/conv.c"

typedef struct {
    const uint8_t *p;
    size_t n, at;
} mem_t;
static int mem_rd(void *ctx, void *buf, unsigned n)
{
    mem_t *m = ctx;
    if (n > m->n - m->at)
        n = (unsigned)(m->n - m->at);
    memcpy(buf, m->p + m->at, n);
    m->at += n;
    return (int)n;
}

int main(int argc, char **argv)
{
    static uint8_t buf[1 << 24];
    snd_hdr_t h;
    snd_t s;
    char why[32] = "";
    mem_t m = {buf, 0, 0};
    FILE *f;
    if (argc != 8) {
        fprintf(stderr, "sound_conv IN.flac OUT.dice LANE MAXN LEVEL NAME SOURCE\n");
        return 2;
    }
    f = fopen(argv[1], "rb");
    if (!f) {
        fprintf(stderr, "%s: can't open\n", argv[1]);
        return 1;
    }
    m.n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (conv_flac(mem_rd, &m, (uint32_t)atoi(argv[4]), atoi(argv[5]), &s, why, sizeof why)) {
        fprintf(stderr, "%s: %s\n", argv[1], why);
        return 1;
    }
    memset(&h, 0, sizeof h);
    memcpy(h.magic, SND_MAGIC, 4);
    h.version = SND_VERSION;
    h.lane = (uint8_t)atoi(argv[3]);
    h.n = s.n;
    strncpy(h.name, argv[6], sizeof h.name - 1);
    strncpy(h.src, argv[7], sizeof h.src - 1);
    f = fopen(argv[2], "wb");
    if (!f || fwrite(&h, sizeof h, 1, f) != 1 || fwrite(s.d, 1, (s.n + 1u) / 2u, f) != (s.n + 1u) / 2u) {
        fprintf(stderr, "%s: can't write\n", argv[2]);
        return 1;
    }
    fclose(f);
    printf("%u\n", (unsigned)s.n);
    free(s.d);
    return 0;
}
