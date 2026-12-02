/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* DICE's screens (included by app.c): the main one, PUNCH IN, PATTERN; what they share (the top line, the knobs as
 * on the panel, the keys' line, a step's rounded box, a die, a padlock); each lane's sound drawn */
static uint16_t dim(uint16_t c)                              /* a colour at half */
{
    return (uint16_t)(((c >> 1) & 0x7BEFu));
}
static uint16_t quarter(uint16_t c)                          /* a colour at a quarter */
{
    return (uint16_t)(((c >> 2) & 0x39E7u));
}
static uint16_t light(uint16_t c)                            /* half way to white */
{
    return (uint16_t)(((c >> 1) & 0x7BEFu) + 0x7BEFu);
}

#define LANE_Y 24
#define LANE_H 20
#define CELL_X 50
#define CELL_W 11
#define C_HEAD RGB(104, 114, 144)        /* the playhead's column */
#define C_HEADC RGB(150, 160, 190)       /* an empty cell in it */
#define STRIP 40                         /* a tall area drawn a strip at a time (the canvas is 48 rows at most) */
#define STRIPS(top, h, y)                                                                                         \
    for (y = 0; y < (h); y += STRIP)                                                                              \
        for (int once_ = (cv_begin(240, (uint32_t)((h) - y < STRIP ? (h) - y : STRIP), C_BLACK), cv_oy = -y, 1);  \
             once_; once_ = 0, cv_blit(0, (uint32_t)((top) + y)))          /* the playhead's column */

/* ---- each lane's sound, drawn: its loudness along its length, WF_W columns (made when it arrives) */
#define WF_W 42
static uint8_t wf[NLANE][WF_W];
static const uint8_t *wf_of[NLANE];
static uint32_t wf_at[NLANE];            /* when it came: it draws in from the left */
static int ui_moving;                    /* a sound still drawing in: draw again soon */
static void wf_make(int l)
{
    const uint8_t *d = slot[l].cur.d;
    uint32_t n = slot[l].cur.n, i;
    int32_t pred = 0, idx = 0;
    memset(wf[l], 0, WF_W);
    for (i = 0; i < n; i++) {
        int32_t code = i & 1u ? d[i >> 1] >> 4 : d[i >> 1] & 15, step = STEP[idx], vd = step >> 3, a;
        uint32_t c = i * WF_W / n;
        if (code & 4)
            vd += step;
        if (code & 2)
            vd += step >> 1;
        if (code & 1)
            vd += step >> 2;
        pred = clamp(pred + (code & 8 ? -vd : vd), -32768, 32767);
        idx = clamp(idx + IDX[code & 7], 0, 88);
        a = (pred < 0 ? -pred : pred) >> 7;
        if (a > wf[l][c])
            wf[l][c] = (uint8_t)(a > 255 ? 255 : a);
    }
}
static int lane_state(int l)
{
    return ld.state[l];
}

/* a die's face (1..6) of size s at x, y */
static void die(int32_t x, int32_t y, int32_t s, int face, uint16_t body, uint16_t pip)
{
    static const uint16_t PIPS[7] = {0, 0x10, 0x44, 0x54, 0x145, 0x155, 0x16D};   /* 3x3, bit 0 top left */
    int i;
    int32_t p = s / 6 < 2 ? 2 : s / 6, m = s / 5;
    cv_rect(x + 1, y, s - 2, s, body);
    cv_rect(x, y + 1, s, s - 2, body);
    for (i = 0; i < 9; i++)
        if (PIPS[face] >> i & 1u)
            cv_rect(x + (i % 3 == 0 ? m : i % 3 == 1 ? (s - p) / 2 : s - m - p),
                    y + (i / 3 == 0 ? m : i / 3 == 1 ? (s - p) / 2 : s - m - p), p, p, pip);
}
static void padlock(int32_t x, int32_t y, uint16_t c)       /* 7 x 9 */
{
    cv_rect(x + 1, y, 5, 1, c);
    cv_rect(x + 1, y, 1, 4, c);
    cv_rect(x + 5, y, 1, 4, c);
    cv_rect(x, y + 4, 7, 5, c);
    cv_pset(x + 3, y + 6, C_BLACK);
}

