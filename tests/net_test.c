/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* dice/net.c on the computer, against GitHub: the same code, with Linux's sockets for lwIP's (tests/net_host/), the
 * connection through the HTTP proxy in $HTTPS_PROXY when there is one. It loads a kit of eight lanes on one
 * connection, then two lanes, then one, and checks that each came (a sound of the lane's length at most).
 *   cc -O1 -w -Itests/net_host -Idice -Ibase/include -Ithird_party/bearssl/inc -Ithird_party/bearssl/src -DBR_64=0 ...
 *      tests/net_test.c third_party/bearssl/src/.../*.c -lpthread -o net_test && ./net_test */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdint.h>

static char last_host[256];
static struct hostent he_fake;
static char *he_addrs[2];
static struct in_addr he_addr;
struct hostent *test_gethostbyname(const char *name)
{
    snprintf(last_host, sizeof last_host, "%s", name);
    he_addr.s_addr = htonl(0x7F000002);           /* (the proxy resolves the name) */
    he_addrs[0] = (char *)&he_addr;
    he_addrs[1] = 0;
    he_fake.h_addr_list = he_addrs;
    he_fake.h_length = 4;
    return &he_fake;
}
int test_connect(int s, const struct sockaddr *a, socklen_t n)
{
    const char *px = getenv("HTTPS_PROXY") ? getenv("HTTPS_PROXY") : getenv("https_proxy");
    struct sockaddr_in p;
    char req[512], resp[1024];
    int k, got = 0, port = 0;
    unsigned h1, h2, h3, h4;
    (void)a, (void)n;
    if (!px || sscanf(px, "http://%u.%u.%u.%u:%d", &h1, &h2, &h3, &h4, &port) != 5)
        return -1;
    memset(&p, 0, sizeof p);
    p.sin_family = AF_INET;
    p.sin_port = htons((uint16_t)port);
    p.sin_addr.s_addr = htonl(h1 << 24 | h2 << 16 | h3 << 8 | h4);
    if (connect(s, (struct sockaddr *)&p, sizeof p) < 0)
        return -1;
    k = snprintf(req, sizeof req, "CONNECT %s:443 HTTP/1.1\r\nHost: %s:443\r\n\r\n", last_host, last_host);
    if (send(s, req, (size_t)k, 0) != k)
        return -1;
    while (got < (int)sizeof resp - 1) {          /* the proxy's answer, to its blank line */
        k = (int)recv(s, resp + got, 1, 0);
        if (k <= 0)
            return -1;
        got += k;
        resp[got] = 0;
        if (got >= 4 && !memcmp(resp + got - 4, "\r\n\r\n", 4))
            break;
    }
    return strstr(resp, " 200") ? 0 : -1;
}

uint32_t shim_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}
void shim_log(const char *s) { fprintf(stderr, "  log: %s\n", s); }
void os_time_dly(int ticks) { (void)ticks; }
int plat_net_task(void (*fn)(void *), void *arg, const char *name) { (void)name; fn(arg); return 0; }   /* at once */

#include "dice.h"
#define PLAT_HOST 1                                 /* conv.c: the C library's malloc */
#include "../dice/net.c"

/* app.c's side, recorded */
static int got[NLANE], failed[NLANE];
static uint32_t got_n[NLANE], got_ms[NLANE], got_bytes[NLANE], done_ms;
void dice_loading(int l) { (void)l; }
void dice_got(int l, snd_t s, uint32_t ms, uint32_t bytes)
{
    got[l]++;
    got_n[l] = s.n;
    got_ms[l] = ms;
    got_bytes[l] = bytes;
    free(s.d);
}
void dice_failed(int l, const char *w) { failed[l]++; printf("  lane %d failed: %s\n", l, w); }
void dice_done(uint32_t ms) { done_ms = ms; }
int dice_take_old(snd_t *s) { (void)s; return 0; }
void dice_entropy(uint8_t *p, unsigned n) { while (n--) *p++ = (uint8_t)rand(); }

#define SP "/alex-esc/sample-pi/f14596be37abf227bf77d198c9b0b60d9eb4dca9/drums/one-shots/"
static const char *const KIT[NLANE] = {SP "kick/bd_808.flac", SP "snare/sn_dub.flac", SP "percussion/perc_snap.flac",
    SP "cymbal/drum_cymbal_closed.flac", SP "cymbal/drum_cymbal_open.flac", SP "tom/drum_tom_mid_soft.flac",
    SP "electric/elec_blip.flac", SP "percussion/perc_bell.flac"};
static const uint16_t MS[NLANE] = {500, 400, 300, 120, 500, 450, 300, 800};

static int run(const char *what, uint32_t mask, int expect_fail_lane)
{
    load_t w[NLANE];
    int l, bad = 0;
    memset(got, 0, sizeof got);
    memset(failed, 0, sizeof failed);
    for (l = 0; l < NLANE; l++) {
        w[l].path = KIT[l];
        w[l].maxn = MS[l] * LANE_RATE / 1000u;
        w[l].level = 256;
    }
    if (expect_fail_lane >= 0)
        w[expect_fail_lane].path = SP "kick/no_such_file.flac";
    if (net_load(mask, w)) {
        printf("FAIL %s: net_load refused\n", what);
        return 1;
    }
    for (l = 0; l < NLANE; l++) {
        if (!(mask >> l & 1u))
            continue;
        if (l == expect_fail_lane) {
            if (!failed[l] || got[l]) { printf("FAIL %s: lane %d should have failed\n", what, l); bad = 1; }
            continue;
        }
        if (got[l] != 1 || failed[l] || got_n[l] == 0 || got_n[l] > w[l].maxn) {
            printf("FAIL %s: lane %d got %d failed %d n %u\n", what, l, got[l], failed[l], got_n[l]);
            bad = 1;
        } else {
            printf("  lane %d  %5u samples  %6u bytes read  %4u ms\n", l, got_n[l], got_bytes[l], got_ms[l]);
        }
    }
    printf("%s %s in %u ms\n", bad ? "FAIL" : "  ok", what, done_ms);
    return bad;
}

int main(void)
{
    int bad = 0;
    bad |= run("a kit of eight on one connection", 0xFFu, -1);
    bad |= run("two lanes", 0x0Au, -1);
    bad |= run("one lane", 0x80u, -1);
    bad |= run("a missing file among three (the connection goes on)", 0x07u, 1);
    printf(bad ? "FAILED\n" : "all ok\n");
    return bad;
}
