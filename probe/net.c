/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal
 * Copyright (C) 2026 the COSMOS contributors, the DICE contributors */
/* DICE PROBE's network side: how long the FM-1 takes to fetch drum samples from GitHub over HTTPS. COSMOS PROBE's
 * connection and TLS (fm1-radio's net/radio_net.c, cut down: BearSSL, TLS 1.2, ECDHE + AES-GCM, the server's
 * certificate NOT checked), with HTTP/1.1 keep-alive so one connection can carry several files. Three tests, the bodies
 * read and thrown away (counted, not kept):
 *   1 ONE   one sample on a new connection: DNS, TCP, TLS, the file (what rerolling one lane costs)
 *   2 KIT   eight samples one after the other on one connection (rolling a whole kit)
 *   3 BIG   one long file: the steady speed */
#include <stdint.h>
#include <string.h>
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "shim.h"
#include "plat.h"
#include "bearssl.h"

extern int snprintf(char *buf, unsigned long sz, const char *f, ...);
extern void *malloc(unsigned long n);
extern void free(void *p);
extern void os_time_dly(int ticks);
extern uint32_t shim_heap_used, shim_heap_peak;
void br_fm1_yield(void) { os_time_dly(0); }        /* BearSSL's long computations let WiFi's tasks run (inner.h) */

typedef struct {
    int step;                                     /* the test running (1..3), 0 none */
    int done;                                     /* tests that finished, of 3 */
    char why[32];
    uint32_t a_dns, a_tcp, a_tls, a_total, a_bytes;
    uint32_t b_tls, b_total, b_bytes, b_files;
    uint32_t c_total, c_bytes;
    uint32_t peak;
} net_res_t;                                      /* app.h's */
void cosmos_entropy(uint8_t *p, unsigned n);

static net_res_t res;
static volatile int busy;

#define HOST "raw.githubusercontent.com"
#define DIR "/alex-esc/sample-pi/f14596be37abf227bf77d198c9b0b60d9eb4dca9/drums/one-shots/"
static const char *const KIT[8] = {                 /* 418 KB of FLAC, as sample-pi has them */
    DIR "kick/bd_808.flac", DIR "snare/sn_dub.flac", DIR "percussion/perc_snap.flac",
    DIR "cymbal/drum_cymbal_closed.flac", DIR "cymbal/drum_cymbal_open.flac", DIR "tom/drum_tom_mid_soft.flac",
    DIR "electric/elec_blip.flac", DIR "other/drum_splash_hard.flac"};
#define ONE DIR "kick/bd_haus.flac"                 /* 19 KB */
#define BIG DIR "percussion/perc_bell.flac"         /* 323 KB */
#define SCRATCH 4096

static void why_to(const char *s)
{
    unsigned i;
    for (i = 0; i + 1u < sizeof res.why && s[i]; i++)
        res.why[i] = s[i];
    res.why[i] = 0;
    shim_log(s);
}

/* ---- the connection: a socket and TLS over it (COSMOS PROBE's) */
typedef struct {
    const br_x509_class *vtable;                  /* no checks: the first certificate's key, as sent */
    br_x509_decoder_context dec;
    int depth;
} nov_t;
typedef struct {
    br_ssl_client_context cc;
    nov_t x509;
    br_sslio_context io;
} tls_t;
typedef struct {
    int sock;
    tls_t *tls;
    unsigned char *buf;
} conn_t;

static void nov_start_chain(const br_x509_class **c, const char *name) { (void)name; ((nov_t *)c)->depth = 0; }
static void nov_start_cert(const br_x509_class **c, uint32_t len)
{
    nov_t *x = (nov_t *)c;
    (void)len;
    if (x->depth == 0)
        br_x509_decoder_init(&x->dec, 0, 0);
}
static void nov_append(const br_x509_class **c, const unsigned char *b, size_t n)
{
    nov_t *x = (nov_t *)c;
    if (x->depth == 0)
        br_x509_decoder_push(&x->dec, b, n);
}
static void nov_end_cert(const br_x509_class **c) { ((nov_t *)c)->depth++; }
static unsigned nov_end_chain(const br_x509_class **c)
{
    nov_t *x = (nov_t *)c;
    return x->depth && br_x509_decoder_get_pkey(&x->dec) ? 0u : (unsigned)BR_ERR_X509_EMPTY_CHAIN;
}
static const br_x509_pkey *nov_get_pkey(const br_x509_class *const *c, unsigned *usages)
{
    if (usages)
        *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
    return br_x509_decoder_get_pkey(&((nov_t *)c)->dec);
}
static const br_x509_class NOV = {sizeof(nov_t), nov_start_chain, nov_start_cert, nov_append, nov_end_cert,
                                  nov_end_chain, nov_get_pkey};

static int sock_rd(void *ctx, unsigned char *b, size_t n)
{
    int r = recv(*(int *)ctx, b, n, 0);
    return r > 0 ? r : -1;
}
static int sock_wr(void *ctx, const unsigned char *b, size_t n)
{
    int r = send(*(int *)ctx, b, n, 0);
    return r > 0 ? r : -1;
}

