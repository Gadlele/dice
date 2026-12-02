/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors; the WiFi pages are COSMOS PROBE's (the COSMOS contributors); the
 * pattern generator follows Fantasma 2.0's (Gadlele, after JIANT's EUCLID and MUTATE) */
/* DICE (app.h). Part of the unity build (device/unity.c), after the platform: gfx.c is in scope.
 *
 * The panel:
 *   white keys   the 16 steps of the page shown, for the lane picked: a step on or off
 *   black keys   the first eight pick a lane (and play its sound)
 *   OCT- OCT+    the page of 16 steps (1..4: 64 steps)
 *   SELECT       the lane, too
 *   PRESET       the tempo (50..220 BPM), on every page
 *   KNOB1 KNOB2  the swing (50..75 %), the steps in the pattern (1..64)
 *   KNOB3 KNOB4  the distortion (DIST), the delay's send       ALGORITHM  the delay's time (1/16 1/8 1/8. 1/4)
 *   PLAY         start, stop
 *   REC          the dice: every lane not locked gets a new sound
 *   ARP          a new sound for the lane picked (locked or not)
 *   SAVE         lock the lane picked: the dice leaves it
 *   HOME         clear the lane's steps
 *   FX (held)    PUNCH-IN (fx.c): the white keys hold effects, black keys 1..8 mute lanes, the knobs are macros
 *   SEQ          the PATTERN page (Fantasma 2.0's generator): EUCLID and MUTATE, EDIT the pattern dice, ENV back;
 *                OCT- / OCT+ the page there too, the whole pattern drawn small
 *   SEL          the WiFi networks (and the password)      GLO  WiFi on or off
 * The keys light the lane's steps on the page; the step playing blinks.
 *
 * The sound: a voice a lane, its IMA ADPCM at 22.05 kHz decoded as it plays and drawn out to 44.1 kHz (each
 * sample, then the halfway point to the next), at its step's level; the closed hat chokes the open one. The mix
 * goes through fx.c (the distortion, the delay, PUNCH-IN), then MASTER. The sequencer counts samples in the render, so
 * it keeps time to the sample whatever the screen does. New sounds come from net.c's task: a lane's next sound
 * waits in pend until the render takes it at a block's start (and lets the old one go to old, for that task to
 * free): neither side waits on the other. */
#ifdef PLAT_HOST
#include <string.h>                      /* (the device has memset and memcpy from felucca-bsp's libc.c) */
#endif
#include "dice.h"
#include "fastmath.h"
#ifndef PLAT_HOST
extern void *malloc(unsigned long n);
extern void free(void *p);
#endif
extern uint32_t shim_heap_used, shim_heap_peak;   /* (the platform's heap: WiFi's, the sounds', the effects') */
extern const uint32_t shim_heap_size;

/* ---- the lanes. Their sounds are ready-made (sounds.h), each lane's from its folder of the "sounds" branch: as many
 * as its index says (tools/make_sounds.py makes them from free sample libraries; the longest a lane's may be is
 * LANE ms here and there) */
#include "sounds.h"
typedef struct {
    const char *name;                    /* on the screen, 5 characters */
    uint16_t ms;                         /* the longest a sound may be (the RAM: about 35 KB a kit in all) */
    uint16_t pat;                        /* the steps at the start, bit 0 the first */
    uint16_t rgb;
} lane_def_t;
#define PAT(s) ((uint16_t)(((s)[0] == 'x') | ((s)[1] == 'x') << 1 | ((s)[2] == 'x') << 2 | ((s)[3] == 'x') << 3 | \
    ((s)[4] == 'x') << 4 | ((s)[5] == 'x') << 5 | ((s)[6] == 'x') << 6 | ((s)[7] == 'x') << 7 | ((s)[8] == 'x') << 8 | \
    ((s)[9] == 'x') << 9 | ((s)[10] == 'x') << 10 | ((s)[11] == 'x') << 11 | ((s)[12] == 'x') << 12 | \
    ((s)[13] == 'x') << 13 | ((s)[14] == 'x') << 14 | ((s)[15] == 'x') << 15))
static const lane_def_t LANE[NLANE] = {
    {"KICK", 500, PAT("x...x...x...x..x"), RGB(255, 181, 71)},
    {"SNARE", 400, PAT("....x.......x..."), RGB(240, 122, 156)},
    {"CLAP", 300, PAT("............x..."), RGB(255, 138, 92)},
    {"HAT C", 120, PAT("x.x.x.x.x.x.x..."), RGB(127, 214, 194)},
    {"HAT O", 500, PAT("..............x."), RGB(95, 180, 232)},
    {"TOM", 450, PAT(".............x.x"), RGB(176, 146, 255)},
    {"PERC", 300, PAT("...x.....x....x."), RGB(212, 232, 106)},
    {"CYM", 600, PAT("x..............."), RGB(232, 226, 208)},
};
enum { L_KICK = 0, L_SNARE = 1, L_HATC = 3, L_HATO = 4, L_PERC = 6 };

/* ---- the lanes' sounds, between net.c's task and the render */
typedef struct {
    snd_t cur;                           /* the render's */
    snd_t pend;                          /* the next, from the task */
    snd_t old;                           /* let go of by the render, for the task to free */
    volatile uint8_t pend_ok, old_ok;
} slot_t;
static slot_t slot[NLANE];

/* ---- the voices and the sequencer (the render's) */
#define NSTEP 64
#define VEL_ON 100                       /* a step set by hand; FEEL makes softer ones, an accent 127 */
typedef struct {
    const uint8_t *d;
    uint32_t n, pos;
    int32_t pred, idx, prev, cur, g;     /* (g: its step's level, Q15) */
    uint8_t on, odd;
    uint8_t kill;                        /* a choke: the samples left of its fade */
} voice_t;
static voice_t voice[NLANE];
static volatile uint8_t trig[NLANE];     /* the main loop's: play this lane now */
static volatile uint8_t playing, restart;
static volatile uint8_t vel[NLANE][NSTEP];   /* each lane's steps: 0 off, else the level (1..127) */
static volatile uint8_t len = 16, bpm = 112, playhead;
static volatile uint8_t swing = 50;      /* the 16ths' swing, %: 50 straight .. 75 (a pair's first step gets this much) */
static volatile uint32_t seq_loops;      /* the pattern's turns since the start (MUTATE counts them) */
static uint32_t spos;
static int32_t mg[NLANE] = {32768, 32768, 32768, 32768, 32768, 32768, 32768, 32768};   /* the mutes' ramps, Q15 */

#include "fx.c"

static const int16_t STEP[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
    118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876,
    963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086,
    29794, 32767};