/* a step: a box with its corners cut (bg: what is behind it) */
static void cell(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c, uint16_t bg)
{
    cv_rect(x, y, w, h, c);
    if (w > 3 && h > 3) {
        cv_pset(x, y, bg);
        cv_pset(x + w - 1, y, bg);
        cv_pset(x, y + h - 1, bg);
        cv_pset(x + w - 1, y + h - 1, bg);
    }
}
/* the keys' line: "REC: dice  ARP: lane": a key's name lit, a colon, what it does in small letters, dim */
static int32_t keys_w(const char *s)
{
    char w[24];
    int32_t x = 0;
    unsigned k;
    while (*s) {
        for (k = 0; *s && *s != ' ' && k < sizeof w - 1u; k++)
            w[k] = *s++;
        w[k] = 0;
        x += text_w(&FONT_XS, w);
        if (*s == ' ' && s[1] == ' ')
            x += 6, s += 2;
        else if (*s == ' ')
            x += 1, s++;
    }
    return x;
}
static void keys(int y, const char *s)
{
    char w[24];
    int32_t x;
    unsigned k;
    int key = 1;
    cv_begin(240, ROW, C_BLACK);
    x = 120 - keys_w(s) / 2;
    while (*s) {
        for (k = 0; *s && *s != ' ' && k < sizeof w - 1u; k++)
            w[k] = *s++;
        w[k] = 0;
        x = cv_text(x, 0, &FONT_XS, w, key ? RGB(225, 225, 230) : C_MID);
        if (k && w[k - 1u] == ':')
            key = 0;
        if (*s == ' ' && s[1] == ' ')
            x += 6, s += 2, key = 1;
        else if (*s == ' ')
            x += 1, s++;
    }
    cv_blit(0, (uint32_t)y);
}

static void draw_top(const char *title)
{
    char t[48], v[32];
    int st = plat_wifi_state(), busy = net_busy();
    uint32_t now = plat_ms();
    int32_t tx;
    int home = title[0] == 'D';          /* (the home screen: the name in the middle) */
    int32_t rx;
    uint32_t ph = playhead;
    cv_begin(240, 22, C_BLACK);
    tx = home ? 120 - (17 + text_w(&FONT_S, title) ) / 2 : 4;
    if (busy)
        die(tx, 4, 12, (int)(now / 90u % 6u) + 1, C_ON, C_BLACK);
    else if (playing && ph % 4u == 0u)   /* the beat: the die swells a pixel, lit; the bar's first white */
        die(tx - 1, 3, 14, 5, ph % 16u == 0u ? C_WHITE : light(APP_SPLASH_RGB), C_BLACK);
    else
        die(tx, 4, 12, 5, APP_SPLASH_RGB, C_BLACK);
    if (playing && !(perf_mute & 1u)) {  /* under the header, the kick's line: lit on a kick, fading over two steps */
        uint32_t d;
        for (d = 0; d < 3u; d++) {
            uint8_t v = vel[L_KICK][(ph + len - d) % len];
            if (v) {
                uint16_t k = LANE[L_KICK].rgb;
                cv_rect(0, 20, 240, 2, d == 0 ? (v >= 127 ? light(k) : k) : d == 1 ? dim(k) : quarter(k));
                break;
            }
        }
    }
    cv_text(tx + 17, 2, &FONT_S, title, APP_SPLASH_RGB);
    {
        char *q = put(put_int(t, bpm), " BPM ");
        put(put_int(q, len), " ST");
    }
    cv_text(home ? 4 : tx + 17 + text_w(&FONT_S, title) + 8, 4, &FONT_XS, t, C_TXT);
    v[0] = 0;
    if (busy)
        put(v, "ROLLING");
    else if (st == WIFI_CONNECTED)
        put(v, "WIFI");
    else
        put(v, st >= 0 && st <= WIFI_FAILED ? STATE[st] : "?");
    rx = 236 - text_w(&FONT_XS, v);
    cv_text(rx, 4, &FONT_XS, v, busy ? C_ON : st == WIFI_CONNECTED ? C_MID : C_LOW);
    if (pages() > 1) {                   /* the pages: a dot each, the one shown lit, before the WiFi */
        int p;
        for (p = 0; p < pages(); p++)
            cell(rx - 8 - (pages() - p) * 6, 8, 4, 4, p == ui.page ? C_TXT : C_LOW, C_BLACK);
    }
    cv_blit(0, 0);
}