static const uint16_t SUITES[] = {
    BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
    BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384, BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384};

static int tls_open(conn_t *c, const char *host)
{
    br_ssl_engine_context *e;
    uint8_t seed[32];
    c->tls = malloc(sizeof *c->tls);
    c->buf = malloc(BR_SSL_BUFSIZE_MONO);
    if (!c->tls || !c->buf) {
        free(c->tls);
        free(c->buf);
        c->tls = 0;
        c->buf = 0;
        return -1;
    }
    e = &c->tls->cc.eng;
    br_ssl_client_zero(&c->tls->cc);
    br_ssl_engine_set_versions(e, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_suites(e, SUITES, sizeof SUITES / sizeof SUITES[0]);
    br_ssl_engine_set_rsavrfy(e, &br_rsa_i31_pkcs1_vrfy);
    br_ssl_engine_set_ec(e, &br_ec_p256_m31);
    br_ssl_engine_set_ecdsa(e, &br_ecdsa_i31_vrfy_asn1);
    br_ssl_engine_set_hash(e, br_sha1_ID, &br_sha1_vtable);
    br_ssl_engine_set_hash(e, br_sha256_ID, &br_sha256_vtable);
    br_ssl_engine_set_hash(e, br_sha384_ID, &br_sha384_vtable);
    br_ssl_engine_set_prf_sha256(e, &br_tls12_sha256_prf);
    br_ssl_engine_set_prf_sha384(e, &br_tls12_sha384_prf);
    br_ssl_engine_set_gcm(e, &br_sslrec_in_gcm_vtable, &br_sslrec_out_gcm_vtable);
    br_ssl_engine_set_aes_ctr(e, &br_aes_small_ctr_vtable);
    br_ssl_engine_set_ghash(e, &br_ghash_ctmul32);
    c->tls->x509.vtable = &NOV;
    br_ssl_engine_set_x509(e, &c->tls->x509.vtable);
    br_ssl_engine_set_buffer(e, c->buf, BR_SSL_BUFSIZE_MONO, 0);
    cosmos_entropy(seed, sizeof seed);
    br_ssl_engine_inject_entropy(e, seed, sizeof seed);
    if (!br_ssl_client_reset(&c->tls->cc, host, 0)) {
        free(c->buf);
        free(c->tls);
        c->buf = 0;
        c->tls = 0;
        return -1;
    }
    br_sslio_init(&c->tls->io, e, sock_rd, &c->sock, sock_wr, &c->sock);
    return 0;
}

static void conn_close(conn_t *c)
{
    if (c->tls) {
        free(c->buf);
        free(c->tls);
        c->buf = 0;
        c->tls = 0;
    }
    if (c->sock >= 0)
        closesocket(c->sock);
    c->sock = -1;
}
static int conn_read(conn_t *c, void *b, unsigned n)   /* > 0 bytes, 0 the end, < 0 an error or a timeout */
{
    int r, err;
    r = br_sslio_read(&c->tls->io, b, n);
    if (r >= 0)
        return r;
    err = br_ssl_engine_last_error(&c->tls->cc.eng);
    if (err && err != BR_ERR_IO)
        snprintf(res.why, sizeof res.why, "tls error %d", err);
    else if (!res.why[0])
        why_to("connection lost");
    return err == 0 ? 0 : -1;
}

static int ieq_prefix(const char *a, const char *p)    /* a starts with p, ignoring case */
{
    for (; *p; a++, p++) {
        char x = *a, y = *p;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y)
            return 0;
    }
    return 1;
}

/* DNS and TCP to host:443, then TLS set up (its handshake runs at the first write). dns / tcp: their times */
static int conn_open(conn_t *c, const char *host, uint32_t *dns, uint32_t *tcp)
{
    struct hostent *he;
    struct sockaddr_in a;
    uint32_t t0 = shim_ms();
    int ms = 8000;
    c->sock = -1;
    c->tls = 0;
    c->buf = 0;
    he = gethostbyname(host);
    if (!he || !he->h_addr_list || !he->h_addr_list[0]) {
        why_to("dns failed");
        return -1;
    }
    *dns = shim_ms() - t0;
    t0 = shim_ms();
    c->sock = socket(AF_INET, SOCK_STREAM, 0);
    if (c->sock < 0) {
        why_to("no socket");
        return -1;
    }
    memset(&a, 0, sizeof a);
    a.sin_len = sizeof a;
    a.sin_family = AF_INET;
    a.sin_port = htons(443);
    memcpy(&a.sin_addr, he->h_addr_list[0], 4);
    if (connect(c->sock, (struct sockaddr *)&a, sizeof a) < 0) {
        conn_close(c);
        why_to("connect failed");
        return -1;
    }
    *tcp = shim_ms() - t0;
    setsockopt(c->sock, SOL_SOCKET, SO_RCVTIMEO, &ms, sizeof ms);   /* a silent server: 8 s */
    if (tls_open(c, host)) {
        conn_close(c);
        why_to("tls: no memory");
        return -1;
    }
    return 0;
}

/* GET path on an open connection, its body read into scratch and thrown away. HTTP/1.1, kept open unless last.
 * The body's bytes, or -1. tls: the time of the request's write (the handshake, on a new connection) */
