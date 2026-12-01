/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors; the WiFi pages are COSMOS PROBE's (the COSMOS contributors) */
/* DICE (app.h). Part of the unity build (device/unity.c), after the platform: gfx.c is in scope.
 *
 * The panel:
 *   white keys   the 16 steps of the lane picked: a step on or off
 *   black keys   the first eight pick a lane (and play its sound)
 *   SELECT       the lane, too
 *   KNOB1 KNOB2  the tempo, the steps in the pattern (1..16)
 *   PLAY         start, stop
 *   REC          the dice: every lane not locked gets a new sound
 *   FX           a new sound for the lane picked (locked or not)
 *   SAVE         lock the lane picked: the dice leaves it
 *   HOME         clear the lane's steps
 *   SEL          the WiFi networks (and the password)      GLO  WiFi on or off
 * The keys light the lane's steps; the step playing blinks.
 *
 * The sound: a voice a lane, its IMA ADPCM at 22.05 kHz decoded as it plays and drawn out to 44.1 kHz (each
 * sample, then the halfway point to the next); the closed hat chokes the open one. The sequencer counts samples
 * in the render, so it keeps time to the sample whatever the screen does. New sounds come from net.c's task: a
 * lane's next sound waits in pend until the render takes it at a block's start (and lets the old one go to old,
 * for that task to free): neither side waits on the other. */
#include "dice.h"
#ifndef PLAT_HOST
extern void free(void *p);
#endif

/* ---- the catalog: sample-pi's one-shots by kind, as FLAC on GitHub */
#define SP_DIR "/alex-esc/sample-pi/f14596be37abf227bf77d198c9b0b60d9eb4dca9/drums/one-shots/"
static const char *const P_KICK[] = {"kick/bd_808", "kick/bd_ada", "kick/bd_boom", "kick/bd_fat", "kick/bd_gas",
    "kick/bd_haus", "kick/bd_klub", "kick/bd_mehackit", "kick/bd_pure", "kick/bd_sone", "kick/bd_tek", "kick/bd_zome",
    "kick/bd_zum", "kick/drum_bass_hard", "kick/drum_bass_soft", "kick/drum_heavy_kick", "kick/elec_hollow_kick",
    "kick/elec_soft_kick"};
static const char *const P_SNARE[] = {"snare/drum_snare_hard", "snare/drum_snare_soft", "snare/elec_filt_snare",
    "snare/elec_hi_snare", "snare/elec_lo_snare", "snare/elec_mid_snare", "snare/elec_snare", "snare/sn_dolf",
    "snare/sn_dub", "snare/sn_generic", "snare/sn_zome"};
static const char *const P_CLAP[] = {"percussion/perc_snap", "percussion/perc_snap2", "electric/elec_pop",
    "electric/elec_flip", "electric/elec_twip", "tabla/tabla_ke1", "tabla/tabla_ke2", "tabla/tabla_ke3",
    "tabla/tabla_te_ne"};
static const char *const P_HATC[] = {"cymbal/drum_cymbal_closed", "cymbal/drum_cymbal_pedal", "cymbal/drum_cymbal_soft",
    "cymbal/drum_cymbal_hard", "cymbal/drum_cymbal_open", "cymbal/elec_cymbal", "electric/elec_tick",
    "percussion/perc_swash"};
static const char *const P_HATO[] = {"cymbal/drum_cymbal_open", "cymbal/drum_cymbal_soft", "cymbal/drum_cymbal_hard",
    "cymbal/elec_cymbal", "cymbal/drum_cymbal_pedal", "percussion/perc_swash", "other/drum_splash_soft"};
static const char *const P_TOM[] = {"tom/drum_tom_hi_hard", "tom/drum_tom_hi_soft", "tom/drum_tom_mid_hard",
    "tom/drum_tom_mid_soft", "tom/drum_tom_lo_hard", "tom/drum_tom_lo_soft", "electric/elec_fuzz_tom",
    "electric/elec_bong", "electric/elec_blup", "tabla/tabla_ghe1", "tabla/tabla_ghe4", "tabla/tabla_ghe8",
    "tabla/tabla_na"};
static const char *const P_PERC[] = {"electric/elec_beep", "electric/elec_blip", "electric/elec_blip2",
    "electric/elec_plip", "electric/elec_ping", "electric/elec_wood", "electric/elec_triangle", "electric/elec_twang",
    "electric/elec_bell", "tabla/tabla_te1", "tabla/tabla_te2", "tabla/tabla_te_m", "tabla/tabla_re",
    "tabla/tabla_dhec", "tabla/tabla_na_s", "glitchy/glitch_perc2", "glitchy/glitch_perc4", "mehackit/mehackit_robot7",
    "other/drum_cowbell"};
