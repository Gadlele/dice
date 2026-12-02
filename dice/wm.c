/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* The big die, in 3D (included by app.c, before the drawing): at power-on it tumbles in, lands on six, turns to face
 * us, and the six's pips (lying: two rows of three) light in turn as a sequencer's steps before the name shows;
 * then, on every screen, a watermark: the same die, faint, behind everything, turning a quarter a bar, swelling on each beat, tumbling while a roll downloads. It is
 * drawn into each strip just before it goes to the screen (cv_blit, below, does it), so it needs no picture of its
 * own: a cube's faces worked out pixel by pixel. */

static const uint16_t DIE_PIPS[7] = {0, 0x10, 0x44, 0x54, 0x145, 0x155, 0x1C7};   /* 3 x 3, bit 0 top left (the six
                                                                                * lying: two rows of three) */

/* A cube seen from the front (orthographic), turned by three angles; its faces as a die's, opposite ones adding up
 * to seven (6 at the front when it is not turned). A face projects to a parallelogram: centre C, half-edges U and V on
 * the screen, so a pixel's place on the face is the inverse of that 2 x 2 map. 32-bit integers throughout (Q15). */
typedef struct {
    int32_t cx, cy, hs;                  /* its centre on the screen, half its side */
    uint32_t ax, ay, az;                 /* its turn about x, y, z: 32-bit phases */
} bigdie_t;

typedef struct {
    int32_t cx, cy, ux, uy, vx, vy, inv, lit;   /* a visible face: C, U, V, 2^20 / det, its light 0..256 */
    int face;
} dface_t;

static void rot3(int32_t v[3], uint32_t ax, uint32_t ay, uint32_t az)
{
    int32_t c, s, a, b;
    c = fx_sin(az + 0x40000000u), s = fx_sin(az);                     /* about z */
    a = (v[0] * c - v[1] * s) >> 15, b = (v[0] * s + v[1] * c) >> 15, v[0] = a, v[1] = b;
    c = fx_sin(ax + 0x40000000u), s = fx_sin(ax);                     /* about x */
    a = (v[1] * c - v[2] * s) >> 15, b = (v[1] * s + v[2] * c) >> 15, v[1] = a, v[2] = b;
    c = fx_sin(ay + 0x40000000u), s = fx_sin(ay);                     /* about y */
    a = (v[0] * c + v[2] * s) >> 15, b = (v[2] * c - v[0] * s) >> 15, v[0] = a, v[2] = b;
}

/* the faces turned towards the eye (three at most) */
static int die_faces(const bigdie_t *d, dface_t f[3])
{
    static const int8_t F[6][10] = {     /* normal, e1, e2 (x y z each), the face's number */
        {0, 0, 1, 1, 0, 0, 0, 1, 0, 6}, {0, 0, -1, -1, 0, 0, 0, 1, 0, 1}, {1, 0, 0, 0, 0, -1, 0, 1, 0, 3},
        {-1, 0, 0, 0, 0, 1, 0, 1, 0, 4}, {0, -1, 0, 1, 0, 0, 0, 0, 1, 2}, {0, 1, 0, 1, 0, 0, 0, 0, -1, 5}};
    int k, n = 0, j;
    for (k = 0; k < 6 && n < 3; k++) {
        int32_t v[3][3], det;
        for (j = 0; j < 3; j++) {
            v[j][0] = F[k][j * 3] * 32767, v[j][1] = F[k][j * 3 + 1] * 32767, v[j][2] = F[k][j * 3 + 2] * 32767;
            rot3(v[j], d->ax, d->ay, d->az);
        }
        if (v[0][2] < 2000)              /* turned away (or edge on) */
            continue;
        f[n].cx = d->cx + ((d->hs * v[0][0]) >> 15), f[n].cy = d->cy + ((d->hs * v[0][1]) >> 15);
        f[n].ux = (d->hs * v[1][0]) >> 15, f[n].uy = (d->hs * v[1][1]) >> 15;
        f[n].vx = (d->hs * v[2][0]) >> 15, f[n].vy = (d->hs * v[2][1]) >> 15;
        det = f[n].ux * f[n].vy - f[n].vx * f[n].uy;
        if (det > -48 && det < 48)
            continue;
        f[n].inv = (1 << 20) / det;
        f[n].lit = 96 + ((v[0][2] * 2 - v[0][1] - v[0][0] / 2) >> 9) * 160 / 160;   /* facing us, lit from above left */
        f[n].lit = f[n].lit < 40 ? 40 : f[n].lit > 256 ? 256 : f[n].lit;
        f[n].face = F[k][9];
        n++;
    }
    return n;
}