static void draw_lanes(void)
{
    int l, i;
    uint32_t now = plat_ms(), base = (uint32_t)ui.page * 16u;
    ui_moving = 0;
    for (l = 0; l < NLANE; l++) {
        int sel = l == ui.sel, ls = lane_state(l);
        uint16_t bg = sel ? C_SELBG : C_BLACK, rgb = LANE[l].rgb;
        cv_begin(240, LANE_H, bg);
        if (sel)
            cv_rect(0, 0, 2, LANE_H, rgb);
        if (slot[l].cur.d && wf_of[l] != slot[l].cur.d) {
            wf_of[l] = slot[l].cur.d;
            wf_make(l);
            wf_at[l] = now;
        }
        if (ls == LS_LOADING) {          /* rolling: a die turning in the lane's colour */
            die(14, 3, 14, (int)((now / 110u + (uint32_t)l * 3u) % 6u) + 1, dim(rgb), bg);
        } else {
            uint32_t shown = slot[l].cur.d ? (now - wf_at[l]) / 8u : 0;   /* (it draws in, in a third of a second) */
            if (slot[l].cur.d && shown < WF_W)
                ui_moving = 1;
            for (i = 0; i < WF_W && (uint32_t)i < shown; i++) {
                int32_t h = 0;
                while (h < 9 && (h + 1) * (h + 1) * 220 <= wf[l][i] * 81)   /* (a square root: the tails show) */
                    h++;
                if (h > 9)
                    h = 9;
                if (wf[l][i] && h < 1)
                    h = 1;
                if (h)
                    cv_rect(3 + i, 10 - h, 1, 2 * h, sel ? quarter(rgb) + quarter(rgb) : quarter(rgb));
            }
            cv_text(5, 4, &FONT_XS, LANE[l].name, slot[l].cur.d ? (sel ? C_TXT : rgb) : C_LOW);
        }
        if (ui.lock >> l & 1u)
            padlock(38, 5, C_TXT);
        for (i = 0; i < 16; i++) {
            uint32_t st = base + (uint32_t)i;
            int32_t x = CELL_X + i * CELL_W;
            uint8_t v = vel[l][st];
            int head = playing && st == playhead;
            if (st >= len)
                continue;
            if (head)                    /* the playhead: a column through every lane */
                cv_rect(x - 1, 0, CELL_W, LANE_H, C_HEAD);
            if (v)
                cell(x, v >= 90 ? 4 : 8, CELL_W - 2, v >= 90 ? 12 : 8,
                     head ? light(rgb) : v >= 90 ? rgb : dim(rgb), head ? C_HEAD : bg);     /* (a hit flashes) */
            else
                cv_rect(x, 4, CELL_W - 2, 12, head ? C_HEADC : st % 4u == 0u ? C_CELL4 : C_CELL);
        }
        cv_blit(0, (uint32_t)(LANE_Y + l * LANE_H));
    }
}

/* a knob as on the panel: an arc of 270 degrees from the bottom left, lit as far as the value (0..256) */
static void knob(int32_t cx, int32_t cy, int32_t r, uint32_t v, uint16_t c)
{
    uint32_t a;
    for (a = 0; a <= 256u; a += 2u) {
        uint32_t ph = 0x60000000u + a * (0xC0000000u / 256u);   /* 135 degrees .. 405 */
        int32_t s = fx_sin(ph), co = fx_sin(ph + 0x40000000u), k;
        for (k = r - 2; k <= r; k++)
            cv_pset(cx + (co * k + 16384) / 32768, cy + (s * k + 16384) / 32768, a <= v ? c : C_CELL4);
    }
    {   /* the pointer */
        uint32_t ph = 0x60000000u + v * (0xC0000000u / 256u);
        int32_t s = fx_sin(ph), co = fx_sin(ph + 0x40000000u);
        cv_line(cx, cy, cx + co * (r - 3) / 32768, cy + s * (r - 3) / 32768, C_TXT);
    }
}