static const char *const P_CYM[] = {"cymbal/drum_cymbal_hard", "other/drum_splash_hard", "other/drum_splash_soft",
    "other/drum_cowbell", "percussion/perc_bell", "percussion/perc_bell2", "electric/elec_bell", "electric/elec_chime",
    "percussion/perc_till", "electric/elec_triangle", "percussion/perc_impact1"};
#define NP(a) (sizeof a / sizeof a[0])

typedef struct {
    const char *name;                    /* on the screen, 5 characters */
    const char *const *pool;
    uint8_t npool;
    uint16_t ms;                         /* the longest a sound may be */
    int16_t level;                       /* its peak, /256 */
    uint16_t pat;                        /* the steps at the start, bit 0 the first */
    uint16_t rgb;
} lane_def_t;
#define PAT(s) ((uint16_t)(((s)[0] == 'x') | ((s)[1] == 'x') << 1 | ((s)[2] == 'x') << 2 | ((s)[3] == 'x') << 3 | \
    ((s)[4] == 'x') << 4 | ((s)[5] == 'x') << 5 | ((s)[6] == 'x') << 6 | ((s)[7] == 'x') << 7 | ((s)[8] == 'x') << 8 | \
    ((s)[9] == 'x') << 9 | ((s)[10] == 'x') << 10 | ((s)[11] == 'x') << 11 | ((s)[12] == 'x') << 12 | \
    ((s)[13] == 'x') << 13 | ((s)[14] == 'x') << 14 | ((s)[15] == 'x') << 15))
static const lane_def_t LANE[NLANE] = {
    {"KICK", P_KICK, NP(P_KICK), 500, 256, PAT("x...x...x...x..x"), RGB(255, 181, 71)},
    {"SNARE", P_SNARE, NP(P_SNARE), 400, 230, PAT("....x.......x..."), RGB(240, 122, 156)},
    {"CLAP", P_CLAP, NP(P_CLAP), 300, 205, PAT("............x..."), RGB(255, 138, 92)},
    {"HAT C", P_HATC, NP(P_HATC), 120, 154, PAT("x.x.x.x.x.x.x..."), RGB(127, 214, 194)},
    {"HAT O", P_HATO, NP(P_HATO), 500, 140, PAT("..............x."), RGB(95, 180, 232)},
    {"TOM", P_TOM, NP(P_TOM), 450, 218, PAT(".............x.x"), RGB(176, 146, 255)},
    {"PERC", P_PERC, NP(P_PERC), 300, 180, PAT("...x.....x....x."), RGB(212, 232, 106)},
    {"CYM", P_CYM, NP(P_CYM), 800, 140, PAT("x..............."), RGB(232, 226, 208)},
};
enum { L_HATC = 3, L_HATO = 4 };

/* ---- the lanes' sounds, between net.c's task and the render */
typedef struct {
    snd_t cur;                           /* the render's */
    snd_t pend;                          /* the next, from the task */
    snd_t old;                           /* let go of by the render, for the task to free */
    volatile uint8_t pend_ok, old_ok;
} slot_t;
static slot_t slot[NLANE];

/* ---- the voices and the sequencer (the render's) */
typedef struct {
    const uint8_t *d;
    uint32_t n, pos;
    int32_t pred, idx, prev, cur;
    uint8_t on, odd;
    uint8_t kill;                        /* a choke: the samples left of its fade */
} voice_t;
static voice_t voice[NLANE];
static volatile uint8_t trig[NLANE];     /* the main loop's: play this lane now */
static volatile uint8_t playing, restart;
static volatile uint16_t steps[NLANE];
static volatile uint8_t len = 16, bpm = 112, playhead;
static uint32_t spos;

static const int16_t STEP[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
    118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876,
    963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086,
    29794, 32767};