/* where the screen's pixel x, y falls: 0 off the die; else 1 the face, 2 a pip, 3 an edge; *lit the face's light */
static int die_px(const dface_t *f, int n, int32_t x, int32_t y, int32_t *lit, int *pi)
{
    int k;
    for (k = 0; k < n; k++) {
        int32_t dx = x - f[k].cx, dy = y - f[k].cy, a, b, aa, ab, gx, gy;
        a = ((dx * f[k].vy - dy * f[k].vx) * f[k].inv) >> 10;          /* Q10: -1024 .. 1024 across the face */
        b = ((dy * f[k].ux - dx * f[k].uy) * f[k].inv) >> 10;
        aa = a < 0 ? -a : a, ab = b < 0 ? -b : b;
        if (aa > 1024 || ab > 1024)
            continue;
        if (aa > 840 && ab > 840 && (aa - 840) * (aa - 840) + (ab - 840) * (ab - 840) > 184 * 184)
            return 0;                                                   /* (a rounded corner) */
        *lit = f[k].lit;
        if (aa > 960 || ab > 960)
            return 3;
        gx = a < -256 ? 0 : a > 256 ? 2 : 1;
        gy = b < -256 ? 0 : b > 256 ? 2 : 1;
        if (DIE_PIPS[f[k].face] >> (gy * 3 + gx) & 1u) {
            a -= (gx - 1) * 512, b -= (gy - 1) * 512;
            if (a * a + b * b <= 175 * 175) {
                *pi = f[k].face == 6 && k == 0 ? gy * 3 + gx : -1;     /* (which pip of the front 6) */
                return 2;
            }
        }
        return 1;
    }
    return 0;
}

static inline uint16_t shade(uint16_t c, int32_t lit)              /* a colour at lit / 256 */
{
    uint32_t r = (uint32_t)(c >> 11) * (uint32_t)lit >> 8, g = (uint32_t)((c >> 5) & 63u) * (uint32_t)lit >> 8,
             b = (uint32_t)(c & 31u) * (uint32_t)lit >> 8;
    return (uint16_t)(r << 11 | g << 5 | b);
}

static uint16_t die_glow;                /* the front 6's pips lit (bits as DIE_PIPS): the power-on's sequencer */

/* the die into the canvas, whose top row is screen row y0: solid (body, pip) or, with body 0, as a watermark: what
 * is under it lightened a little, more on the faces in the light, the pips left as they are */
static void die_draw(const bigdie_t *d, int32_t y0, uint16_t body, uint16_t pip)
{
    dface_t f[3];
    int n = die_faces(d, f);
    int32_t ext = d->hs * 7 / 4, x, y, lit = 0;
    int pi = -1;
    int32_t xa = d->cx - ext, xb = d->cx + ext, ya = d->cy - ext, yb = d->cy + ext;
    if (xa < 0)
        xa = 0;
    if (xb > (int32_t)cv_w - 1)
        xb = (int32_t)cv_w - 1;
    if (ya < y0)
        ya = y0;
    if (yb > y0 + (int32_t)cv_h - 1)
        yb = y0 + (int32_t)cv_h - 1;
    for (y = ya; y <= yb; y++)
        for (x = xa; x <= xb; x++) {
            int at = die_px(f, n, x, y, &lit, &pi);
            uint16_t *p = &cv_px[(uint32_t)(y - y0) * cv_w + (uint32_t)x];
            if (!at)
                continue;
            if (body) {
                *p = swap16(at == 2 ? (pi >= 0 && (die_glow >> pi & 1u) ? C_WHITE : pip) : shade(body, at == 3 ? lit * 3 / 4 : lit));
            } else if (at != 2) {        /* lighten towards white: up to an eighth, by the face's light */
                uint32_t c = swap16(*p), r = c >> 11, g = (c >> 5) & 63u, b = c & 31u, k = (uint32_t)lit / 9u + 6u;
                if (at == 3)
                    k += 6u;
                r += (31u - r) * k >> 8;
                g += (63u - g) * k >> 8;
                b += (31u - b) * k >> 8;
                *p = swap16((uint16_t)(r << 11 | g << 5 | b));
            }
        }
}