static const int8_t IDX[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

static void voice_start(int l, int32_t v)
{
    voice_t *vo = &voice[l];
    if (!slot[l].cur.d)
        return;
    vo->d = slot[l].cur.d;
    vo->n = slot[l].cur.n;
    vo->pos = 0;
    vo->pred = vo->idx = vo->prev = vo->cur = 0;
    vo->g = v * 258;                     /* (127: full) */
    vo->odd = 0;
    vo->kill = 0;
    vo->on = 1;
    if (l == L_HATC && voice[L_HATO].on && !voice[L_HATO].kill)
        voice[L_HATO].kill = 128;
}

static int32_t voice_next(voice_t *v)
{
    int32_t out;
    if (!v->odd) {
        int32_t code, step, vd;
        if (v->pos >= v->n) {
            v->on = 0;
            return 0;
        }
        code = v->pos & 1u ? v->d[v->pos >> 1] >> 4 : v->d[v->pos >> 1] & 15;
        step = STEP[v->idx];
        vd = step >> 3;
        if (code & 4) vd += step;
        if (code & 2) vd += step >> 1;
        if (code & 1) vd += step >> 2;
        v->pred = code & 8 ? v->pred - vd : v->pred + vd;
        v->pred = v->pred < -32768 ? -32768 : v->pred > 32767 ? 32767 : v->pred;
        v->idx += IDX[code & 7];
        v->idx = v->idx < 0 ? 0 : v->idx > 88 ? 88 : v->idx;
        v->pos++;
        v->prev = v->cur;
        v->cur = v->pred;
        out = v->prev;
    } else {
        out = (v->prev + v->cur) >> 1;
    }
    v->odd ^= 1u;
    if (v->kill) {
        out = out * v->kill >> 7;
        if (!--v->kill)
            v->on = 0;
    }
    return (out * v->g) >> 15;
}

#define MIX_N 128u
static int32_t mixbuf[MIX_N] PLAT_POOL;

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i, j, pair = 2u * 44100u * 60u / ((uint32_t)bpm * 4u), sps;
    int l;
    for (l = 0; l < NLANE; l++) {        /* a new sound waiting: in, and the old one out */
        slot_t *s = &slot[l];
        if (s->pend_ok && !s->old_ok) {
            voice[l].on = 0;
            s->old = s->cur;
            s->cur = s->pend;
            s->pend_ok = 0;
            if (s->old.d)
                s->old_ok = 1;
        }
        if (trig[l]) {
            trig[l] = 0;
            voice_start(l, VEL_ON);
        }
    }
    if (restart) {
        restart = 0;
        spos = 0;
        playhead = 0;
    }
    for (j = 0; j < n; j += MIX_N) {     /* in pieces of MIX_N: the voices, the effects, MASTER */
        uint32_t m = n - j < MIX_N ? n - j : MIX_N;
        for (i = 0; i < m; i++) {
            int32_t mix = 0;
            if (playing) {
                if (spos == 0) {
                    uint32_t p = playhead;
                    for (l = 0; l < NLANE; l++)
                        if (vel[l][p])
                            voice_start(l, vel[l][p]);
                }
                sps = playhead & 1u ? pair - pair * swing / 100u : pair * swing / 100u;   /* (SWING) */
                if (++spos >= sps) {
                    spos = 0;
                    if (playhead + 1u >= len) {
                        playhead = 0;
                        seq_loops++;
                    } else {
                        playhead = (uint8_t)(playhead + 1u);
                    }
                }
            }
            for (l = 0; l < NLANE; l++) {
                int32_t t = (perf_mute >> l) & 1u ? 0 : 32768;
                if (mg[l] != t)
                    mg[l] += clamp(t - mg[l], -FX_SLOPE, FX_SLOPE);
                if (voice[l].on) {
                    int32_t o = voice_next(&voice[l]);
                    mix += mg[l] == 32768 ? o : (o * (mg[l] >> 1)) >> 14;
                }
            }
            mixbuf[i] = mix;
        }
        fx_block(mixbuf, m);
        for (i = 0; i < m; i++) {
            int32_t x = fx_clip(mixbuf[i], 262143) * (int32_t)(master_q12 >> 2) / 8;   /* (as before: x * MASTER / 32) */
            lr[2 * (j + i)] = x;
            lr[2 * (j + i) + 1] = x;
        }
    }
}

void app_panic(void)
{
    int l;
    playing = 0;
    for (l = 0; l < NLANE; l++)
        voice[l].on = 0;
}

/* ---- net.c's side of the lanes (its task) */
enum { LS_EMPTY, LS_LOADING, LS_READY, LS_FAILED };
static struct {
    volatile uint8_t state[NLANE];
    uint32_t ms[NLANE], bytes[NLANE];
    char why[NLANE][24];
    volatile uint32_t kit_ms;            /* the last load, all of it */
    volatile uint8_t kit_n, kit_got;     /* its lanes, and how many came */
    volatile uint8_t done;               /* a load ended (the main loop says so) */
    uint32_t peak;                       /* the heap's most during the last load, bytes */
    uint16_t counts[NLANE];              /* the index: each lane's sounds (0: not had yet) */
    volatile int16_t num[NLANE];         /* each lane's sound: its number, -1 none */
    char name[NLANE][24], src[NLANE][12];   /* .. its name, its source */
} ld = {.num = {-1, -1, -1, -1, -1, -1, -1, -1}};

void dice_loading(int lane)
{
    ld.why[lane][0] = 0;
    ld.state[lane] = LS_LOADING;
}
void dice_index(const uint16_t counts[NLANE])
{
    int l;
    for (l = 0; l < NLANE; l++)
        ld.counts[l] = counts[l];
}
void dice_got(int lane, snd_t s, int num, const char *name, const char *src, uint32_t ms, uint32_t bytes)
{
    unsigned i;
    slot_t *sl = &slot[lane];
#ifdef PLAT_HOST
    if (sl->pend_ok)                     /* (one thread: the render runs after this) */
        free(sl->pend.d);
#else
    uint32_t t0 = plat_ms();
    while (sl->pend_ok && plat_ms() - t0 < 200u)   /* the render takes it within a block (6 ms) */
        ;
    if (sl->pend_ok) {
        free(s.d);
        dice_failed(lane, "render stuck");
        return;
    }
#endif
    for (i = 0; i + 1u < sizeof ld.name[0] && name[i]; i++)
        ld.name[lane][i] = name[i];
    ld.name[lane][i] = 0;
    for (i = 0; i + 1u < sizeof ld.src[0] && src[i]; i++)
        ld.src[lane][i] = src[i];
    ld.src[lane][i] = 0;
    ld.num[lane] = (int16_t)num;
    sl->pend = s;
    sl->pend_ok = 1;
    ld.ms[lane] = ms;
    ld.bytes[lane] = bytes;
    ld.state[lane] = LS_READY;
    ld.kit_got++;
}
void dice_failed(int lane, const char *why)
{
    unsigned i;
    for (i = 0; i + 1u < sizeof ld.why[0] && why[i]; i++)
        ld.why[lane][i] = why[i];
    ld.why[lane][i] = 0;
    ld.state[lane] = LS_FAILED;          /* (the sound it had, if any, plays on) */
}
void dice_done(uint32_t ms)
{
    ld.kit_ms = ms;
    ld.peak = shim_heap_peak;
    ld.done = 1;
}
int dice_take_old(snd_t *s)
{
    int l;
    for (l = 0; l < NLANE; l++)
        if (slot[l].old_ok) {
            *s = slot[l].old;
            slot[l].old.d = 0;
            slot[l].old_ok = 0;
            return 1;
        }
    return 0;
}

/* for BearSSL's random generator and the dice: the clocks and MASTER, mixed */
static uint32_t entropy_carry = 0x9E3779B9u;   /* (the browser seeds it: its clocks run the same every time) */
void dice_entropy(uint8_t *p, unsigned n)
{
    uint32_t carry = entropy_carry;
    uint32_t h = carry ^ plat_ms();
    unsigned i, k;
    for (i = 0; i < n; i++) {
        for (k = 0; k < 8u; k++) {
            h ^= plat_ticks24() + plat_master() * 0x27D4EB2Fu;
            h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
            h ^= h >> 12;
        }
        p[i] = (uint8_t)(h ^ (h >> 8) ^ (h >> 16) ^ (h >> 24));
    }
    entropy_carry = h;
}
static uint32_t rnd(void)
{
    uint8_t b[4];
    dice_entropy(b, 4);
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}
static uint32_t rnd_n(uint32_t n) { return n ? rnd() % n : 0u; }

/* ---- PATTERN: Fantasma 2.0's generator (its drum_gen.c and SEQ TOOLS' helpers, on DICE's steps). EUCLID: DENS
 * (0 off: the steps are yours; 1..8 a whole kit as euclidean rhythms, sparse to busy), ROT (the pattern turned),
 * LANE (ALL the kit; one lane: DENS its hits, eighths of the length). MUTATE: EVERY (off, 1 2 4 8 16 turns of the
 * pattern), AMOUNT (how many hits move, come or go), MODE (ORBIT from the pattern dialled, DRIFT from the last),
 * FEEL (steps between the beats softer; an accent on the first kick). EDIT DICE: a new pattern at random, the drum
 * machine way; ENV back to the pattern dialled (the anchor, gone at power-off) */