/* four knobs in a row, as on the panel: what each does, its value, an arc as far as it is turned (0..256) */
static void knob_strip(uint32_t y, const char *const name[4], char val[4][16], const uint32_t a[4], const uint16_t c[4])
{
    int k;
    cv_begin(240, 26, C_BLACK);
    for (k = 0; k < 4; k++) {
        int32_t x = 2 + k * 60;
        knob(x + 10, 13, 10, a[k], c[k]);
        cv_text(x + 23, 1, &FONT_XS, name[k], C_LOW);
        cv_text(x + 23, 13, &FONT_XS, val[k], C_TXT);
    }
    cv_blit(0, y);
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
    if (lane_state(l) == LS_LOADING)
        put(q, "rolling...");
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
    {   /* the four knobs, drawn as on the panel: what each does, its value */
        static const char *const KN[4] = {"SWING", "STEPS", "REV", "DELAY"};
        char kv[4][16];
        uint32_t ka[4];
        uint16_t kc[4] = {C_ON, C_TXT, rv_send ? RGB(176, 146, 255) : C_LOW,
                          RGB(90, 200, 245)};
        put(put_int(kv[0], swing), "%");
        ka[0] = (swing - 50u) * 256u / 25u;
        put_int(kv[1], len);
        ka[1] = len * 256u / 64u;
        put_int(kv[2], rv_send);
        ka[2] = rv_send * 256u / 127u;
        put(kv[3], dl_send ? DL_NAME[dl_div] : "OFF");
        ka[3] = dl_send * 256u / 127u;
        if (!fx_ok) {
            put(kv[2], "NO RAM");
            put(kv[3], "NO RAM");
            ka[2] = ka[3] = 0;
        }
        knob_strip(LANE_Y + NLANE * LANE_H + 2 + ROW + 1, KN, kv, ka, kc);
    }
    if (now < ui.msg_until)
        row(240 - ROW - 1, ui.msg[0], C_TXT, ui.msg[1], C_MID);
    else
        keys(240 - ROW - 1, "REC: dice  ARP: lane  SAVE: lock  SEQ: pattern");   /* (PRESET: BPM) */
}

