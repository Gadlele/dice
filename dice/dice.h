/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* What app.c (the sound, the sequencer, the screen) and net.c (the downloads, in their own task) share. Plain C
 * types only: net.c is built apart, against lwIP's headers. */
#pragma once
#include <stdint.h>

#define NLANE 8
#define LANE_RATE 22050u                 /* a lane's sound: 22.05 kHz, IMA ADPCM */

typedef struct {                         /* IMA ADPCM, 4 bits, low nibble first, from predictor 0 and index 0 */
    uint8_t *d;                          /* from the heap (net.c's task allocates and frees it) */
    uint32_t n;                          /* samples */
} snd_t;

/* conv.c (tools/sound_conv.c and the tests; the firmware takes its sounds ready-made): one sound from a FLAC stream. rd reads up to n bytes (> 0 read, 0 the end, < 0 an error); the sound
 * starts 5 ms before the first sample over the threshold, lasts maxn samples at most (a fade where it is cut), and
 * peaks at level / 256 of 28000 (room for ADPCM's overshoot). 0 = out filled; else why says why */
typedef int (*conv_rd)(void *ctx, void *buf, unsigned n);
int conv_flac(conv_rd rd, void *ctx, uint32_t maxn, int32_t level, snd_t *out, char *why, unsigned whylen);

/* net.c: load lanes in their own task: the index first (each lane's count), then a sound for each lane asked for,
 * ready-made (sounds.h); the results come back through app.c's dice_* below */
typedef struct {
    uint32_t pick;                       /* a random number: which sound (snd_pick) */
    int16_t prev;                        /* the sound the lane has, -1 none (not that one again) */
    uint32_t maxn;                       /* the lane's longest sound */
} load_t;
int net_load(uint32_t mask, const load_t *what);   /* 0 = started; -1 busy */
int net_busy(void);

/* app.c, called from net.c's task */
void dice_index(const uint16_t counts[NLANE]);     /* the index came: each lane's count */
void dice_loading(int lane);                       /* lane's download starts */
void dice_got(int lane, snd_t s, int num, const char *name, const char *src, uint32_t ms, uint32_t bytes);
                                                   /* its sound (app.c owns it from now on): number num, its name */
void dice_failed(int lane, const char *why);
void dice_done(uint32_t ms);                       /* the whole load */
int dice_take_old(snd_t *s);                       /* a sound the render let go of, to free; 0 = none */