/* ---- the watermark: where it is now (wm_update, once a frame), drawn into every strip that goes out */
static bigdie_t wm = {120, 128, 54, 0x0C000000u, 0x0C000000u, 0};
static int wm_on = 0;                  /* (the watermark: off, kept for a later idea) */
static void wm_update(uint32_t now)
{
    static uint32_t spin = 0x0C000000u;
    uint32_t step = playhead, beat = step & 3u;
    if (net_busy()) {                    /* a roll: it tumbles */
        spin += 0x03000000u;
        wm.ay = spin, wm.ax = spin * 2u + 0x0C000000u, wm.az = spin >> 1;
        wm.hs = 54;
        return;
    }
    wm.az = 0;
    wm.ax = 0x0C000000u;                 /* (tilted towards us a little: the top shows) */
    if (!playing) {
        wm.hs = 54;
        wm.ay = spin;
        return;
    }
    wm.hs = 50 + (int32_t)(beat == 0 ? (step % 16u == 0u ? 12u : 9u) : beat == 1 ? 5u : beat == 2 ? 2u : 0u);
    spin = 0x0C000000u + (uint32_t)(step % 16u) * (0x40000000u / 16u);   /* a quarter turn a bar */
    wm.ay = spin;
}
static void wm_blit(uint32_t x, uint32_t y)
{
    if (wm_on && x == 0u && cv_w == 240u)
        die_draw(&wm, (int32_t)y, 0, 0);
    (cv_blit)(x, y);
}
#define cv_blit(x, y) wm_blit((x), (y))

/* ---- power-on: the die rolls in and settles, the name under it (INTRO_MS) */
#define INTRO_MS 3050u
static void draw_intro(uint32_t t)       /* t: ms since the start */
{
    bigdie_t d = {120, 100, 46, 0, 0, 0};
    int32_t y, fall = t < 700u ? (int32_t)(700u - t) : 0, k;
    uint32_t slow = t < 1200u ? 1200u - t : 0;
    d.cy = 100 - fall * fall / 2600;                                     /* it drops in */
    if (t >= 700u && t < 900u) {                                         /* and bounces once */
        k = (int32_t)(t - 700u) - 100;
        d.cy -= (10000 - k * k) / 500;
    }
    {   /* tumbling, slower and slower, to 6; landed a little turned, it then faces us: only the six shows */
        uint32_t f = t < 1150u ? 256u : t > 1400u ? 0u : (1400u - t) * 256u / 250u;
        d.ax = (0x0B000000u >> 8) * f + slow * slow * 1100u;
        d.ay = 0u - (0x0E000000u >> 8) * f + slow * slow * 700u;
    }
    d.az = slow * slow * 300u;
    {   /* landed on 6: its pips light in turn as a sequencer's steps, twice round, then all together */
        static const uint8_t ORDER[6] = {0, 1, 2, 6, 7, 8};             /* the top row, then the bottom */
        die_glow = 0;
        if (t >= 1450u && t < 2530u)
            die_glow = (uint16_t)(1u << ORDER[(t - 1450u) / 90u % 6u]);
        else if (t >= 2530u && t < 2850u)
            die_glow = 0x1C7;
    }
    for (y = 0; y < 240; y += 40) {
        cv_begin(240, 40, C_BLACK);
        die_draw(&d, y, RGB(255, 181, 71), RGB(20, 14, 6));
        if (t > 2530u) {                                                 /* the name, with the six lit together */
            uint32_t a = t - 2530u > 300u ? 300u : t - 2530u;
            uint16_t c = RGB(255 * a / 300u, 181 * a / 300u, 71 * a / 300u);
            cv_oy = -y;
            cv_text(120 - text_w(&FONT_L, "DICE") / 2, 178, &FONT_L, "DICE", c);
            cv_oy = 0;
        }
        (cv_blit)(0, (uint32_t)y);
    }
}