/* FX held: the effect held, big; the map of the white keys, small; the mutes; the macros */
static void fx_icon(uint32_t e, uint32_t now, int32_t x0, int32_t w)   /* the picture of effect e: x0 .. x0 + w, 4 .. 64 */
{
    int32_t i, y0 = 4, h = 60, cy = y0 + h / 2, mx = x0 + w / 2;
    uint16_t c = C_ON, d = RGB(110, 80, 40);
    switch (e) {
    case PF_R8: case PF_R16: case PF_R32: {      /* the slice, again and again */
        int32_t n = e == PF_R8 ? 4 : e == PF_R16 ? 8 : 16, k;
        for (k = 0; k < n; k++)
            for (i = 0; i < w / n - 2; i++) {
                int32_t a = (h / 2 - 4) * (w / n - 2 - i) / (w / n - 2);
                cv_rect(x0 + k * w / n + i, cy - a, 1, 2 * a + 1, k == (int32_t)(now / 120u % (uint32_t)n) ? C_TXT : c);
            }
        break;
    }
    case PF_REV:                                 /* a hit backwards: it swells, it stops; the arrow */
        for (i = 0; i < w; i++) {
            int32_t a = (h / 2 - 6) * i / w * i / w;
            cv_rect(x0 + i, cy - a, 1, 2 * a + 1, i * 2 > w ? c : d);
        }
        cv_line(x0, y0 + 4, x0 + 30, y0 + 4, C_TXT);
        cv_line(x0, y0 + 4, x0 + 6, y0, C_TXT);
        cv_line(x0, y0 + 4, x0 + 6, y0 + 8, C_TXT);
        break;
    case PF_LPF: case PF_HPF: {                  /* the filter's curve, its cutoff moving with FILTER */
        int32_t fc = w / 2 + perf_k[0] * (w / 3) / 100, prev = 0;
        for (i = 0; i < w; i++) {
            int32_t dx = e == PF_LPF ? i - fc : fc - i, y = dx > 0 ? dx * dx / 30 : 0, b = 6 - (dx < 0 ? -dx : dx) * 6 / 8;
            if (b > 0)
                y -= b;                                        /* (the resonance's bump) */
            y = clamp(y, -6, h - 14);
            cv_rect(x0 + i, y0 + 14 + y, 1, h - 14 - y, d);
            if (i)
                cv_line(x0 + i - 1, y0 + 14 + prev, x0 + i, y0 + 14 + y, c);
            prev = y;
        }
        break;
    }
    case PF_TAPE: {                              /* slower and slower, lower and lower */
        uint32_t ph = 0;
        int32_t py = cy;
        for (i = 0; i < w; i++) {
            int32_t a = (h / 2 - 4) * (w - i) / w, y;
            ph += (uint32_t)(w - i) * 0x00C00000u;
            y = cy - fx_sin(ph) * a / 32768;
            if (i)
                cv_line(x0 + i - 1, py, x0 + i, y, c);
            py = y;
        }
        break;
    }
    case PF_FRZ:                                 /* a snowflake */
        for (i = 0; i < 6; i++) {
            uint32_t ph = (uint32_t)i * 0x2AAAAAAAu;
            int32_t s = fx_sin(ph), co = fx_sin(ph + 0x40000000u), r = (w < h ? w : h) / 2 - 2;
            cv_line(mx, cy, mx + co * r / 32768, cy + s * r / 32768, C_TXT);
            cv_line(mx + co * r * 2 / 3 / 32768, cy + s * r * 2 / 3 / 32768,
                    mx + fx_sin(ph + 0x40000000u + 0x15555555u) * r / 32768,
                    cy + fx_sin(ph + 0x15555555u) * r / 32768, RGB(150, 210, 255));
        }
        break;
    case PF_OUP: case PF_ODN: {                  /* the arrow */
        int32_t up = e == PF_OUP, t = up ? y0 + 2 : y0 + h - 2, b = up ? y0 + h - 2 : y0 + 2;
        cv_rect(mx - 6, up ? t + 20 : b, 12, h - 24, c);
        for (i = 0; i < 22; i++)
            cv_rect(mx - 22 + i, up ? t + i : t - i, 2 * (22 - i), 1, c);
        break;
    }
    case PF_FLG: case PF_PHS: {                  /* the notches sweeping */
        uint32_t sw = now * 0x00400000u;
        int32_t py = 0;
        for (i = 0; i < w; i++) {
            int32_t y = cy - (fx_sin((uint32_t)i * (e == PF_FLG ? 0x08000000u : 0x03000000u) + sw) >> 10);
            if (i)
                cv_line(x0 + i - 1, py, x0 + i, y, c);
            py = y;
        }
        break;
    }
    case PF_RTHR: {                              /* the hit, then the room: a dense tail, dying away */
        uint32_t r = 0x1234567u;
        cv_rect(x0 + 2, cy - (h / 2 - 4), 5, h - 8, C_TXT);
        for (i = 10; i < w; i += 2) {
            int32_t a = (h / 2 - 6) * (w - i) / w * (w - i) / w;
            r = r * 1103515245u + 12345u;
            a = a * (int32_t)(8u + (r >> 28)) / 24;
            cv_rect(x0 + i, cy - a, 1, 2 * a + 1, RGB(176, 146, 255));
        }
        break;
    }
    case PF_ETHR: {                              /* the hit, and its echoes, fainter */
        int32_t k;
        for (k = 0; k < 5; k++) {
            int32_t a = (h / 2 - 4) * (5 - k) / 5;
            cv_rect(x0 + 4 + k * (w - 10) / 5, cy - a, 6, 2 * a + 1, k ? RGB(90, 200, 245) : C_TXT);
        }
        break;
    }
    default:                                     /* nothing held: the keys */
        for (i = 0; i < 8; i++)
            cell(x0 + i * w / 8, y0 + 18, w / 8 - 2, 30, C_CELL4, C_BLACK);
        break;
    }
}
static void draw_fx(void)
{
    static const char *const SHORT[PF_N] = {"R 1/8", "R 1/16", "R 1/32", "REV", "LPF", "HPF", "TAPE", "FRZ",
                                            "OCT+", "OCT-", "FLNG", "PHAS", "RVB", "ECHO"};
    int i;
    uint32_t now = plat_ms(), e = PF_N;
    char t[48];
    uint32_t held[4];
    int n = 0;
    for (i = 0; i < (int)PF_N; i++)      /* the effects held (four at most shown) */
        if (pf.act >> i & 1u) {
            e = (uint32_t)i;
            if (n < 4)
                held[n++] = (uint32_t)i;
        }
    draw_top("PUNCH IN");
    {
        int32_t y;
        STRIPS(22, 86, y) {              /* one held: big, its name under it; more: side by side, their short names */
            if (n <= 1) {
                const char *nm = e < PF_N ? PF_NAME[e] : "HOLD A WHITE KEY";
                const felucca_font_t *f = e < PF_N ? &FONT_M : &FONT_XS;
                fx_icon(e, now, 60, 120);
                cv_text(120 - text_w(f, nm) / 2, 66, f, nm, e < PF_N ? C_TXT : C_LOW);
            } else {
                int j;
                int32_t cw = 236 / n;
                for (j = 0; j < n; j++) {
                    int32_t x = 2 + j * cw;
                    fx_icon(held[j], now, x + 6, cw - 12);
                    cv_text(x + cw / 2 - text_w(&FONT_S, SHORT[held[j]]) / 2, 68, &FONT_S, SHORT[held[j]], C_TXT);
                    if (j)
                        cv_rect(x, 10, 1, 70, C_CELL4);
                }
            }
        }
    }
    for (i = 0; i < 4; i++) {            /* the 16 white keys, 4 by 4 */
        int c;
        cv_begin(240, 15, C_BLACK);
        for (c = 0; c < 4; c++) {
            uint32_t k = (uint32_t)(i * 4 + c), ef = PF_MAP[k];
            int32_t x = 2 + c * 59;
            int on = ef < PF_N && (pf.act >> ef & 1u);
            cell(x, 1, 57, 13, on ? C_ON : C_CELL, C_BLACK);
            put(put(put_int(t, (int32_t)k + 1), " "), ef < PF_N ? SHORT[ef] : "-");
            cv_text(x + 3, 2, &FONT_XS, t, on ? C_BLACK : ef < PF_N ? C_MID : C_LOW);
        }
        cv_blit(0, (uint32_t)(110 + i * 15));
    }
    cv_begin(240, 18, C_BLACK);
    for (i = 0; i < NLANE; i++) {        /* the lanes, the muted ones dark */
        int m = perf_mute >> i & 1u;
        cv_rect(4 + i * 29, 2, 26, 14, m ? C_CELL : LANE[i].rgb);
        {
            static const char *const SH[NLANE] = {"KICK", "SNR", "CLAP", "HC", "HO", "TOM", "PERC", "CYM"};
            cv_text(6 + i * 29, 4, &FONT_XS, SH[i], m ? C_LOW : C_BLACK);
        }
    }
    cv_blit(0, 172);
    {
        static const char *const MK[4] = {"FILTER", "CRUSH", "THROW", "DEPTH"};
        int k;
        cv_begin(240, 26, C_BLACK);
        for (k = 0; k < 4; k++) {
            int32_t x = 2 + k * 60, val = perf_k[k];
            uint32_t a = k == 0 ? (uint32_t)(val + 100) * 256u / 200u : (uint32_t)val * 256u / 100u;
            knob(x + 10, 13, 10, a, C_ON);
            cv_text(x + 23, 1, &FONT_XS, MK[k], C_LOW);
            put_int(t, val);
            cv_text(x + 23, 13, &FONT_XS, t, C_TXT);
        }
        cv_blit(0, 192);
    }
    keys(240 - ROW - 1, "WHITE: effects  BLACK: mute  K1-4: macros");
}

