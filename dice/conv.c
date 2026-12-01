/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* A FLAC stream to a lane's sound (dice.h): dr_flac decodes it as it arrives, the channels are mixed to mono and
 * halved to 22.05 kHz (the pairs averaged), the silence before the sound goes, the length is cut to the lane's
 * (a fade where it is cut), the peak is set to the lane's level, and IMA ADPCM keeps it at 4 bits a sample.
 * Built into net.c on the FM-1 and into app.c on the host. */
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_CRC
#define DR_FLAC_NO_SIMD
#define DR_FLAC_NO_WCHAR
#define DR_FLAC_BUFFER_SIZE 1024        /* its read cache: 1 KB, not 4 (it is copied onto the 8 KiB task stack at the open) */
#ifndef PLAT_HOST
extern void *malloc(unsigned long n);
extern void *realloc(void *p, unsigned long n);
extern void free(void *p);
#define DRFLAC_MALLOC(sz) malloc(sz)
#define DRFLAC_REALLOC(p, sz) realloc((p), (sz))
#define DRFLAC_FREE(p) free(p)
#endif
#define DRFLAC_ASSERT(e) ((void)0)
#include "third_party/dr_flac/dr_flac.h"

typedef struct {
    conv_rd rd;
    void *ctx;
    int err;
} conv_src_t;

static size_t conv_read(void *u, void *buf, size_t n)
{
    conv_src_t *s = u;
    size_t got = 0;
    while (got < n && !s->err) {
        int r = s->rd(s->ctx, (char *)buf + got, (unsigned)(n - got));
        if (r < 0)
            s->err = 1;
        if (r <= 0)
            break;
        got += (size_t)r;
    }
    return got;
}
/* a stream: only forward from here, by reading */
static drflac_bool32 conv_seek(void *u, int off, drflac_seek_origin o)
{
    char b[64];
    if (o != DRFLAC_SEEK_CUR || off < 0)
        return DRFLAC_FALSE;
    while (off > 0) {
        size_t k = conv_read(u, b, off < (int)sizeof b ? (size_t)off : sizeof b);
        if (!k)
            return DRFLAC_FALSE;
        off -= (int)k;
    }
    return DRFLAC_TRUE;
}

static const int16_t IMA_STEP[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
    118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876,
    963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086,
    29794, 32767};
static const int8_t IMA_IDX[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

static void ima_encode(const int16_t *s, uint32_t n, uint8_t *out)
{
    int32_t pred = 0, idx = 0;
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t step = IMA_STEP[idx], diff = s[i] - pred, vd = step >> 3, code = 0;
        if (diff < 0) {
            code = 8;
            diff = -diff;
        }
        if (diff >= step) { code |= 4; diff -= step; vd += step; }
        if (diff >= step >> 1) { code |= 2; diff -= step >> 1; vd += step >> 1; }
        if (diff >= step >> 2) { code |= 1; vd += step >> 2; }
        pred = code & 8 ? pred - vd : pred + vd;
        pred = pred < -32768 ? -32768 : pred > 32767 ? 32767 : pred;
        idx += IMA_IDX[code & 7];
        idx = idx < 0 ? 0 : idx > 88 ? 88 : idx;
        if (i & 1u)
            out[i >> 1] |= (uint8_t)(code << 4);
        else
            out[i >> 1] = (uint8_t)code;
    }
}

static void conv_why(char *why, unsigned len, const char *s)
{
    unsigned i;
    for (i = 0; why && i + 1u < len && s[i]; i++)
        why[i] = s[i];
    if (why && len)
        why[i] = 0;
}

#define CONV_CHUNK 256u                  /* frames decoded at a time */
#define CONV_PRE 110u                    /* 5 ms kept before the sound */
#define CONV_THRESH 330                  /* 1 % of full scale: where the sound starts */

__attribute__((noinline)) int conv_flac(conv_rd rd, void *ctx, uint32_t maxn, int32_t level, snd_t *out, char *why, unsigned whylen)
{
    static int16_t pcm[CONV_CHUNK * 2];  /* (static: the task's stack is 8 KiB) */
    int16_t ring[CONV_PRE], *tmp;
    conv_src_t src = {rd, ctx, 0};
    drflac *f;
    uint32_t n = 0, ri = 0, rn = 0, step, phase = 0, i, fade, cut = 0;
    int32_t acc = 0, peak = 1, started = 0;
    out->d = 0;
    out->n = 0;
    f = drflac_open(conv_read, conv_seek, 0, &src, 0);
    if (!f) {
        conv_why(why, whylen, src.err ? "download cut" : "not flac");
        return -1;
    }
    if (f->channels < 1 || f->channels > 2 || f->sampleRate < 22050u) {
        drflac_close(f);
        conv_why(why, whylen, "format");
        return -1;
    }
    step = (f->sampleRate + 11025u) / 22050u;   /* 44.1 kHz: pairs; 48 kHz too (a little high) */
    tmp = malloc(maxn * 2u);
    if (!tmp) {
        drflac_close(f);
        conv_why(why, whylen, "no memory");
        return -1;
    }
    while (n < maxn) {
        uint32_t got = (uint32_t)drflac_read_pcm_frames_s16(f, CONV_CHUNK, pcm);
        if (!got)
            break;
        for (i = 0; i < got && n < maxn; i++) {
            int32_t x = f->channels == 2 ? (pcm[2 * i] + pcm[2 * i + 1]) / 2 : pcm[i];
            acc += x;
            if (++phase < step)
                continue;
            x = acc / (int32_t)step;
            acc = 0;
            phase = 0;
            if (!started) {              /* before the sound: the last 5 ms, in a ring */
                if (x > CONV_THRESH || x < -CONV_THRESH) {
                    uint32_t k;
                    started = 1;
                    for (k = 0; k < rn; k++)
                        tmp[n++] = ring[(ri + CONV_PRE - rn + k) % CONV_PRE];
                } else {
                    ring[ri] = (int16_t)x;
                    ri = (ri + 1u) % CONV_PRE;
                    if (rn < CONV_PRE)
                        rn++;
                    continue;
                }
            }
            if (n < maxn)
                tmp[n++] = (int16_t)x;
        }
        if (n >= maxn)
            cut = 1;
    }
    drflac_close(f);
    if (!n) {
        free(tmp);
        conv_why(why, whylen, src.err ? "download cut" : "silent");
        return -1;
    }
    /* the end: a fade where it was cut (up to 60 ms, a third of it at most), else 2 ms */
    fade = cut ? (n / 3u < 1323u ? n / 3u : 1323u) : (n / 2u < 44u ? n / 2u : 44u);
    for (i = 0; i < fade; i++) {
        int32_t g = (int32_t)(i * 256u / fade);
        tmp[n - 1u - i] = (int16_t)(tmp[n - 1u - i] * g * g / 65536);
    }
    for (i = 0; i < n; i++)
        if (tmp[i] > peak || -tmp[i] > peak)
            peak = tmp[i] < 0 ? -tmp[i] : tmp[i];
    for (i = 0; i < n; i++)
        tmp[i] = (int16_t)((int32_t)tmp[i] * 28000 / peak * level / 256);
    out->d = malloc((n + 1u) / 2u);
    if (!out->d) {
        free(tmp);
        conv_why(why, whylen, "no memory");
        return -1;
    }
    ima_encode(tmp, n, out->d);
    out->n = n;
    free(tmp);
    return 0;
}
