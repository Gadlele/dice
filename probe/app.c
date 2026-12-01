/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the COSMOS contributors (COSMOS PROBE), the DICE contributors */
/* DICE PROBE (app.h), COSMOS PROBE's screens: three, white Terminus text on black.
 *   MAIN      the WiFi and the times: the tests run once when connected, PLAY runs them again, SEL the networks,
 *             REC WiFi on or off.
 *   NETWORKS  the networks around. SELECT picks, SAVE joins (a kept or open one at once, else the password),
 *             FX looks again, SEL back.
 *   PASSWORD  SELECT turns through the characters, ALGO jumps a group (abc ABC 123 #+=), PLAY adds, HOME
 *             deletes, SAVE joins, SEL back.
 * After the downloads, while the network rests, the main loop writes 40 KB (a converted kit) into the flash's data
 * area and times it, and measures the biggest block of RAM left beside WiFi (room for samples).
 * Part of the unity build (device/unity.c), after the platform: gfx.c is in scope. */

#define C_TXT C_WHITE
#define C_MID RGB(150, 150, 150)
#define C_LOW RGB(80, 80, 80)
#define ROW 13                           /* Terminus 12 (FONT_XS) and a pixel */
#define KIT_BYTES (40u * 1024u)          /* a kit of eight, already 22.05 kHz IMA ADPCM: what the FM-1 would keep */
#define FLASH_AT 0xA0000u                /* the flash test's place: the data area, away from the store (0xDA000..) */

extern uint32_t shim_heap_used, shim_heap_peak;
extern const uint32_t shim_heap_size;
extern void *malloc(unsigned long n);
extern void free(void *p);

static const char CHARS[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
                            " !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
static const uint8_t GROUP[] = {0, 26, 52, 62};   /* abc ABC 123 #+= */
#define NCHARS (sizeof CHARS - 1u)

static const char *const STATE[] = {"OFF", "STARTING", "ON", "JOINING", "ADDRESS", "CONNECTED", "FAILED"};
enum { S_MAIN, S_NETS, S_PASS };

static struct {
    int screen;
    uint32_t btn;
    int pick;                            /* the network picked in the scan's list */
    char ssid[33];                       /* the one being joined */
    char pass[64];
    int plen, ch;                        /* the password's length, the character SELECT is on */
    char msg[2][32];
    uint32_t msg_until;
    uint8_t redraw, fetched, measured;
    uint32_t last_fetch;
    uint32_t biggest;                    /* after the tests: the biggest block of RAM */
    uint32_t flash_ms;                   /* writing KIT_BYTES: erase and write */
    int flash_ok;                        /* -1 not yet, 0 failed, 1 done */
} ui = {.flash_ok = -1};

void app_init(void) {}
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i;
    (void)master_q12;
    for (i = 0; i < 2u * n; i++)
        lr[i] = 0;
}
void app_panic(void) {}

/* for BearSSL's random generator: no hardware generator is set up, so the clocks and MASTER, mixed (BearSSL
 * hashes it). Weak by a security standard; fine for weather numbers */
void cosmos_entropy(uint8_t *p, unsigned n)
{
    static uint32_t carry = 0x9E3779B9u;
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
    carry = h;
}