/* SEQ: PATTERN: the generator's values; the whole pattern, small (up to 64
 * steps): a lane a row, its colour at the left, the one picked on a lighter ground, the playhead a column */
static void param(int y, const char *key, const char *what, const char *val, int32_t frac, int on)
{
    int32_t x;
    cv_begin(240, ROW, C_BLACK);
    x = cv_text(4, 0, &FONT_XS, key, C_MID);
    cv_text(x + 5, 0, &FONT_XS, what, C_LOW);
    (void)frac;
    cv_text(236 - text_w(&FONT_XS, val), 0, &FONT_XS, val, on ? C_TXT : C_MID);
    cv_blit(0, (uint32_t)y);
}
#define GRID_Y (24 + 7 * ROW + 6)
#define GRID_H 9
static void draw_gen(void)
{
    static const char *const MODE[2] = {"ORBIT", "DRIFT"};
    char t[48];
    int l, i;
    uint32_t base = (uint32_t)ui.page * 16u;
    draw_top("PATTERN");
    put_int(t, gen.dens);
    param(24, "K1", "density", gen.dens ? t : "OFF: YOURS", gen.dens * 32, gen.dens != 0);
    put_int(t, gen.rot);
    param(24 + ROW, "K2", "rotate", t, len > 1 ? gen.rot * 256 / (len - 1) : 0, 1);
    if (gen.every)
        put(put_int(t, DG_EVERY_N[gen.every]), DG_EVERY_N[gen.every] == 1 ? " TURN" : " TURNS");
    param(24 + 2 * ROW, "K3", "mutate every", gen.every ? t : "OFF", gen.every * 256 / 5, gen.every != 0);
    put_int(t, gen.amt);
    param(24 + 3 * ROW, "K4", "amount", t, gen.amt * 256 / 127, 1);
    put_int(t, gen.feel);
    param(24 + 4 * ROW, "SELECT", "lane", gen.lane ? LANE[gen.lane - 1u].name : "ALL", -1, 1);
    param(24 + 5 * ROW, "ALGO", "feel", t, gen.feel * 256 / 127, 1);
    param(24 + 6 * ROW, "HOME", "mode", MODE[gen.mode & 1u], -1, 1);
    for (l = 0; l < NLANE; l++) {
        int sel = gen.lane ? l == (int)gen.lane - 1 : l == ui.sel;
        uint16_t bg = sel ? RGB(44, 50, 66) : C_BLACK;
        cv_begin(240, GRID_H, bg);
        cell(4, 1, 7, GRID_H - 2, LANE[l].rgb, bg);
        for (i = 0; i < len; i++) {
            int32_t x0 = 16 + i * 220 / len, x1 = 16 + (i + 1) * 220 / len, w = x1 - x0 - (len > 32 ? 0 : 1);
            uint8_t v = vel[l][i];
            int head = playing && (uint32_t)i == playhead;
            if (w < 1)
                w = 1;
            if (head)
                cv_rect(x0, 0, x1 - x0, GRID_H, C_HEAD);
            if (v)
                cell(x0, 1, w, GRID_H - 2, head ? light(LANE[l].rgb) : v >= 90 ? LANE[l].rgb : dim(LANE[l].rgb),
                     head ? C_HEAD : bg);
            else
                cv_rect(x0, 3, w, GRID_H - 6, head ? C_HEADC : i % 4 == 0 ? C_CELL4 : C_CELL);
        }
        cv_blit(0, (uint32_t)(GRID_Y + l * GRID_H));
    }
    if (pages() > 1) {                   /* the page on the keys, under the grid */
        cv_begin(240, 4, C_BLACK);
        cell(16 + (int32_t)base * 220 / len, 1, 16 * 220 / len, 3, C_MID, C_BLACK);
        cv_blit(0, GRID_Y + NLANE * GRID_H + 1);
    }
    if (plat_ms() < ui.msg_until)
        row(240 - ROW - 1, ui.msg[0], C_TXT, ui.msg[1], C_MID);
    else
        keys(240 - ROW - 1, "EDIT: dice  ENV: back  OCT: page  SEQ: home");
}