static const uint8_t DG_KIT[8][NLANE] = {
    /* KICK SNARE CLAP HATC HATO TOM PERC CYM */
    {1, 0, 0, 0, 0, 0, 0, 0}, {2, 1, 0, 0, 0, 0, 0, 0}, {2, 1, 0, 4, 0, 0, 0, 0}, {3, 2, 0, 4, 0, 0, 1, 0},
    {3, 2, 1, 6, 1, 0, 1, 0}, {4, 2, 1, 8, 1, 1, 2, 1}, {5, 3, 1, 10, 2, 1, 3, 1}, {6, 4, 2, 12, 2, 2, 4, 2},
};
static const uint8_t DG_OFF16[NLANE] = {0, 4, 12, 2, 6, 10, 3, 7};   /* the snare on the backbeat, the hats off it */
static const uint8_t DG_EVERY_N[6] = {0, 1, 2, 4, 8, 16};
static struct {
    uint8_t dens, rot, every, amt, feel, lane, mode;   /* lane 0 ALL, 1..8 one; mode 0 ORBIT, 1 DRIFT */
    uint8_t has_anchor, has_mine;
    uint32_t seen;                       /* the turns counted at the last mutation */
} gen = {.amt = 40, .feel = 48};
static uint8_t anchor[NLANE][NSTEP] PLAT_POOL;
static uint8_t mine[NLANE][NSTEP] PLAT_POOL;   /* the pattern as it was when DENS left OFF: DENS back to OFF gives it back */

static void g_hit(uint32_t i, uint32_t l, int how)            /* 0 off, 1 on, 2 the other way */
{
    if (i >= NSTEP || l >= NLANE)
        return;
    vel[l][i] = how == 2 ? (vel[l][i] ? 0 : VEL_ON) : how ? (vel[l][i] ? vel[l][i] : VEL_ON) : 0;
}
static uint32_t g_per(uint32_t k16, uint32_t n) { return !k16 ? 0u : k16 * n < 16u ? 1u : (k16 * n + 8u) / 16u; }
static void g_euclid(uint32_t n, uint32_t l, uint32_t k, uint32_t rot, uint32_t mir)
{
    uint32_t i;
    for (i = 0; k && i < n; i++)
        if ((i * k) % n < k)
            g_hit(((mir ? n - i : i) + rot) % n, l, 1);
}
static void g_clear(uint32_t n, uint32_t l)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        g_hit(i, l, 0);
}
static void g_lane_rnd(uint32_t n, uint32_t l)                /* SEQ TOOLS' RANDOM, the drum machine way */
{
    g_clear(n, l);
    if (l == L_KICK)
        g_euclid(n, l, g_per(3u + rnd_n(3), n), 0, rnd_n(2));
    else if (l == L_SNARE)
        g_euclid(n, l, g_per(2, n), 4u % n, 0);
    else if (l == L_HATC)
        g_euclid(n, l, g_per(8u + rnd_n(5), n), rnd_n(2), 0);
    else if (!rnd_n(l == L_HATO ? 2u : 3u))
        g_euclid(n, l, g_per(1u + rnd_n(2), n), l == L_HATO ? (2u + 4u * rnd_n(4)) % n : rnd_n(n), 0);
    if (l == L_SNARE && !rnd_n(3))
        g_hit(rnd_n(n), l, 1);                                  /* (a ghost snare now and then) */
}
static void g_feel(void)
{
    uint32_t n = len, i, l, f = gen.feel;
    for (l = 0; l < NLANE; l++)
        for (i = 0; i < n; i++) {
            if (!vel[l][i])
                continue;
            vel[l][i] = (uint8_t)(i % 4u == 0u ? 100u : i % 2u == 0u ? 100u - f / 4u : 100u - f / 2u);
            if (i == 0u && l == L_KICK && f > 20u)
                vel[l][i] = 127;                                /* (the kick on 1) */
        }
}
static void g_keep(void)
{
    memcpy(anchor, (const void *)vel, sizeof anchor);
    gen.has_anchor = 1;
}
static void g_write(void)                                       /* the euclid as dialled: it becomes the anchor */
{
    uint32_t n = len, d = gen.dens, rot = gen.rot, l;
    if (!d)
        return;
    if (!gen.lane) {
        for (l = 0; l < NLANE; l++) {
            g_clear(n, l);
            g_euclid(n, l, g_per(DG_KIT[d - 1u][l], n), (DG_OFF16[l] * n / 16u + rot) % n, 0);
        }
    } else {
        l = gen.lane - 1u;
        g_clear(n, l);
        g_euclid(n, l, (d * n + 7u) / 8u, (DG_OFF16[l] * n / 16u + rot) % n, 0);
    }
    g_feel();
    g_keep();
}
static void g_mutate(void)
{
    uint32_t n = len, i, l, k, moves, hits = 0;
    if (!gen.has_anchor)
        g_keep();
    if (!gen.mode)                                              /* ORBIT: from the anchor */
        memcpy((void *)vel, anchor, sizeof anchor);
    for (l = 0; l < NLANE; l++)
        for (i = 0; i < n; i++)
            hits += vel[l][i] != 0;
    moves = (hits * gen.amt + 126u) / 127u;
    for (k = 0; k < moves; k++) {                               /* a hit moves a step either way */
        i = rnd_n(n);
        l = rnd_n(NLANE);
        if (!vel[l][i] || (!i && l == L_KICK))
            continue;
        g_hit(i, l, 0);
        g_hit((i + (rnd_n(2) ? 1u : n - 1u)) % n, l, 1);
    }
    for (k = 0; k < (moves + 1u) / 2u; k++)                     /* hats and percussion come and go */
        g_hit(rnd_n(n), rnd_n(3) == 0u ? L_PERC : L_HATC, 2);
    g_feel();
}
static void g_dice(void)
{
    uint32_t l;
    if (!gen.has_anchor)
        g_keep();
    for (l = 0; l < NLANE; l++)
        g_lane_rnd(len, l);
    g_feel();
}
static void g_back(void)
{
    if (gen.has_anchor)
        memcpy((void *)vel, anchor, sizeof anchor);
}
static void g_poll(void)                                       /* MUTATE when its turns have come round */
{
    uint32_t ev = DG_EVERY_N[gen.every < 6u ? gen.every : 0u], now = seq_loops;
    if (!ev || !playing) {
        gen.seen = now;
        return;
    }
    if (now - gen.seen >= ev) {
        gen.seen = now;
        g_mutate();
    }
}

void app_init(void)
{
    int l, i;
    for (l = 0; l < NLANE; l++)
        for (i = 0; i < 16; i++)
            vel[l][i] = (LANE[l].pat >> i & 1u) ? VEL_ON : 0;
    fx_init();                           /* the effects' buffers, before WiFi takes the heap */
    ds_amt = 0;
    dl_send = 0;
}

/* ---- the UI */
#define C_TXT C_WHITE
#define C_MID RGB(150, 150, 150)
#define C_LOW RGB(80, 80, 80)
#define C_CELL RGB(38, 42, 54)
#define C_CELL4 RGB(58, 64, 80)
#define C_SELBG RGB(26, 30, 42)
#define C_ON RGB(255, 181, 71)
#define ROW 13

