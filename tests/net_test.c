/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* dice/net.c on the computer, against GitHub: the same code, with Linux's sockets for lwIP's (tests/net_host/), the
 * connection through the HTTP proxy in $HTTPS_PROXY when there is one. From the "sounds" branch: the index and a
 * kit of eight on one connection, two lanes, and the kick again (not the sound it has); each sound checked (its
 * lane's, a number the index has, the lane's length at most).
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
#include "../dice/net.c"
uint32_t shim_heap_used, shim_heap_peak;          /* (the device's heap counters)  */

/* app.c's side, recorded */
static int got[NLANE], failed[NLANE], nums[NLANE], indexed;
static uint16_t counts_seen[NLANE];
static uint32_t got_n[NLANE], got_ms[NLANE], got_bytes[NLANE], done_ms;
static char got_name[NLANE][24], got_src[NLANE][12];
void dice_index(const uint16_t c[NLANE]) { indexed = 1; memcpy(counts_seen, c, sizeof counts_seen); }
void dice_loading(int l) { (void)l; }
void dice_got(int l, snd_t s, int num, const char *name, const char *src, uint32_t ms, uint32_t bytes)
{
    got[l]++;
    nums[l] = num;
    got_n[l] = s.n;
    got_ms[l] = ms;
    got_bytes[l] = bytes;
    snprintf(got_name[l], sizeof got_name[l], "%s", name);
    snprintf(got_src[l], sizeof got_src[l], "%s", src);
    free(s.d);
}
void dice_failed(int l, const char *w) { failed[l]++; printf("  lane %d failed: %s\n", l, w); }
void dice_done(uint32_t ms) { done_ms = ms; }
int dice_take_old(snd_t *s) { (void)s; return 0; }
void dice_entropy(uint8_t *p, unsigned n) { while (n--) *p++ = (uint8_t)rand(); }

static const uint16_t MS[NLANE] = {500, 400, 300, 120, 500, 450, 300, 600};

static int run(const char *what, uint32_t mask, int prev0)
{
    load_t w[NLANE];
    int l, bad = 0;
    memset(got, 0, sizeof got);
    memset(failed, 0, sizeof failed);
    indexed = 0;
    for (l = 0; l < NLANE; l++) {
        w[l].pick = (uint32_t)rand() * 2654435761u;
        w[l].prev = (int16_t)(l == 0 ? prev0 : -1);
        w[l].maxn = MS[l] * LANE_RATE / 1000u;
    }
    if (net_load(mask, w)) {
        printf("FAIL %s: net_load refused\n", what);
        return 1;
    }
    if (!indexed) {
        printf("FAIL %s: no index\n", what);
        bad = 1;
    }
    for (l = 0; l < NLANE; l++) {
        if (!(mask >> l & 1u))
            continue;
        if (got[l] != 1 || failed[l] || !got_n[l] || got_n[l] > w[l].maxn || nums[l] < 0 || nums[l] >= counts_seen[l] ||
            (l == 0 && prev0 >= 0 && nums[l] == prev0)) {
            printf("FAIL %s: lane %d got %d failed %d n %u num %d\n", what, l, got[l], failed[l], got_n[l], nums[l]);
            bad = 1;
        } else {
            printf("  lane %d  #%-4d of %-4u %-24s %-11s %5u samples %5u bytes %4u ms\n", l, nums[l], counts_seen[l],
                   got_name[l], got_src[l], got_n[l], got_bytes[l], got_ms[l]);
        }
    }
    printf("%s %s in %u ms\n", bad ? "FAIL" : "  ok", what, done_ms);
    return bad;
}

int main(void)
{
    int bad = 0;
    srand(1);
    bad |= run("the index and a kit of eight on one connection", 0xFFu, -1);
    bad |= run("two lanes", 0x0Au, -1);
    bad |= run("the kick again, not the one it has", 0x01u, nums[0]);
    printf(bad ? "FAILED\n" : "all ok\n");
    return bad;
}