static void copy(char *d, const char *s, unsigned max)
{
    unsigned i;
    for (i = 0; i + 1u < max && s && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
}

void app_say(const char *a, const char *b)
{
    copy(ui.msg[0], a, sizeof ui.msg[0]);
    copy(ui.msg[1], b, sizeof ui.msg[1]);
    ui.msg_until = plat_ms() + 1500u;
    ui.redraw = 1;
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
static char *put_fix(char *d, int32_t v, int places)   /* v / 10^places, with its decimals */
{
    int32_t div = places == 2 ? 100 : 10;
    d = put_int(d, v / div);
    *d++ = '.';
    if (places == 2 && v % div < 10)
        *d++ = '0';
    return put_int(d, v % div);
}
static char *put_kb(char *d, uint32_t bytes) { return put(put_int(d, (int32_t)(bytes / 1024u)), " KB"); }

/* ---- the heap, measured from the main loop while the network rests */
static uint32_t biggest_block(void)
{
    uint32_t lo = 0, hi = shim_heap_size;
    while (hi - lo > 512u) {
        uint32_t mid = (lo + hi) / 2u;
        void *p = malloc(mid);
        if (p) {
            free(p);
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}
static void measure(void)
{
    uint8_t *b = malloc(4096);
    uint32_t off, t0, i;
    ui.biggest = biggest_block();
    ui.flash_ok = 0;
    if (b) {                             /* a kit's worth into the flash, a sector at a time, as a download would */
        for (i = 0; i < 4096u; i++)
            b[i] = (uint8_t)(i * 7u + 1u);
        t0 = plat_ms();
        for (off = 0; off < KIT_BYTES; off += 4096u)
            if (plat_data_erase(FLASH_AT + off) || plat_data_write(FLASH_AT + off, b, 4096u))
                break;
        ui.flash_ms = plat_ms() - t0;
        ui.flash_ok = off >= KIT_BYTES && plat_data(FLASH_AT) && plat_data(FLASH_AT)[1] == 8u;
        free(b);
    }
    ui.measured = 1;
    ui.redraw = 1;
}

/* ---- input */
static void join(const char *ssid, const char *pass)
{
    if (plat_wifi_join(ssid, pass) == 0) {
        app_say("JOINING", ssid);
        ui.fetched = 0;
        ui.screen = S_MAIN;
    } else {
        app_say("CAN'T JOIN", ssid);
    }
}

static void input(void)
{
    uint32_t btn = plat_buttons(), down = btn & ~ui.btn;
    int32_t e = plat_enc(EN_SELECT), g = plat_enc(EN_ALGO);
    ui.btn = btn;
    if (e || g || down)
        ui.redraw = 1;
    if (ui.screen == S_MAIN) {
        if (down >> B_SEL & 1u) {
            ui.screen = S_NETS;
            ui.pick = 0;
            if (plat_wifi_scan() != 0)
                app_say("WIFI IS OFF", "REC TURNS IT ON");
        }
        if (down >> B_REC & 1u) {
            int on = plat_wifi_state() == WIFI_OFF;
            plat_wifi_on(on);
            app_say("WIFI", on ? "ON" : "OFF");
        }
        if (down >> B_PLAY & 1u) {
            if (plat_wifi_state() != WIFI_CONNECTED)
                app_say("NOT CONNECTED", "");
            else if (net_fetch() == 0) {
                ui.fetched = 1;
                ui.measured = 0;
                ui.last_fetch = plat_ms();
            }
        }
    } else if (ui.screen == S_NETS) {
        if (e) {
            ui.pick += e;
            if (ui.pick < 0)
                ui.pick = 0;
            while (ui.pick > 0 && !plat_wifi_found(ui.pick, 0, 0, 0))
                ui.pick--;
        }
        if (down >> B_FX & 1u)
            plat_wifi_scan();
        if (down >> B_SEL & 1u)
            ui.screen = S_MAIN;
        if (down >> B_SAVE & 1u) {
            int sec = 0;
            if (plat_wifi_found(ui.pick, ui.ssid, 0, &sec)) {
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
        if (g) {                                   /* to the next (or the previous) group's first */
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

/* ---- drawing: a row of text in a strip of its own, a second text right-aligned */
static void row(int i, const char *t, uint16_t c, const char *right, uint16_t rc)
{
    cv_begin(240, ROW, C_BLACK);
    cv_text(6, 0, &FONT_XS, t, c);
    if (right)
        cv_text(234 - text_w(&FONT_XS, right), 0, &FONT_XS, right, rc);
    cv_blit(0, (uint32_t)(4 + i * ROW));
}
#define RULE "--------------------------------------"

static char *put_ms(char *d, uint32_t ms) { return put(put_int(d, (int32_t)ms), " MS"); }
static uint32_t kbs(uint32_t bytes, uint32_t ms) { return ms ? bytes / 1024u * 1000u / ms : 0; }   /* KB/s */

static void draw_main(void)
{
    const net_res_t *r = net_result();
    char t[48], v[24], *q;
    int st = plat_wifi_state();
    v[0] = 0;
    if (net_busy())
        put(put_int(put(v, "TEST "), r->step), "/3");
    else if (ui.fetched && ui.measured)
        put(v, "FATTO");
    row(0, "DICE PROBE", C_TXT, v, C_MID);
    row(1, RULE, C_LOW, 0, 0);
    q = put(t, "WIFI     ");
    put(q, st >= 0 && st <= WIFI_FAILED ? STATE[st] : "?");
    v[0] = 0;
    if (st == WIFI_CONNECTED)
        put_int(put(v, "SIG "), plat_wifi_rssi());
    else if (st == WIFI_FAILED)
        copy(v, plat_wifi_why(), sizeof v);
    row(2, t, st == WIFI_CONNECTED ? C_TXT : C_MID, v, C_MID);
    put(put(t, "RETE     "), plat_wifi_ssid()[0] ? plat_wifi_ssid() : "-");
    row(3, t, C_TXT, 0, 0);
    row(4, RULE, C_LOW, 0, 0);
    /* 1: one sample, from nothing */
    put_kb(put(t, "1 UN SUONO  "), r->a_bytes ? r->a_bytes : 19u * 1024u);
    v[0] = 0;
    if (r->a_total)
        put_ms(v, r->a_total);
    row(5, t, C_TXT, v, C_TXT);
    if (r->a_total)
        put_ms(put(put_int(put(put_int(put(t, "  DNS "), (int32_t)r->a_dns), " TCP "), (int32_t)r->a_tcp), " TLS "),
               r->a_tls);
    else
        put(t, "  -");
    row(6, t, C_MID, 0, 0);
    /* 2: a kit of eight on one connection */
    put_kb(put(t, "2 KIT 8 SUONI  "), r->b_bytes ? r->b_bytes : 418u * 1024u);
    v[0] = 0;
    if (r->b_total)
        put_ms(v, r->b_total);
    row(7, t, C_TXT, v, C_TXT);
    if (r->b_total)
        put(put_int(put(put_ms(put(t, "  TLS "), r->b_tls), "  "), (int32_t)kbs(r->b_bytes, r->b_total)), " KB/S");
    else if (r->b_files)
        put(put_int(put(t, "  "), (int32_t)r->b_files), " FILE DI 8");
    else
        put(t, "  -");
    row(8, t, C_MID, 0, 0);
    /* 3: one long file, the body alone */
    put_kb(put(t, "3 FILE LUNGO  "), r->c_bytes ? r->c_bytes : 323u * 1024u);
    v[0] = 0;
    if (r->c_total)
        put_ms(v, r->c_total);
    row(9, t, C_TXT, v, C_TXT);
    if (r->c_total)
        put(put_int(put(t, "  VELOCITA "), (int32_t)kbs(r->c_bytes, r->c_total)), " KB/S");
    else
        put(t, "  -");
    row(10, t, C_MID, 0, 0);
    row(11, RULE, C_LOW, 0, 0);
    /* what a real kit would take: the handshake, then 40 KB at the long file's speed */
    v[0] = 0;
    if (r->b_tls && r->c_total && r->c_bytes)
        put_ms(put(v, "~"), r->b_tls + KIT_BYTES / 1024u * r->c_total / (r->c_bytes / 1024u));
    row(12, "STIMA KIT PRONTO 40 KB", C_TXT, v[0] ? v : "-", C_TXT);
    v[0] = 0;
    if (ui.flash_ok == 1)
        put_ms(v, ui.flash_ms);
    else if (ui.flash_ok == 0)
        put(v, "ERRORE");
    row(13, "FLASH 40 KB SCRITTI", C_TXT, v[0] ? v : "-", C_TXT);
    v[0] = 0;
    if (ui.measured)
        put_kb(v, ui.biggest);
    row(14, "RAM LIBERA, UN BLOCCO", C_TXT, v[0] ? v : "-", C_TXT);
    row(15, r->why[0] ? r->why : "", C_MID, 0, 0);
    row(16, RULE, C_LOW, 0, 0);
    row(17, plat_ms() < ui.msg_until ? ui.msg[0] : "PLAY RIPROVA  SEL WIFI  REC ON/OFF",
        plat_ms() < ui.msg_until ? C_TXT : C_LOW, plat_ms() < ui.msg_until ? ui.msg[1] : 0, C_MID);
}

static void draw_nets(void)
{
    int i;
    row(0, "WIFI NETWORKS", C_TXT, plat_wifi_state() == WIFI_OFF ? "WIFI OFF" : "", C_MID);
    row(1, RULE, C_LOW, 0, 0);
    for (i = 0; i < 14; i++) {
        char ssid[33], t[48], r[24];
        int rssi = 0, sec = 0, have = plat_wifi_found(i, ssid, &rssi, &sec);
        t[0] = r[0] = 0;
        if (have) {
            put(put(t, i == ui.pick ? "> " : "  "), ssid);
            put(put(put_int(r, rssi), sec ? " LOCK" : ""), plat_wifi_kept(ssid) ? " SAVED" : "");
        } else if (i == 0) {
            put(t, "  LOOKING...");
        }
        row(2 + i, t, i == ui.pick ? C_TXT : C_MID, have ? r : 0, C_LOW);
    }
    row(16, RULE, C_LOW, 0, 0);
    row(17, plat_ms() < ui.msg_until ? ui.msg[0] : "SELECT PICK SAVE JOIN FX LOOK SEL BACK",
        plat_ms() < ui.msg_until ? C_TXT : C_LOW, plat_ms() < ui.msg_until ? ui.msg[1] : 0, C_MID);
}

static void draw_pass(void)
{
    char t[48];
    int i, k;
    row(0, "PASSWORD FOR", C_MID, 0, 0);
    row(1, ui.ssid, C_TXT, 0, 0);
    row(2, RULE, C_LOW, 0, 0);
    put(put(t, ui.plen > 36 ? ui.pass + ui.plen - 36 : ui.pass), "_");   /* the end of it, when long */
    row(3, t, C_TXT, 0, 0);
    put(put_int(t, ui.plen), " CHARACTERS");
    row(4, t, C_LOW, 0, 0);
    row(5, "", C_TXT, 0, 0);
    /* the characters around the one SELECT is on, the middle one big */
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
        row(i, "", C_TXT, 0, 0);
    row(10, "SELECT   CHARACTER", C_MID, 0, 0);
    row(11, "ALGO     abc ABC 123 #+=", C_MID, 0, 0);
    row(12, "PLAY     ADD", C_MID, 0, 0);
    row(13, "HOME     DELETE", C_MID, 0, 0);
    row(14, "SAVE     JOIN", C_MID, 0, 0);
    row(15, "SEL      BACK", C_MID, 0, 0);
    row(16, RULE, C_LOW, 0, 0);
    row(17, plat_ms() < ui.msg_until ? ui.msg[0] : "", C_TXT, plat_ms() < ui.msg_until ? ui.msg[1] : 0, C_MID);
}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    plat_wifi_on(1);                         /* on at start: it joins the networks kept */
    ui.redraw = 1;
}

void app_frame(void)
{
    static uint32_t last_draw;
    static int last_screen = -1;
    uint32_t now = plat_ms();
    input();
    if (plat_wifi_state() == WIFI_CONNECTED && !net_busy() && !ui.fetched) {   /* once, when connected */
        if (net_fetch() == 0) {
            ui.fetched = 1;
            ui.measured = 0;
            ui.last_fetch = now;
        }
    }
    if (ui.fetched && !ui.measured && !net_busy())
        measure();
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
/* the host simulator and the browser have no lwIP (net.c is the device's): a run is played out in about four seconds,
 * the tests one after the other, with made-up numbers that say so (they time nothing) */
static const net_res_t SIM = {0, 3, "numeri simulati, non misure", 60, 90, 700, 1100, 19237, 650, 5200, 428287, 8,
                              3000, 330754, 150000};
static net_res_t host_res;
static uint32_t sim_at;
static int sim_on;
uint32_t shim_heap_used = 120000, shim_heap_peak = 150000;
const uint32_t shim_heap_size = 278528;
int net_fetch(void)
{
    sim_at = plat_ms();
    sim_on = 1;
    return 0;
}
int net_busy(void) { return sim_on && plat_ms() - sim_at < 4000u; }
const net_res_t *net_result(void)
{
    uint32_t t = plat_ms() - sim_at;
    memset(&host_res, 0, sizeof host_res);
    copy(host_res.why, SIM.why, sizeof host_res.why);
    if (!sim_on)
        return &host_res;
    host_res.step = t < 1100u ? 1 : t < 2400u ? 2 : t < 4000u ? 3 : 0;
    if (t >= 1100u) {                    /* 1 done */
        host_res.a_dns = SIM.a_dns, host_res.a_tcp = SIM.a_tcp, host_res.a_tls = SIM.a_tls;
        host_res.a_total = SIM.a_total, host_res.a_bytes = SIM.a_bytes, host_res.done = 1;
    }
    host_res.b_files = t < 1100u ? 0 : t >= 2400u ? 8u : (t - 1100u) * 8u / 1300u;
    if (t >= 2400u) {                    /* 2 done */
        host_res.b_tls = SIM.b_tls, host_res.b_total = SIM.b_total, host_res.b_bytes = SIM.b_bytes;
        host_res.done = 2;
    }
    if (t >= 4000u) {                    /* 3 done */
        host_res.c_total = SIM.c_total, host_res.c_bytes = SIM.c_bytes, host_res.done = 3;
        host_res.peak = SIM.peak;
    }
    return &host_res;
}
#endif