static const uint8_t WHITE[16] = PLAT_WHITE_KEYS;
static const uint8_t BLACK[11] = PLAT_BLACK_KEYS;
static const char CHARS[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
                            " !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
static const uint8_t GROUP[] = {0, 26, 52, 62};   /* abc ABC 123 #+= */
#define NCHARS (sizeof CHARS - 1u)
static const char *const STATE[] = {"OFF", "STARTING", "ON", "JOINING", "ADDRESS", "CONNECTED", "FAILED"};
enum { S_MAIN, S_NETS, S_PASS, S_GEN };

static struct {
    int screen;
    uint32_t btn, keys;
    int sel;                             /* the lane picked */
    int page;                            /* the page of 16 steps on the white keys */
    uint8_t lock;                        /* lanes the dice leaves */
    uint8_t len_max;                     /* the longest the pattern has been: the steps up to it are its own */
    uint8_t fx;                          /* FX is held: PUNCH-IN */
    int wnet;                            /* the network picked in the scan's list */
    char ssid[33], pass[64];
    int plen, ch;
    char msg[2][32];
    uint32_t msg_until;
    uint8_t redraw, rolled_once;
    uint32_t lights;
} ui = {.sel = 0, .len_max = 16};

static void copy(char *d, const char *s, unsigned max)
{
    unsigned i;
    for (i = 0; i + 1u < max && s && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
}
static char *put(char *d, const char *s)
{
    while (*s)
        *d++ = *s++;
    *d = 0;
    return d;
}
static char *put_int(char *d, int32_t v)
{
    char t[12];
    int k = 0;
    uint32_t u = v < 0 ? (uint32_t)-v : (uint32_t)v;
    if (v < 0)
        *d++ = '-';
    do {
        t[k++] = (char)('0' + u % 10u);
        u /= 10u;
    } while (u);
    while (k)
        *d++ = t[--k];
    *d = 0;
    return d;
}
static char *put_sec(char *d, uint32_t ms)   /* "2.3 S" */
{
    d = put_int(d, (int32_t)(ms / 1000u));
    *d++ = '.';
    return put(put_int(d, (int32_t)(ms % 1000u / 100u)), " S");
}
static char *put_kb(char *d, uint32_t b) { return put(put_int(d, (int32_t)(b / 1024u)), "K"); }

void app_say(const char *a, const char *b)
{
    copy(ui.msg[0], a, sizeof ui.msg[0]);
    copy(ui.msg[1], b, sizeof ui.msg[1]);
    ui.msg_until = plat_ms() + 1800u;
    ui.redraw = 1;
}

/* new sounds for the lanes in mask, each different from the one it has */
static void roll(uint32_t mask)
{
    load_t what[NLANE];
    int l;
    if (!mask) {
        app_say("ALL LOCKED", "SAVE UNLOCKS");
        return;
    }
    if (plat_wifi_state() != WIFI_CONNECTED) {
        app_say("NO WIFI", "SEL: NETWORKS");
        return;
    }
    if (net_busy()) {
        app_say("WAIT", "STILL LOADING");
        return;
    }
    for (l = 0; l < NLANE; l++) {        /* (which sound: net.c's, once it has the index) */
        what[l].pick = rnd();
        what[l].prev = ld.num[l];
        what[l].maxn = (uint32_t)LANE[l].ms * LANE_RATE / 1000u;
    }
    ld.kit_n = 0;
    for (l = 0; l < NLANE; l++)
        ld.kit_n += (uint8_t)(mask >> l & 1u);
    ld.kit_got = 0;
    if (net_load(mask, what) == 0)
        ui.rolled_once = 1;
    else
        app_say("CAN'T LOAD", "");
    ui.redraw = 1;
}

static void join(const char *ssid, const char *pass)
{
    if (plat_wifi_join(ssid, pass) == 0) {
        app_say("JOINING", ssid);
        ui.screen = S_MAIN;
    } else {
        app_say("CAN'T JOIN", ssid);
    }
}

static int pages(void) { return (len + 15) / 16; }

static void input(void)
{
    uint32_t btn = plat_buttons(), down = btn & ~ui.btn, keys = plat_keys(), kdown = keys & ~ui.keys,
             kup = ui.keys & ~keys;
    int32_t e = plat_enc(EN_SELECT), g = plat_enc(EN_ALGO), k1 = plat_enc(EN_K1), k2 = plat_enc(EN_K2),
            k3 = plat_enc(EN_K3), k4 = plat_enc(EN_K4), pr = plat_enc(EN_PRESET);
    int i, fx = (btn >> B_FX & 1u) && (ui.screen == S_MAIN || ui.screen == S_GEN);
    ui.btn = btn;
    ui.keys = keys;
    if (e || g || k1 || k2 || k3 || k4 || pr || down || kdown || kup)
        ui.redraw = 1;
    if (pr)                              /* PRESET: the tempo, on every page */
        bpm = (uint8_t)clamp((int32_t)bpm + pr, 50, 220);
    if (down >> B_GLO & 1u) {
        int on = plat_wifi_state() == WIFI_OFF;
        plat_wifi_on(on);
        app_say("WIFI", on ? "ON" : "OFF");
    }
    if (down >> B_PLAY & 1u && ui.screen != S_PASS) {
        if (!playing) {
            restart = 1;
            perf_start();
        }
        playing = !playing;
    }
    /* PUNCH-IN: FX held */
    if (fx) {
        uint8_t m = 0;
        for (i = 0; i < 16; i++) {
            if (kdown >> WHITE[i] & 1u)
                perf_press(PF_MAP[i], 1);
            if (kup >> WHITE[i] & 1u)
                perf_press(PF_MAP[i], 0);
        }
        for (i = 0; i < NLANE; i++)
            if (keys >> BLACK[i] & 1u)
                m |= (uint8_t)(1u << i);
        perf_mute = m;
        perf_k[0] = (int8_t)clamp(perf_k[0] + k1 * 4, -100, 100);
        perf_k[1] = (int8_t)clamp(perf_k[1] + k2 * 4, 0, 100);
        perf_k[2] = (int8_t)clamp(perf_k[2] + k3 * 4, 0, 100);
        perf_k[3] = (int8_t)clamp(perf_k[3] + k4 * 4, 0, 100);
        ui.fx = 1;
        return;
    }
    if (ui.fx) {                         /* FX let go: every effect, mute and macro back to rest */
        ui.fx = 0;
        perf_held = 0;
        perf_mute = 0;
        perf_k[0] = perf_k[1] = perf_k[2] = perf_k[3] = 0;
        ui.redraw = 1;
    }
    if (ui.screen == S_MAIN || ui.screen == S_GEN) {
        for (i = 0; i < 16; i++)
            if (kdown >> WHITE[i] & 1u) {
                uint32_t st = (uint32_t)ui.page * 16u + (uint32_t)i;
                vel[ui.sel][st] = vel[ui.sel][st] ? 0 : VEL_ON;
            }
        for (i = 0; i < NLANE; i++)
            if (kdown >> BLACK[i] & 1u) {
                ui.sel = i;
                trig[i] = 1;
            }
        if (down >> B_REC & 1u)
            roll(0xFFu & ~(uint32_t)ui.lock);
        if (down >> B_ARP & 1u)
            roll(1u << ui.sel);
        if (down >> B_SAVE & 1u) {
            ui.lock ^= (uint8_t)(1u << ui.sel);
            app_say(LANE[ui.sel].name, ui.lock >> ui.sel & 1u ? "LOCKED" : "UNLOCKED");
        }
        if (down >> B_SEQ & 1u)
            ui.screen = ui.screen == S_GEN ? S_MAIN : S_GEN;
        if (down >> B_OCTUP & 1u)        /* the page of 16 steps, on both pages */
            ui.page++;
        if (down >> B_OCTDN & 1u)
            ui.page--;
        if (down >> B_SEL & 1u) {
            ui.screen = S_NETS;
            ui.wnet = 0;
            if (plat_wifi_scan() != 0)
                app_say("WIFI IS OFF", "GLO TURNS IT ON");
            return;
        }
    }
    if (ui.screen == S_MAIN) {
        if (e)
            ui.sel = (int)clamp(ui.sel + e, 0, NLANE - 1);
        if (k1)
            swing = (uint8_t)clamp((int32_t)swing + k1, 50, 75);
        if (k2) {                        /* longer than ever: the new steps repeat the pattern there was */
            static uint32_t from, at;    /* (the length the knob started from: a turn goes a step at a time) */
            uint32_t nl = (uint32_t)clamp((int32_t)len + k2, 1, NSTEP), st, l, now = plat_ms();
            if (!from || now - at > 1500u)
                from = ui.len_max;
            at = now;
            for (st = ui.len_max; st < nl; st++)
                for (l = 0; l < NLANE; l++)
                    vel[l][st] = vel[l][st % from];
            if (nl > ui.len_max)
                ui.len_max = (uint8_t)nl;
            len = (uint8_t)nl;           /* (shorter, then longer again: the steps kept are as they were) */
        }
        if (k3)
            ds_amt = (uint8_t)clamp((int32_t)ds_amt + k3 * 2, 0, 127);
        if (k4)
            dl_send = (uint8_t)clamp((int32_t)dl_send + k4 * 2, 0, 127);
        if (g)
            dl_div = (uint8_t)clamp((int32_t)dl_div + g, 0, 3);
        if (down >> B_HOME & 1u)
            for (i = 0; i < NSTEP; i++)
                vel[ui.sel][i] = 0;
    } else if (ui.screen == S_GEN) {
        int w = 0;
        if (k1) {                        /* DENS: out of OFF it keeps your pattern; back to OFF it gives it back */
            uint8_t was = gen.dens;
            gen.dens = (uint8_t)clamp((int32_t)gen.dens + k1, 0, 8);
            if (!was && gen.dens) {
                memcpy(mine, (const void *)vel, sizeof mine);
                gen.has_mine = 1;
            }
            if (was && !gen.dens && gen.has_mine) {
                memcpy((void *)vel, mine, sizeof mine);
                app_say("YOURS", "YOUR PATTERN BACK");
            }
            w = gen.dens != 0;
        }
        if (k2) { gen.rot = (uint8_t)clamp((int32_t)gen.rot + k2, 0, NSTEP - 1); w = 1; }
        if (e) {                         /* LANE: only which lane DENS and ROT write next; it changes no step. A
                                          * lane is also the lane picked (the band, the white keys) */
            gen.lane = (uint8_t)clamp((int32_t)gen.lane + e, 0, NLANE);
            if (gen.lane)
                ui.sel = gen.lane - 1;
        }
        if (k3)
            gen.every = (uint8_t)clamp((int32_t)gen.every + k3, 0, 5);
        if (k4)
            gen.amt = (uint8_t)clamp((int32_t)gen.amt + k4 * 4, 0, 127);
        if (g) {
            gen.feel = (uint8_t)clamp((int32_t)gen.feel + g * 4, 0, 127);
            g_feel();
        }
        if (w)
            g_write();
        if (down >> B_HOME & 1u) {
            gen.mode ^= 1u;
            app_say("MUTATE", gen.mode ? "DRIFT" : "ORBIT");
        }
        if (down >> B_EDIT & 1u) {
            g_dice();
            app_say("DICE", "A NEW PATTERN");
        }
        if (down >> B_ENV & 1u) {
            if (gen.has_anchor) {
                g_back();
                app_say("BACK", "TO THE PATTERN");
            } else {
                app_say("NOTHING", "TO GO BACK TO");
            }
        }
    } else if (ui.screen == S_NETS) {
        if (e) {
            ui.wnet += e;
            if (ui.wnet < 0)
                ui.wnet = 0;
            while (ui.wnet > 0 && !plat_wifi_found(ui.wnet, 0, 0, 0))
                ui.wnet--;
        }
        if (down >> B_FX & 1u)
            plat_wifi_scan();
        if (down >> B_SEL & 1u)
            ui.screen = S_MAIN;
        if (down >> B_SAVE & 1u) {
            int sec = 0;
            if (plat_wifi_found(ui.wnet, ui.ssid, 0, &sec)) {
                if (!sec || plat_wifi_kept(ui.ssid)) {
                    join(ui.ssid, 0);
                } else {
                    ui.screen = S_PASS;
                    ui.plen = 0;
                    ui.pass[0] = 0;
                }
            }
        }
    } else {
        ui.ch = (int)(((int32_t)ui.ch + e) % (int32_t)NCHARS + (int32_t)NCHARS) % (int32_t)NCHARS;
        if (g) {
            int k, cur = 0;
            for (k = 0; k < 4; k++)
                if (ui.ch >= GROUP[k])
                    cur = k;
            ui.ch = GROUP[((cur + (g > 0 ? 1 : -1)) % 4 + 4) % 4];
        }
        if ((down >> B_PLAY & 1u) && ui.plen + 1 < (int)sizeof ui.pass) {
            ui.pass[ui.plen++] = CHARS[ui.ch];
            ui.pass[ui.plen] = 0;
        }
        if ((down >> B_HOME & 1u) && ui.plen > 0)
            ui.pass[--ui.plen] = 0;
        if (down >> B_SEL & 1u)
            ui.screen = S_NETS;
        if ((down >> B_SAVE & 1u) && ui.plen >= 8)
            join(ui.ssid, ui.pass);
        else if (down >> B_SAVE & 1u)
            app_say("TOO SHORT", "WPA2: 8 OR MORE");
    }
    ui.page = clamp(ui.page, 0, pages() - 1);
}
void app_input_only(void) { input(); }

/* ---- lights: the page's steps of the lane on the white keys, the step playing blinking; the lane picked on its black
 * key, the lanes with a sound dim. With FX held: the effects on, the lanes muted */
static void lights(void)
{
    uint32_t keys = 0, dimk = 0, btn = 0, dimb = 1u << B_REC, mid = 0, h, base = (uint32_t)ui.page * 16u;
    int i;
    if (ui.fx) {
        for (i = 0; i < 16; i++)
            if (PF_MAP[i] < PF_N && (pf.act >> PF_MAP[i] & 1u))
                keys |= 1u << WHITE[i];
            else if (PF_MAP[i] < PF_N && (perf_avail() >> PF_MAP[i] & 1u))
                dimk |= 1u << WHITE[i];
        for (i = 0; i < NLANE; i++)
            if (perf_mute >> i & 1u)
                keys |= 1u << BLACK[i];
            else
                dimk |= 1u << BLACK[i];
        btn |= 1u << B_FX;
    } else {
        for (i = 0; i < 16; i++)
            if (base + (uint32_t)i < len && vel[ui.sel][base + (uint32_t)i])
                keys |= 1u << WHITE[i];
        if (playing && playhead >= base && playhead < base + 16u) {
            uint32_t p = 1u << WHITE[playhead - base];
            if (keys & p)
                keys &= ~p;              /* a step on goes dark as it plays */
            else
                mid |= p;
        }
        for (i = 0; i < NLANE; i++)
            if (slot[i].cur.d)
                dimk |= 1u << BLACK[i];
        keys |= 1u << BLACK[ui.sel];
        if (ui.lock >> ui.sel & 1u)
            btn |= 1u << B_SAVE;
        if (ui.screen == S_GEN) {
            btn |= 1u << B_SEQ;
            dimb |= 1u << B_EDIT | 1u << B_ENV;   /* (PATTERN's dice and back) */
        }
    }
    if (playing)
        btn |= 1u << B_PLAY;
    h = keys * 31u + dimk * 7u + btn * 3u + mid;
    if (h != ui.lights) {
        ui.lights = h;
        plat_lights(btn, keys, dimb, dimk, 1);
        plat_lights_mid(0, mid);
    }
}

/* ---- drawing */
static void row(int y, const char *t, uint16_t c, const char *right, uint16_t rc)
{
    char cut[64];
    int32_t room = 232 - (right && right[0] ? text_w(&FONT_XS, right) + 8 : 0);
    unsigned k;
    copy(cut, t, sizeof cut);            /* (what does not fit before the right side is cut off) */
    for (k = 0; cut[k]; k++)
        ;
    for (; k > 0 && text_w(&FONT_XS, cut) > room; k--)
        cut[k - 1u] = 0;
    cv_begin(240, ROW, C_BLACK);
    cv_text(4, 0, &FONT_XS, cut, c);
    if (right)
        cv_text(236 - text_w(&FONT_XS, right), 0, &FONT_XS, right, rc);
    cv_blit(0, (uint32_t)y);
}
static uint16_t dim(uint16_t c)                              /* a colour at half */
{
    return (uint16_t)(((c >> 1) & 0x7BEFu));
}

#define LANE_Y 24
#define LANE_H 20
#define CELL_X 50
#define CELL_W 11

static void draw_top(const char *title)
{
    char t[48], v[32];
    int st = plat_wifi_state();
    cv_begin(240, 20, C_BLACK);
    cv_text(4, 2, &FONT_S, title, APP_SPLASH_RGB);
    {
        char *q = put(put_int(put(put_int(t, bpm), " BPM "), len), " ST");
        if (pages() > 1)
            put_int(put(put_int(put(q, " P"), ui.page + 1), "/"), pages());
    }
    cv_text(4 + text_w(&FONT_S, title) + 8, 4, &FONT_XS, t, C_TXT);
    v[0] = 0;
    if (net_busy())
        put(put_int(put(put_int(v, ld.kit_got), "/"), ld.kit_n), " LOAD");
    else if (st == WIFI_CONNECTED)
        put(v, "WIFI");
    else
        put(v, st >= 0 && st <= WIFI_FAILED ? STATE[st] : "?");
    cv_text(236 - text_w(&FONT_XS, v), 4, &FONT_XS, v, st == WIFI_CONNECTED ? C_MID : C_LOW);
    cv_blit(0, 0);
}

static void draw_lanes(void)
{
    int l, i;
    uint32_t now = plat_ms(), base = (uint32_t)ui.page * 16u;
    for (l = 0; l < NLANE; l++) {
        int sel = l == ui.sel, ls = ld.state[l];
        uint16_t bg = sel ? C_SELBG : C_BLACK;
        cv_begin(240, LANE_H, bg);
        if (sel)
            cv_rect(0, 0, 2, LANE_H, LANE[l].rgb);
        cv_text(5, 4, &FONT_XS, LANE[l].name,
                ls == LS_LOADING ? ((now / 250u) & 1u ? LANE[l].rgb : C_LOW) : slot[l].cur.d ? (sel ? C_TXT : LANE[l].rgb)
                : C_LOW);
        if (ui.lock >> l & 1u)
            cv_rect(40, 7, 5, 5, C_TXT);
        for (i = 0; i < 16; i++) {
            uint32_t st = base + (uint32_t)i;
            int32_t x = CELL_X + i * CELL_W;
            uint8_t v = vel[l][st];
            if (st >= len)
                continue;
            if (v)
                cv_rect(x, v >= 90 ? 4 : 8, CELL_W - 2, v >= 90 ? 12 : 8, v >= 90 ? LANE[l].rgb : dim(LANE[l].rgb));
            else
                cv_rect(x, 4, CELL_W - 2, 12, st % 4u == 0u ? C_CELL4 : C_CELL);
            if (playing && st == playhead)
                cv_rect(x, 17, CELL_W - 2, 2, C_TXT);
        }
        cv_blit(0, (uint32_t)(LANE_Y + l * LANE_H));
    }
}

static void draw_main(void)
{
    char t[48], v[32], *q;
    int l = ui.sel;
    uint32_t now = plat_ms();
    draw_top("DICE");
    draw_lanes();
    /* the bottom: the lane picked; the last load or what went wrong; the effects; the keys */
    q = put(put(t, LANE[l].name), "  ");
    if (ld.state[l] == LS_LOADING)
        put(q, "loading...");
    else if (ld.num[l] >= 0 && slot[l].cur.d) {
        q = put(q, ld.name[l]);
        if (ld.src[l][0])
            put(put(q, " "), ld.src[l]);
    } else
        put(q, "no sound yet");
    v[0] = 0;
    if (slot[l].cur.d)
        put_sec(v, slot[l].cur.n * 1000u / LANE_RATE);
    if (ld.why[l][0]) {                  /* what went wrong with this lane's last sound, in the name's place */
        put(put(put(t, LANE[l].name), "  "), ld.why[l]);
        v[0] = 0;
    }
    row(LANE_Y + NLANE * LANE_H + 2, t, ld.why[l][0] ? C_MID : C_TXT, v, C_MID);
    {   /* the four knobs: what each does, its value (and the effects' RAM, if they had none) */
        static const char *const KN[4] = {"K1 SWING", "K2 STEPS", "K3 DIST", "K4 DELAY"};
        int k;
        cv_begin(240, 26, C_BLACK);
        for (k = 0; k < 4; k++) {
            int32_t x = 4 + k * 59;
            if (k == 0)
                put(put_int(v, swing), "%");
            else if (k == 1)
                put_int(v, len);
            else if (!fx_ok)
                put(v, "NO RAM");
            else if (k == 2)
                put_int(v, ds_amt);
            else
                put(put(put_int(v, dl_send), " "), DL_NAME[dl_div]);
            cv_text(x, 1, &FONT_XS, KN[k], C_LOW);
            cv_text(x, 13, &FONT_XS, v, C_TXT);
        }
        cv_blit(0, (uint32_t)(LANE_Y + NLANE * LANE_H + 2 + ROW + 1));
    }
    if (now < ui.msg_until)
        row(240 - ROW - 1, ui.msg[0], C_TXT, ui.msg[1], C_MID);
    else
        row(240 - ROW - 1, "REC DICE ARP LANE FX PUNCH", C_LOW, "SEQ PATTERN", C_LOW);   /* (PRESET: BPM) */
}

/* FX held: the map of the white keys, the mutes, the macros */
static void draw_fx(void)
{
    int i;
    char t[48];
    draw_top("PUNCH IN");
    for (i = 0; i < 8; i++) {            /* two columns: keys 1..8 and 9..16 */
        int c;
        cv_begin(240, 18, C_BLACK);
        for (c = 0; c < 2; c++) {
            uint32_t k = (uint32_t)(i + 8 * c), e = PF_MAP[k];
            int32_t x = 4 + c * 118;
            uint16_t col = e >= PF_N ? C_LOW : (pf.act >> e & 1u) ? C_BLACK : (perf_avail() >> e & 1u) ? C_TXT : C_LOW;
            if (e < PF_N && (pf.act >> e & 1u))
                cv_rect(x - 2, 1, 114, 16, C_ON);
            put(put(put_int(t, (int32_t)k + 1), " "), e < PF_N ? PF_NAME[e] : "-");
            cv_text(x, 3, &FONT_XS, t, col);
        }
        cv_blit(0, (uint32_t)(24 + i * 18));
    }
    cv_begin(240, 18, C_BLACK);
    for (i = 0; i < NLANE; i++) {        /* the lanes, the muted ones dark */
        int m = perf_mute >> i & 1u;
        cv_rect(4 + i * 29, 2, 26, 14, m ? C_CELL : LANE[i].rgb);
        {
            static const char *const SHORT[NLANE] = {"KICK", "SNR", "CLAP", "HC", "HO", "TOM", "PERC", "CYM"};
            cv_text(6 + i * 29, 4, &FONT_XS, SHORT[i], m ? C_LOW : C_BLACK);
        }
    }
    cv_blit(0, 24 + 8 * 18 + 2);
    {
        char *q = put_int(put(t, "FILT "), perf_k[0]);
        q = put_int(put(q, "  CRUSH "), perf_k[1]);
        q = put_int(put(q, "  THROW "), perf_k[2]);
        put_int(put(q, "  DEPTH "), perf_k[3]);
        row(24 + 9 * 18 + 6, t, C_TXT, 0, 0);
    }
    row(240 - ROW - 1, "WHITE: EFFECTS  BLACK: MUTE", C_LOW, "K1-4 MACRO", C_LOW);
}

/* SEQ: PATTERN, the generator's values and the page of steps, small */
static void draw_gen(void)
{
    static const char *const MODE[2] = {"ORBIT", "DRIFT"};
    char t[48];
    int l, i;
    uint32_t base = (uint32_t)ui.page * 16u;
    draw_top("PATTERN");
    put_int(t, gen.dens);
    row(24, "K1 DENS", C_MID, gen.dens ? t : "OFF (YOURS)", C_TXT);
    put_int(t, gen.rot);
    row(24 + ROW, "K2 ROT", C_MID, t, C_TXT);
    row(24 + 2 * ROW, "SELECT LANE", C_MID, gen.lane ? LANE[gen.lane - 1u].name : "ALL", C_TXT);
    if (gen.every)
        put(put_int(t, DG_EVERY_N[gen.every]), DG_EVERY_N[gen.every] == 1 ? " TURN" : " TURNS");
    row(24 + 3 * ROW, "K3 MUTATE EVERY", C_MID, gen.every ? t : "OFF", C_TXT);
    put_int(t, gen.amt);
    row(24 + 4 * ROW, "K4 AMOUNT", C_MID, t, C_TXT);
    put_int(t, gen.feel);
    row(24 + 5 * ROW, "ALGO FEEL", C_MID, t, C_TXT);
    row(24 + 6 * ROW, "HOME MODE", C_MID, MODE[gen.mode & 1u], C_TXT);
    for (l = 0; l < NLANE; l++) {        /* the whole pattern, small (up to 64 steps), centred; the page on the keys
                                          * marked under it; the lane picked on a lighter ground, its colour at the edge */
        int sel = l == ui.sel;
        cv_begin(240, 8, sel ? RGB(52, 58, 76) : C_BLACK);
        if (sel) {
            cv_rect(0, 0, 3, 8, LANE[l].rgb);
            cv_rect(237, 0, 3, 8, LANE[l].rgb);
        }
        for (i = 0; i < len; i++) {
            int32_t x0 = 20 + i * 200 / len, x1 = 20 + (i + 1) * 200 / len, w = x1 - x0 - (len > 32 ? 0 : 1);
            uint8_t x = vel[l][i];
            if (w < 1)
                w = 1;
            cv_rect(x0, 1, w, 5, x ? (x >= 90 ? LANE[l].rgb : dim(LANE[l].rgb)) : i % 4 == 0 ? C_CELL4 : C_CELL);
            if (pages() > 1 && (uint32_t)i >= base && (uint32_t)i < base + 16u)
                cv_rect(x0, 7, x1 - x0, 1, C_MID);
            if (playing && (uint32_t)i == playhead)
                cv_rect(x0, 6, w, 2, C_TXT);
        }
        cv_blit(0, (uint32_t)(24 + 7 * ROW + 4 + l * 8));
    }
    if (plat_ms() < ui.msg_until)
        row(240 - ROW - 1, ui.msg[0], C_TXT, ui.msg[1], C_MID);
    else
        row(240 - ROW - 1, "EDIT DICE  ENV BACK  OCT PAGE", C_LOW, "SEQ BACK", C_LOW);
}

#define RULE "--------------------------------------"
static void draw_nets(void)
{
    int i;
    char t[48], *q;
    row(4, "WIFI NETWORKS", C_TXT, plat_wifi_state() == WIFI_OFF ? "WIFI OFF" : STATE[plat_wifi_state()], C_MID);
    row(4 + ROW, RULE, C_LOW, 0, 0);
    for (i = 0; i < 13; i++) {
        char ssid[33], r[24];
        int rssi = 0, sec = 0, have = plat_wifi_found(i, ssid, &rssi, &sec);
        t[0] = r[0] = 0;
        if (have) {
            put(put(t, i == ui.wnet ? "> " : "  "), ssid);
            put(put(put_int(r, rssi), sec ? " LOCK" : ""), plat_wifi_kept(ssid) ? " SAVED" : "");
        } else if (i == 0) {
            put(t, "  LOOKING...");
        }
        row(4 + (2 + i) * ROW, t, i == ui.wnet ? C_TXT : C_MID, have ? r : 0, C_LOW);
    }
    /* the RAM: the heap now, its most during the last load, the effects' buffers */
    q = put_kb(put(t, "RAM "), shim_heap_used);
    q = put_kb(put(q, " OF "), shim_heap_size);
    if (ld.peak)
        q = put_kb(put(q, "  LOAD PEAK "), ld.peak);
    row(4 + 15 * ROW, t, C_MID, fx_ok ? "FX OK" : "FX: NO RAM", fx_ok ? C_MID : C_TXT);
    row(4 + 16 * ROW, RULE, C_LOW, 0, 0);
    row(4 + 17 * ROW, plat_ms() < ui.msg_until ? ui.msg[0] : "SELECT PICK SAVE JOIN FX LOOK SEL BACK",
        plat_ms() < ui.msg_until ? C_TXT : C_LOW, plat_ms() < ui.msg_until ? ui.msg[1] : 0, C_MID);
}

static void draw_pass(void)
{
    char t[48];
    int i, k;
    row(4, "PASSWORD FOR", C_MID, 0, 0);
    row(4 + ROW, ui.ssid, C_TXT, 0, 0);
    row(4 + 2 * ROW, RULE, C_LOW, 0, 0);
    put(put(t, ui.plen > 36 ? ui.pass + ui.plen - 36 : ui.pass), "_");
    row(4 + 3 * ROW, t, C_TXT, 0, 0);
    put(put_int(t, ui.plen), " CHARACTERS");
    row(4 + 4 * ROW, t, C_LOW, 0, 0);
    row(4 + 5 * ROW, "", C_TXT, 0, 0);
    cv_begin(240, 26, C_BLACK);
    for (k = -6; k <= 6; k++) {
        char c[3] = {CHARS[((ui.ch + k) % (int)NCHARS + (int)NCHARS) % (int)NCHARS], 0, 0};
        int32_t x = 120 + k * 17;
        if (c[0] == ' ')
            c[0] = 'S', c[1] = 'P';
        if (k == 0) {
            int32_t w = text_w(&FONT_M, c) + 6;
            cv_rect(x - w / 2, 0, w, 26, C_WHITE);
            cv_text(x - text_w(&FONT_M, c) / 2, 1, &FONT_M, c, C_BLACK);
        } else {
            cv_text(x - text_w(&FONT_S, c) / 2, 5, &FONT_S, c, k == -1 || k == 1 ? C_MID : C_LOW);
        }
    }
    cv_blit(0, 4 + 6 * ROW);
    for (i = 8; i < 10; i++)
        row(4 + i * ROW, "", C_TXT, 0, 0);
    row(4 + 10 * ROW, "SELECT   CHARACTER", C_MID, 0, 0);
    row(4 + 11 * ROW, "ALGO     abc ABC 123 #+=", C_MID, 0, 0);
    row(4 + 12 * ROW, "PLAY     ADD", C_MID, 0, 0);
    row(4 + 13 * ROW, "HOME     DELETE", C_MID, 0, 0);
    row(4 + 14 * ROW, "SAVE     JOIN", C_MID, 0, 0);
    row(4 + 15 * ROW, "SEL      BACK", C_MID, 0, 0);
    row(4 + 16 * ROW, RULE, C_LOW, 0, 0);
    row(4 + 17 * ROW, plat_ms() < ui.msg_until ? ui.msg[0] : "", C_TXT, plat_ms() < ui.msg_until ? ui.msg[1] : 0, C_MID);
}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    plat_wifi_on(1);                     /* it joins the networks kept */
    ui.redraw = 1;
}

void app_frame(void)
{
    static uint32_t last_draw;
    static int last_view = -1;
    static uint8_t last_head = 0xFF;
    uint32_t now = plat_ms();
    int view;
    input();
    g_poll();
    if (!ui.rolled_once && plat_wifi_state() == WIFI_CONNECTED && !net_busy())
        roll(0xFFu);                     /* the first kit, as soon as there is a network */
    if (ld.done) {                       /* a load ended: how many came and how long it took, for a while */
        char a[32], b[32];
        ld.done = 0;
        put(put_int(put(put_int(put(a, "LOADED "), ld.kit_got), " OF "), ld.kit_n), "");
        put_sec(put(b, "IN "), ld.kit_ms);
        app_say(a, b);
        ui.msg_until = plat_ms() + 3000u;
        ui.redraw = 1;
    }
    if (playhead != last_head || net_busy() || ui.fx) {
        last_head = playhead;
        if (ui.screen != S_NETS && ui.screen != S_PASS && now - last_draw > 40u)
            ui.redraw = 1;
    }
    if (now - last_draw > 500u || (ui.msg_until && now >= ui.msg_until)) {
        if (now >= ui.msg_until)
            ui.msg_until = 0;
        ui.redraw = 1;
    }
    view = ui.fx ? 10 : ui.screen;
    if (view != last_view) {
        lcd_fill(0, 0, 240, 240, C_BLACK);
        last_view = view;
        ui.redraw = 1;
    }
    lights();
    if (ui.redraw) {
        ui.redraw = 0;
        last_draw = now;
        if (ui.fx)
            draw_fx();
        else if (ui.screen == S_MAIN)
            draw_main();
        else if (ui.screen == S_GEN)
            draw_gen();
        else if (ui.screen == S_NETS)
            draw_nets();
        else
            draw_pass();
    }
}

#ifdef PLAT_HOST
/* ---- the host simulator and the browser: no lwIP (net.c is the device's). Both read the index and the ready-made
 * sounds as net.c does, with its checks: on the computer from a checkout of the "sounds" branch (DICE_SOUNDS, default
 * sounds/); in the browser the page fetches them (web/emu/app.js: from GitHub as the FM-1 does, or from a copy beside
 * the page where GitHub cannot be reached) and the worklet hands the bytes in (web/emu/app_worklet.js, dice_web_*) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
uint32_t shim_heap_used, shim_heap_peak;   /* (the device's heap counters: none here) */
const uint32_t shim_heap_size = 278528;
static uint16_t host_counts[NLANE];
static int host_have;

/* a file's bytes (n) as lane l's sound number num, with net.c's checks; 0 = taken */
static int host_take(int l, const uint8_t *b, uint32_t n, uint32_t maxn, int num, uint32_t ms)
{
    snd_hdr_t h;
    snd_t s;
    if (n < sizeof h) {
        dice_failed(l, "cut short");
        return -1;
    }
    memcpy(&h, b, sizeof h);
    h.name[sizeof h.name - 1u] = 0;
    h.src[sizeof h.src - 1u] = 0;
    if (snd_check(&h, (unsigned)l, maxn, n)) {
        dice_failed(l, "not a sound for it");
        return -1;
    }
    s.n = h.n;
    s.d = malloc((h.n + 1u) / 2u);
    memcpy(s.d, b + sizeof h, (h.n + 1u) / 2u);
    dice_got(l, s, num, h.name, h.src, ms, n);
    return 0;
}

#ifdef PLAT_WEB
/* (plat_host.c makes __attribute__ nothing, for the device's sections: back for these exports, then away again) */
#pragma push_macro("__attribute__")
#undef __attribute__
#define DICE_EXPORT __attribute__((used, visibility("default")))
#define WEB_INDEX 8                      /* the index's number in the asks (the lanes 0..7) */
static struct {
    load_t what[NLANE];
    uint32_t want, sent, left, t0;
    int16_t num[NLANE];
    uint8_t index_wait, index_sent;
} web;
static char web_path[64];
int net_busy(void) { return web.left != 0 || web.index_wait; }
static void web_one_done(void)
{
    if (web.left && !--web.left) {
        web.want = 0;
        dice_done(plat_ms() - web.t0);
    }
}
int net_load(uint32_t mask, const load_t *what)
{
    snd_t old;
    int l;
    if (net_busy() || !mask)
        return -1;
    while (dice_take_old(&old))
        free(old.d);
    for (l = 0; l < NLANE; l++) {
        web.what[l] = what[l];
        if (mask >> l & 1u) {
            dice_loading(l);
            web.left++;
        }
    }
    web.want = mask;
    web.sent = 0;
    web.t0 = plat_ms();
    web.index_wait = 1;                  /* the index first, every time (as net.c) */
    web.index_sent = 0;
    return 0;
}
/* the worklet's: the next file to fetch (its number + 1: a lane, or WEB_INDEX; 0 none), its path */
DICE_EXPORT int dice_web_want(void)
{
    int l;
    if (web.index_wait)
        return web.index_sent ? 0 : (web.index_sent = 1, WEB_INDEX + 1);
    for (l = 0; l < NLANE; l++)
        if ((web.want >> l & 1u) && !(web.sent >> l & 1u)) {
            int k = snd_pick(web.what[l].pick, web.what[l].prev, host_have ? host_counts[l] : 0u);
            web.sent |= 1u << l;
            if (k < 0) {
                dice_failed(l, host_have ? "no sounds" : "no index");
                web_one_done();
                continue;
            }
            web.num[l] = (int16_t)k;
            return l + 1;
        }
    return 0;
}
DICE_EXPORT const char *dice_web_path(int l)
{
    if (l == WEB_INDEX)
        memcpy(web_path, SND_PATH "index.txt", sizeof SND_PATH "index.txt");
    else if (l >= 0 && l < NLANE)
        snd_path(web_path, (unsigned)l, web.num[l]);
    else
        web_path[0] = 0;
    return web_path;
}
DICE_EXPORT uint8_t *dice_web_buf(uint32_t n) { return malloc(n ? n : 1u); }
DICE_EXPORT void dice_web_seed(uint32_t s) { entropy_carry ^= s; }   /* the page's randomness, at the start */
/* a file came (buf from dice_web_buf, freed here); from_copy: from the copy beside the page, not from GitHub */
DICE_EXPORT void dice_web_got(int l, uint8_t *buf, uint32_t n, uint32_t ms, int from_copy)
{
    if (l == WEB_INDEX) {
        if (!snd_index_parse((const char *)buf, n, host_counts)) {
            host_have = 1;
            dice_index(host_counts);
        }
        web.index_wait = 0;
    } else if (l >= 0 && l < NLANE) {
        if (host_take(l, buf, n, web.what[l].maxn, web.num[l], ms) == 0 && from_copy)
            copy(ld.why[l], "a copy: no GitHub here", sizeof ld.why[l]);
        web_one_done();
    }
    free(buf);
}
DICE_EXPORT void dice_web_fail(int l, int not_found)
{
    if (l == WEB_INDEX)
        web.index_wait = 0;              /* (the lanes then fail: no index, unless one was had before) */
    else if (l >= 0 && l < NLANE) {
        dice_failed(l, not_found ? "not found" : "no network");
        web_one_done();
    }
}
#pragma pop_macro("__attribute__")
#else
int net_busy(void) { return 0; }
static uint8_t host_buf[1 << 16];
static int host_file(const char *rel)    /* a file of the sounds' checkout into host_buf: its bytes, -1 none */
{
    const char *dir = getenv("DICE_SOUNDS");
    char path[512];
    FILE *f;
    int n;
    snprintf(path, sizeof path, "%s/%s", dir ? dir : "sounds", rel);
    f = fopen(path, "rb");
    if (!f)
        return -1;
    n = (int)fread(host_buf, 1, sizeof host_buf, f);
    fclose(f);
    return n;
}
int net_load(uint32_t mask, const load_t *what)
{
    uint32_t t0 = plat_ms();
    int l, n;
    snd_t old;
    while (dice_take_old(&old))
        free(old.d);
    n = host_file("index.txt");
    if (n > 0 && !snd_index_parse((const char *)host_buf, (unsigned)n, host_counts)) {
        host_have = 1;
        dice_index(host_counts);
    }
    for (l = 0; l < NLANE; l++) {
        char path[64];
        int k;
        if (!(mask >> l & 1u))
            continue;
        dice_loading(l);
        k = snd_pick(what[l].pick, what[l].prev, host_have ? host_counts[l] : 0u);
        if (k < 0) {
            dice_failed(l, host_have ? "no sounds" : "no index");
            continue;
        }
        snd_path(path, (unsigned)l, k);
        n = host_file(path + sizeof SND_PATH - 1u);
        if (n < 0)
            dice_failed(l, "no file");
        else
            host_take(l, host_buf, (uint32_t)n, what[l].maxn, k, 1);
    }
    dice_done(plat_ms() - t0);
    return 0;
}
#endif
#endif