static int get(conn_t *c, const char *path, int last, uint8_t *scratch, uint32_t *tls)
{
    char req[256], line[160];
    int n, status = 0;
    uint32_t t0, len = 0, want = 0xFFFFFFFFu;
    n = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: " HOST "\r\nUser-Agent: DICE-PROBE-FM1/0.1\r\n"
                 "Accept-Encoding: identity\r\nConnection: %s\r\n\r\n", path, last ? "close" : "keep-alive");
    t0 = shim_ms();
    if (br_sslio_write_all(&c->tls->io, req, (size_t)n) < 0 || br_sslio_flush(&c->tls->io) < 0) {
        snprintf(res.why, sizeof res.why, "tls error %d", br_ssl_engine_last_error(&c->tls->cc.eng));
        return -1;
    }
    if (tls)
        *tls = shim_ms() - t0;
    for (;;) {                                    /* the headers, a line at a time */
        unsigned k = 0;
        char ch = 0;
        while (k + 1u < sizeof line) {
            if (conn_read(c, &ch, 1) != 1) {
                if (!res.why[0])
                    why_to("closed in headers");
                return -1;
            }
            if (ch == '\n')
                break;
            if (ch != '\r')
                line[k++] = ch;
        }
        if (ch != '\n')
            while (conn_read(c, &ch, 1) == 1 && ch != '\n')
                ;
        line[k] = 0;
        if (!status) {                            /* "HTTP/1.1 200 OK" */
            const char *p = line;
            while (*p && *p != ' ')
                p++;
            while (*p == ' ')
                p++;
            while (*p >= '0' && *p <= '9')
                status = status * 10 + (*p++ - '0');
            continue;
        }
        if (!k)
            break;
        if (ieq_prefix(line, "content-length:")) {
            const char *v = line + 15;
            while (*v == ' ')
                v++;
            want = 0;
            while (*v >= '0' && *v <= '9')
                want = want * 10u + (uint32_t)(*v++ - '0');
        } else if (ieq_prefix(line, "transfer-encoding:")) {
            why_to("chunked: not read");
            return -1;
        }
    }
    if (status != 200) {
        snprintf(res.why, sizeof res.why, "http status %d", status);
        return -1;
    }
    while (len < want) {
        uint32_t ask = want - len < SCRATCH ? want - len : SCRATCH;
        n = conn_read(c, scratch, ask);
        if (n <= 0)
            break;
        len += (uint32_t)n;
    }
    if (want != 0xFFFFFFFFu && len != want) {
        if (!res.why[0])
            why_to("body cut short");
        return -1;
    }
    return (int)len;
}

static void fetch_task(void *arg)
{
    uint8_t *scratch = malloc(SCRATCH);
    uint32_t before = shim_heap_peak, t0, dns = 0, tcp = 0;
    conn_t c;
    int n, i;
    (void)arg;
    shim_heap_peak = shim_heap_used;
    if (!scratch) {
        why_to("no memory");
        busy = 0;
        return;
    }
    /* 1: one sample, everything from the start */
    res.step = 1;
    t0 = shim_ms();
    if (conn_open(&c, HOST, &res.a_dns, &res.a_tcp) == 0) {
        n = get(&c, ONE, 1, scratch, &res.a_tls);
        conn_close(&c);
        if (n > 0) {
            res.a_bytes = (uint32_t)n;
            res.a_total = shim_ms() - t0;
            res.done++;
        }
    }
    /* 2: a kit, eight files on one connection */
    res.step = 2;
    t0 = shim_ms();
    if (conn_open(&c, HOST, &dns, &tcp) == 0) {
        for (i = 0; i < 8; i++) {
            n = get(&c, KIT[i], i == 7, scratch, i == 0 ? &res.b_tls : 0);
            if (n <= 0)
                break;
            res.b_bytes += (uint32_t)n;
            res.b_files++;
        }
        conn_close(&c);
        if (res.b_files == 8) {
            res.b_total = shim_ms() - t0;
            res.done++;
        }
    }
    /* 3: one long file, the time from the request (its connection's setup not counted) */
    res.step = 3;
    if (conn_open(&c, HOST, &dns, &tcp) == 0) {
        uint32_t hs = 0;
        t0 = shim_ms();
        n = get(&c, BIG, 1, scratch, &hs);
        conn_close(&c);
        if (n > 0) {
            res.c_bytes = (uint32_t)n;
            res.c_total = shim_ms() - t0 - hs;    /* the body alone: the handshake taken out */
            res.done++;
        }
    }
    res.step = 0;
    free(scratch);
    res.peak = shim_heap_peak;
    if (before > shim_heap_peak)
        shim_heap_peak = before;
    busy = 0;
}

int net_fetch(void)
{
    if (busy)
        return -1;
    memset(&res, 0, sizeof res);
    busy = 1;
    if (plat_net_task(fetch_task, 0, "fetch")) {
        busy = 0;
        why_to("no task");
        return -1;
    }
    return 0;
}
int net_busy(void) { return busy; }
const net_res_t *net_result(void) { return &res; }