static const int8_t IDX[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

static void voice_start(int l)
{
    voice_t *v = &voice[l];
    if (!slot[l].cur.d)
        return;
    v->d = slot[l].cur.d;
    v->n = slot[l].cur.n;
    v->pos = 0;
    v->pred = v->idx = v->prev = v->cur = 0;
    v->odd = 0;
    v->kill = 0;
    v->on = 1;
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
    return out;
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i, sps = 44100u * 60u / ((uint32_t)bpm * 4u);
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
            voice_start(l);
        }
    }
    if (restart) {
        restart = 0;
        spos = 0;
        playhead = 0;
    }
    for (i = 0; i < n; i++) {
        int32_t mix = 0;
        if (playing) {
            if (spos == 0) {
                uint32_t p = playhead;
                for (l = 0; l < NLANE; l++)
                    if (steps[l] >> p & 1u)
                        voice_start(l);
            }
            if (++spos >= sps) {
                spos = 0;
                playhead = (uint8_t)((playhead + 1u) % (len ? len : 1u));
            }
        }
        for (l = 0; l < NLANE; l++)
            if (voice[l].on)
                mix += voice_next(&voice[l]);
        mix = mix * (int32_t)master_q12 / 32;
        lr[2 * i] = mix;
        lr[2 * i + 1] = mix;
    }
}

void app_panic(void)
{
    int l;
    playing = 0;
    for (l = 0; l < NLANE; l++)
        voice[l].on = 0;
}
void app_init(void)
{
    int l;
    for (l = 0; l < NLANE; l++)
        steps[l] = LANE[l].pat;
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
} ld;

