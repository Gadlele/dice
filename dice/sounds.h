/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* DICE's sounds, ready for the FM-1 (tools/make_sounds.py makes them; the "sounds" branch of the repository holds
 * them, raw.githubusercontent.com serves them):
 *   index.txt               "DICE SOUNDS 1", then a line a lane: its folder and how many sounds it has
 *   <folder>/<NNNN>.dice    sound NNNN of that lane (0000 ..): snd_hdr_t, then (n + 1) / 2 bytes of IMA ADPCM
 *                           (4 bits, low nibble first, from predictor 0 and index 0) at 22.05 kHz
 * A little-endian header, as the FM-1 and the computers that make the files are. */
#pragma once
#include <stdint.h>

#define SND_MAGIC "DICE"
#define SND_VERSION 1
#define SND_INDEX_MAGIC "DICE SOUNDS 1"
typedef struct {
    char magic[4];                       /* "DICE" */
    uint8_t version;                     /* 1 */
    uint8_t lane;                        /* 0..7: KICK SNARE CLAP HATC HATO TOM PERC CYM */
    uint8_t rsv[2];
    uint32_t n;                          /* samples */
    char name[24];                       /* its name in its source, NUL-padded */
    char src[12];                        /* the source, short ("sample-pi", "vcsl" ..) */
} snd_hdr_t;
_Static_assert(sizeof(snd_hdr_t) == 48, "snd_hdr_t: 48 bytes");

static const char *const SND_DIR[8] = {"kick", "snare", "clap", "hatc", "hato", "tom", "perc", "cym"};

#define SND_PATH "/Gadlele/dice/sounds/"     /* on raw.githubusercontent.com */
#define SND_INDEX_MAX 256u                   /* the index's bytes at most */

/* the index's text (n bytes) -> each lane's count; 0 = good */
static inline int snd_index_parse(const char *t, unsigned n, uint16_t counts[8])
{
    unsigned i = 0, l, k;
    const char *m = SND_INDEX_MAGIC;
    for (k = 0; m[k]; k++)
        if (i >= n || t[i++] != m[k])
            return -1;
    for (l = 0; l < 8u; l++) {
        uint32_t v = 0;
        const char *d = SND_DIR[l];
        while (i < n && (t[i] == '\n' || t[i] == '\r' || t[i] == ' '))
            i++;
        for (k = 0; d[k]; k++)
            if (i >= n || t[i++] != d[k])
                return -1;
        if (i >= n || t[i++] != ' ')
            return -1;
        if (i >= n || t[i] < '0' || t[i] > '9')
            return -1;
        while (i < n && t[i] >= '0' && t[i] <= '9')
            v = v * 10u + (uint32_t)(t[i++] - '0');
        counts[l] = (uint16_t)(v > 9999u ? 9999u : v);
    }
    return 0;
}
/* which sound of a lane of count: from a random pick, not the one it has (prev, -1 none) when there is another */
static inline int snd_pick(uint32_t pick, int prev, unsigned count)
{
    int k;
    if (!count)
        return -1;
    k = (int)(pick % count);
    if (k == prev && count > 1u)
        k = (k + 1 + (int)((pick >> 16) % (count - 1u))) % (int)count;
    return k;
}
/* its path: SND_PATH <folder>/<NNNN>.dice (buf: 48 bytes at least) */
static inline void snd_path(char *buf, unsigned lane, int k)
{
    const char *a = SND_PATH, *d = SND_DIR[lane & 7u];
    while (*a)
        *buf++ = *a++;
    while (*d)
        *buf++ = *d++;
    *buf++ = '/';
    *buf++ = (char)('0' + k / 1000 % 10);
    *buf++ = (char)('0' + k / 100 % 10);
    *buf++ = (char)('0' + k / 10 % 10);
    *buf++ = (char)('0' + k % 10);
    a = ".dice";
    while (*a)
        *buf++ = *a++;
    *buf = 0;
}
/* a header as it came (len: the file's bytes): its lane's, no longer than maxn, as long as its data; 0 = good */
static inline int snd_check(const snd_hdr_t *h, unsigned lane, uint32_t maxn, uint32_t len)
{
    if (h->magic[0] != 'D' || h->magic[1] != 'I' || h->magic[2] != 'C' || h->magic[3] != 'E' || h->version != SND_VERSION)
        return -1;
    if (h->lane != lane || !h->n || h->n > maxn || len != sizeof *h + (h->n + 1u) / 2u)
        return -1;
    return 0;
}