void dice_loading(int lane)
{
    ld.why[lane][0] = 0;
    ld.state[lane] = LS_LOADING;
}
void dice_got(int lane, snd_t s, uint32_t ms, uint32_t bytes)
{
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

/* ---- the UI */
#define C_TXT C_WHITE
#define C_MID RGB(150, 150, 150)
#define C_LOW RGB(80, 80, 80)
#define C_CELL RGB(38, 42, 54)
#define C_CELL4 RGB(58, 64, 80)
#define C_SELBG RGB(26, 30, 42)
#define ROW 13

static const uint8_t WHITE[16] = PLAT_WHITE_KEYS;
static const uint8_t BLACK[11] = PLAT_BLACK_KEYS;
static const char CHARS[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
                            " !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
static const uint8_t GROUP[] = {0, 26, 52, 62};   /* abc ABC 123 #+= */
#define NCHARS (sizeof CHARS - 1u)
static const char *const STATE[] = {"OFF", "STARTING", "ON", "JOINING", "ADDRESS", "CONNECTED", "FAILED"};
enum { S_MAIN, S_NETS, S_PASS };

static struct {
    int screen;
    uint32_t btn, keys;
    int sel;                             /* the lane picked */
    uint8_t lock;                        /* lanes the dice leaves */
    int8_t pick[NLANE];                  /* each lane's sound in its pool, -1 none */
    char path[NLANE][120];
    int wnet;                            /* the network picked in the scan's list */
    char ssid[33], pass[64];
    int plen, ch;
    char msg[2][32];
    uint32_t msg_until;
    uint8_t redraw, rolled_once;
    uint32_t lights;
} ui = {.sel = 0, .pick = {-1, -1, -1, -1, -1, -1, -1, -1}};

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

void app_say(const char *a, const char *b)
{
    copy(ui.msg[0], a, sizeof ui.msg[0]);
    copy(ui.msg[1], b, sizeof ui.msg[1]);
    ui.msg_until = plat_ms() + 1800u;
    ui.redraw = 1;
}

static uint32_t rnd(void)
{
    uint8_t b[4];
    dice_entropy(b, 4);
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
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
    for (l = 0; l < NLANE; l++) {
        const lane_def_t *d = &LANE[l];
        int k = (int)(rnd() % d->npool);
        what[l].path = 0;
        if (!(mask >> l & 1u))
            continue;
        if (k == ui.pick[l] && d->npool > 1)
            k = (k + 1 + (int)(rnd() % (d->npool - 1u))) % d->npool;
        ui.pick[l] = (int8_t)k;
        put(put(put(ui.path[l], SP_DIR), d->pool[k]), ".flac");
        what[l].path = ui.path[l];
        what[l].maxn = (uint32_t)d->ms * LANE_RATE / 1000u;
        what[l].level = d->level;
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

static void input(void)
{
    uint32_t btn = plat_buttons(), down = btn & ~ui.btn, keys = plat_keys(), kdown = keys & ~ui.keys;
    int32_t e = plat_enc(EN_SELECT), g = plat_enc(EN_ALGO), k1 = plat_enc(EN_K1), k2 = plat_enc(EN_K2);
    int i;
    ui.btn = btn;
    ui.keys = keys;
    if (e || g || k1 || k2 || down || kdown)
        ui.redraw = 1;
    if (down >> B_GLO & 1u) {
        int on = plat_wifi_state() == WIFI_OFF;
        plat_wifi_on(on);
        app_say("WIFI", on ? "ON" : "OFF");
    }
    if (ui.screen == S_MAIN) {
        for (i = 0; i < 16; i++)
            if (kdown >> WHITE[i] & 1u)
                steps[ui.sel] ^= (uint16_t)(1u << i);
        for (i = 0; i < NLANE; i++)
            if (kdown >> BLACK[i] & 1u) {
                ui.sel = i;
                trig[i] = 1;
            }
        if (e)
            ui.sel = (int)clamp(ui.sel + e, 0, NLANE - 1);
        if (k1)
            bpm = (uint8_t)clamp((int32_t)bpm + k1, 50, 220);
        if (k2)
            len = (uint8_t)clamp((int32_t)len + k2, 1, 16);
        if (down >> B_PLAY & 1u) {
            if (!playing)
                restart = 1;
            playing = !playing;
        }
        if (down >> B_REC & 1u)
            roll(0xFFu & ~(uint32_t)ui.lock);
        if (down >> B_FX & 1u)
            roll(1u << ui.sel);
        if (down >> B_SAVE & 1u) {
            ui.lock ^= (uint8_t)(1u << ui.sel);
            app_say(LANE[ui.sel].name, ui.lock >> ui.sel & 1u ? "LOCKED" : "UNLOCKED");
        }
        if (down >> B_HOME & 1u)
            steps[ui.sel] = 0;
        if (down >> B_SEL & 1u) {
            ui.screen = S_NETS;
            ui.wnet = 0;
            if (plat_wifi_scan() != 0)
                app_say("WIFI IS OFF", "GLO TURNS IT ON");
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
}
void app_input_only(void) { input(); }

/* ---- lights: the lane's steps on the white keys, the step playing blinking; the lane picked on its black key, the
 * lanes with a sound dim */
static void lights(void)
{
    uint32_t keys = 0, dimk = 0, btn = 0, dimb = 1u << B_REC, mid = 0, h;
    uint16_t st = steps[ui.sel];
    int i;
    for (i = 0; i < 16; i++) {
        if (i >= len)
            continue;
        if (st >> i & 1u)
            keys |= 1u << WHITE[i];
    }
    if (playing) {
        uint32_t p = 1u << WHITE[playhead % 16u];
        if (keys & p)
            keys &= ~p;                  /* a step on goes dark as it plays */
        else
            mid |= p;
        btn |= 1u << B_PLAY;
    }
    for (i = 0; i < NLANE; i++)
        if (slot[i].cur.d)
            dimk |= 1u << BLACK[i];
    keys |= 1u << BLACK[ui.sel];
    if (ui.lock >> ui.sel & 1u)
        btn |= 1u << B_SAVE;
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
    cv_begin(240, ROW, C_BLACK);
    cv_text(4, 0, &FONT_XS, t, c);
    if (right)
        cv_text(236 - text_w(&FONT_XS, right), 0, &FONT_XS, right, rc);
    cv_blit(0, (uint32_t)y);
}

#define LANE_Y 24
#define LANE_H 20
#define CELL_X 50
#define CELL_W 11

static void draw_main(void)
{
    char t[48], v[32], *q;
    int l, i, st = plat_wifi_state();
    uint32_t now = plat_ms();
    /* the top: the name, the tempo, the length; the WiFi */
    cv_begin(240, 20, C_BLACK);
    cv_text(4, 2, &FONT_S, "DICE", APP_SPLASH_RGB);
    put(put_int(put(put_int(t, bpm), " BPM  "), len), len == 1 ? " STEP" : " STEPS");
    cv_text(56, 4, &FONT_XS, t, C_TXT);
    v[0] = 0;
    if (net_busy())
        put(put_int(put(put_int(v, ld.kit_got), "/"), ld.kit_n), " LOADING");
    else if (st == WIFI_CONNECTED)
        put(v, "WIFI");
    else
        put(v, st >= 0 && st <= WIFI_FAILED ? STATE[st] : "?");
    cv_text(236 - text_w(&FONT_XS, v), 4, &FONT_XS, v, st == WIFI_CONNECTED ? C_MID : C_LOW);
    cv_blit(0, 0);
    /* the lanes */
    for (l = 0; l < NLANE; l++) {
        int sel = l == ui.sel, ls = ld.state[l];
        uint16_t bg = sel ? C_SELBG : C_BLACK, s = steps[l];
        cv_begin(240, LANE_H, bg);
        if (sel)
            cv_rect(0, 0, 2, LANE_H, LANE[l].rgb);
        cv_text(5, 4, &FONT_XS, LANE[l].name,
                ls == LS_LOADING ? ((now / 250u) & 1u ? LANE[l].rgb : C_LOW) : slot[l].cur.d ? (sel ? C_TXT : LANE[l].rgb)
                : C_LOW);
        if (ui.lock >> l & 1u)
            cv_rect(40, 7, 5, 5, C_TXT);
        for (i = 0; i < 16; i++) {
            int32_t x = CELL_X + i * CELL_W;
            uint16_t c;
            if (i >= len)
                c = C_BLACK;
            else if (s >> i & 1u)
                c = LANE[l].rgb;
            else
                c = i % 4 == 0 ? C_CELL4 : C_CELL;
            cv_rect(x, 4, CELL_W - 2, 12, c);
            if (playing && i == playhead)
                cv_rect(x, 17, CELL_W - 2, 2, C_TXT);
        }
        cv_blit(0, (uint32_t)(LANE_Y + l * LANE_H));
    }
    /* the bottom: the lane picked, the last load, the keys */
    l = ui.sel;
    q = put(put(t, LANE[l].name), "  ");
    if (ld.state[l] == LS_LOADING)
        put(q, "loading...");
    else if (ui.pick[l] >= 0) {
        const char *p = LANE[l].pool[ui.pick[l]], *f = p;
        while (*p)
            if (*p++ == '/')
                f = p;
        copy(q, f, (unsigned)(sizeof t - (unsigned)(q - t)));
    } else
        put(q, "no sound yet");
    v[0] = 0;
    if (slot[l].cur.d)
        put_sec(v, slot[l].cur.n * 1000u / LANE_RATE);
    row(LANE_Y + NLANE * LANE_H + 4, t, C_TXT, v, C_MID);
    t[0] = 0;
    if (ld.why[l][0])                    /* what went wrong with this lane's last sound */
        put(put(t, "  "), ld.why[l]);
    else if (ld.kit_n && !net_busy()) {  /* the last load: how many came, how long it took */
        q = put_int(put(t, "  LOADED "), ld.kit_got);
        q = put(put_int(put(q, " OF "), ld.kit_n), " IN ");
        put_sec(q, ld.kit_ms);
    }
    row(LANE_Y + NLANE * LANE_H + 4 + ROW, t, C_MID, 0, 0);
    if (now < ui.msg_until)
        row(240 - ROW - 2, ui.msg[0], C_TXT, ui.msg[1], C_MID);
    else
        row(240 - ROW - 2, "REC DICE  FX LANE  SAVE LOCK", C_LOW, "SEL WIFI", C_LOW);
}

#define RULE "--------------------------------------"
static void draw_nets(void)
{
    int i;
    row(4, "WIFI NETWORKS", C_TXT, plat_wifi_state() == WIFI_OFF ? "WIFI OFF" : STATE[plat_wifi_state()], C_MID);
    row(4 + ROW, RULE, C_LOW, 0, 0);
    for (i = 0; i < 14; i++) {
        char ssid[33], t[48], r[24];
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
    static int last_screen = -1;
    static uint8_t last_head = 0xFF;
    uint32_t now = plat_ms();
    input();
    if (!ui.rolled_once && plat_wifi_state() == WIFI_CONNECTED && !net_busy())
        roll(0xFFu);                     /* the first kit, as soon as there is a network */
    if (ld.done) {
        ld.done = 0;
        ui.redraw = 1;
    }
    if (playhead != last_head || net_busy()) {
        last_head = playhead;
        if (ui.screen == S_MAIN && now - last_draw > 40u)
            ui.redraw = 1;
    }
    if (now - last_draw > 500u || (ui.msg_until && now >= ui.msg_until)) {
        if (now >= ui.msg_until)
            ui.msg_until = 0;
        ui.redraw = 1;
    }
    if (ui.screen != last_screen) {
        lcd_fill(0, 0, 240, 240, C_BLACK);
        last_screen = ui.screen;
        ui.redraw = 1;
    }
    lights();
    if (ui.redraw) {
        ui.redraw = 0;
        last_draw = now;
        if (ui.screen == S_MAIN)
            draw_main();
        else if (ui.screen == S_NETS)
            draw_nets();
        else
            draw_pass();
    }
}

#ifdef PLAT_HOST
/* ---- the host simulator and the browser: no lwIP (net.c is the device's); the same conv.c makes the sounds. On the
 * computer the files come from a folder of sample-pi's one-shots (DICE_SAMPLES, default samples/); in the browser
 * the page fetches them (web/emu/app.js: from GitHub, as the FM-1 does, or from a copy beside the page where GitHub
 * cannot be reached) and the worklet hands the bytes in (web/emu/app_worklet.js, the dice_web_* below) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "conv.c"

typedef struct {
    const uint8_t *p;
    size_t n, at;
} host_mem_t;
static int host_rd(void *ctx, void *b, unsigned k)
{
    host_mem_t *m = ctx;
    if (k > m->n - m->at)
        k = (unsigned)(m->n - m->at);
    memcpy(b, m->p + m->at, k);
    m->at += k;
    return (int)k;
}

#ifdef PLAT_WEB
/* (plat_host.c makes __attribute__ nothing, for the device's sections: back for these exports, then away again) */
#pragma push_macro("__attribute__")
#undef __attribute__
#define DICE_EXPORT __attribute__((used, visibility("default")))
static struct {
    load_t what[NLANE];
    uint32_t want, sent, left, t0;
} web;
int net_busy(void) { return web.left != 0; }
int net_load(uint32_t mask, const load_t *what)
{
    snd_t old;
    int l;
    if (web.left || !mask)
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
    return 0;
}
static void web_one_done(void)
{
    if (web.left && !--web.left) {
        web.want = 0;
        dice_done(plat_ms() - web.t0);
    }
}
/* the worklet's: the next lane to fetch (lane + 1, 0 none), its path on raw.githubusercontent.com */
DICE_EXPORT int dice_web_want(void)
{
    int l;
    for (l = 0; l < NLANE; l++)
        if ((web.want >> l & 1u) && !(web.sent >> l & 1u)) {
            web.sent |= 1u << l;
            return l + 1;
        }
    return 0;
}
DICE_EXPORT const char *dice_web_path(int l) { return l >= 0 && l < NLANE && web.what[l].path ? web.what[l].path : ""; }
DICE_EXPORT uint8_t *dice_web_buf(uint32_t n) { return malloc(n ? n : 1u); }
DICE_EXPORT void dice_web_seed(uint32_t s) { entropy_carry ^= s; }   /* the page's randomness, at the start */
/* a file came (buf from dice_web_buf, freed here); from_copy: from the copy beside the page, not from GitHub */
DICE_EXPORT void dice_web_got(int l, uint8_t *buf, uint32_t n, uint32_t ms, int from_copy)
{
    host_mem_t m = {buf, n, 0};
    snd_t s;
    char why[32] = "";
    if (l < 0 || l >= NLANE) {
        free(buf);
        return;
    }
    if (conv_flac(host_rd, &m, web.what[l].maxn, web.what[l].level, &s, why, sizeof why) == 0) {
        dice_got(l, s, ms, n);
        if (from_copy)
            copy(ld.why[l], "a copy: no GitHub here", sizeof ld.why[l]);
    } else {
        dice_failed(l, why);
    }
    free(buf);
    web_one_done();
}
DICE_EXPORT void dice_web_fail(int l, int not_found)
{
    if (l >= 0 && l < NLANE)
        dice_failed(l, not_found ? "not found" : "no network");
    web_one_done();
}
#pragma pop_macro("__attribute__")
#else
int net_busy(void) { return 0; }
int net_load(uint32_t mask, const load_t *what)
{
    uint32_t t0 = plat_ms();
    int l;
    snd_t old;
    while (dice_take_old(&old))
        free(old.d);
    for (l = 0; l < NLANE; l++) {
        const char *dir = getenv("DICE_SAMPLES"), *p;
        char path[512], why[32] = "";
        static uint8_t buf[1 << 20];
        host_mem_t m = {buf, 0, 0};
        snd_t s;
        FILE *f;
        if (!(mask >> l & 1u))
            continue;
        dice_loading(l);
        p = strstr(what[l].path, "one-shots/");
        snprintf(path, sizeof path, "%s/%s", dir ? dir : "samples", p ? p + 10 : what[l].path);
        f = fopen(path, "rb");
        if (!f) {
            dice_failed(l, "no file");
            continue;
        }
        m.n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        if (conv_flac(host_rd, &m, what[l].maxn, what[l].level, &s, why, sizeof why) == 0)
            dice_got(l, s, 1, (uint32_t)m.n);
        else
            dice_failed(l, why);
    }
    dice_done(plat_ms() - t0);
    return 0;
}
#endif
#endif
