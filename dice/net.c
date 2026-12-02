/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal
 * Copyright (C) 2026 the COSMOS contributors, the DICE contributors */
/* DICE's network side, built against the SDK's lwIP headers: one task loads the lanes asked for, ready-made sounds
 * (sounds.h) from the repository's "sounds" branch on raw.githubusercontent.com. One connection carries it all
 * (HTTP/1.1 keep-alive): the index first (each lane's count: sounds can be added without a new firmware), then a
 * file for each lane, its header checked and its ADPCM data read straight into the sound's own memory. What is not
 * used of a body is read and thrown away, so the next request finds the connection clean. The connection and TLS are
 * COSMOS's (fm1-radio's net/radio_net.c, cut down: BearSSL, TLS 1.2, ECDHE + AES-GCM); the server's certificate is
 * NOT checked (no roots, no clock): the worst a man in the middle can do is change the drums. */
#include <stdint.h>
#include <string.h>
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "shim.h"
#include "plat.h"
#include "bearssl.h"
#include "dice.h"
#include "sounds.h"

extern int snprintf(char *buf, unsigned long sz, const char *f, ...);
extern void *malloc(unsigned long n);
extern void free(void *p);
extern void os_time_dly(int ticks);
extern uint32_t shim_heap_used, shim_heap_peak;
void br_fm1_yield(void) { os_time_dly(0); }        /* BearSSL's long computations let WiFi's tasks run (inner.h) */
void dice_entropy(uint8_t *p, unsigned n);          /* app.c */
#define cosmos_entropy dice_entropy

#define HOST "raw.githubusercontent.com"
static char why[32];
static volatile int busy;
static uint32_t job_mask;
static load_t job[NLANE];

static void why_to(const char *s)
{
    unsigned i;
    for (i = 0; i + 1u < sizeof why && s[i]; i++)
        why[i] = s[i];
    why[i] = 0;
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
        snprintf(why, sizeof why, "tls error %d", err);
    else if (!why[0])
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


/* a body being read, held to its length */
typedef struct {
    conn_t *c;
    uint32_t left;                       /* the body's bytes not read yet */
    uint32_t got;
} body_t;
static int body_rd(body_t *b, void *buf, unsigned n)   /* > 0 bytes, 0 the end, < 0 an error */
{
    int r;
    if (!b->left)
        return 0;
    if (n > b->left)
        n = b->left;
    r = conn_read(b->c, buf, n);
    if (r > 0) {
        b->left -= (uint32_t)r;
        b->got += (uint32_t)r;
    }
    return r;
}
static int body_full(body_t *b, void *buf, unsigned n)  /* exactly n bytes; 0 = had */
{
    uint8_t *p = buf;
    while (n) {
        int r = body_rd(b, p, n);
        if (r <= 0)
            return -1;
        p += r;
        n -= (unsigned)r;
    }
    return 0;
}

/* GET path on an open connection, kept open unless last; its headers read. The body's length in *len; 0 = ready to
 * read it, -1 = the connection is no good (why says why), -2 = an HTTP error (its body is there to read past) */
static int get_head(conn_t *c, const char *path, int last, uint32_t *len)
{
    char req[256], line[160];
    int n, status = 0;
    *len = 0xFFFFFFFFu;
    n = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: " HOST "\r\nUser-Agent: DICE-FM1/0.2\r\n"
                 "Accept-Encoding: identity\r\nConnection: %s\r\n\r\n", path, last ? "close" : "keep-alive");
    if (br_sslio_write_all(&c->tls->io, req, (size_t)n) < 0 || br_sslio_flush(&c->tls->io) < 0) {
        snprintf(why, sizeof why, "tls error %d", br_ssl_engine_last_error(&c->tls->cc.eng));
        return -1;
    }
    for (;;) {
        unsigned k = 0;
        char ch = 0;
        while (k + 1u < sizeof line) {
            if (conn_read(c, &ch, 1) != 1) {
                if (!why[0])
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
        if (!status) {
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
            uint32_t x = 0;
            while (*v == ' ')
                v++;
            while (*v >= '0' && *v <= '9')
                x = x * 10u + (uint32_t)(*v++ - '0');
            *len = x;
        } else if (ieq_prefix(line, "transfer-encoding:")) {
            why_to("chunked");
            return -1;
        }
    }
    if (*len == 0xFFFFFFFFu) {
        why_to("no length");
        return -1;
    }
    if (status != 200) {
        snprintf(why, sizeof why, "http %d", status);
        return -2;
    }
    return 0;
}

/* a lane's sound from its body (len bytes): the header checked, the data into memory of its own */
static int take_sound(body_t *b, uint32_t len, int lane, uint32_t maxn, snd_t *s, snd_hdr_t *h)
{
    if (len < sizeof *h || body_full(b, h, sizeof *h)) {
        why_to("cut short");
        return -1;
    }
    h->name[sizeof h->name - 1u] = 0;
    h->src[sizeof h->src - 1u] = 0;
    if (snd_check(h, (unsigned)lane, maxn, len)) {
        why_to("not a sound for it");
        return -1;
    }
    s->n = h->n;
    s->d = malloc((h->n + 1u) / 2u);
    if (!s->d) {
        why_to("no memory");
        return -1;
    }
    if (body_full(b, s->d, (h->n + 1u) / 2u)) {
        free(s->d);
        s->d = 0;
        if (!why[0])
            why_to("cut short");
        return -1;
    }
    return 0;
}

static void load_task(void *arg)
{
    uint32_t t0 = shim_ms(), mask = job_mask;
    conn_t c = {-1, 0, 0};
    uint8_t *scratch;
    uint16_t counts[NLANE];
    int lane, open = 0, have = 0;
    (void)arg;
    shim_heap_peak = shim_heap_used;    /* the load's own most (app.c shows it on the WiFi page) */
    scratch = malloc(SND_INDEX_MAX);
    for (lane = -1; lane < NLANE; lane++) {   /* (-1: the index) */
        char path[64];
        uint32_t len = 0, t1 = shim_ms(), last;
        body_t b;
        int r, k = -1;
        snd_t s, old;
        snd_hdr_t h;
        while (dice_take_old(&old))      /* the sounds the render let go of */
            free(old.d);
        if (lane >= 0 && !(mask >> lane & 1u))
            continue;
        if (lane >= 0) {
            dice_loading(lane);
            if (!have) {
                dice_failed(lane, why[0] ? why : "no index");
                continue;
            }
            k = snd_pick(job[lane].pick, job[lane].prev, counts[lane]);
            if (k < 0) {
                dice_failed(lane, "no sounds");
                continue;
            }
            snd_path(path, (unsigned)lane, k);
        } else {
            memcpy(path, SND_PATH "index.txt", sizeof SND_PATH "index.txt");
        }
        why[0] = 0;
        last = lane >= 0 && !(mask >> (lane + 1));
        if (!open) {
            uint32_t dns, tcp;
            if (conn_open(&c, HOST, &dns, &tcp)) {
                if (lane >= 0)
                    dice_failed(lane, why);
                continue;
            }
            open = 1;
        }
        r = get_head(&c, path, (int)last, &len);
        if (r == -1) {
            conn_close(&c);
            open = 0;
            if (lane >= 0)
                dice_failed(lane, why);
            continue;
        }
        b.c = &c;
        b.left = len;
        b.got = 0;
        if (lane < 0) {                  /* the index */
            if (r == 0 && scratch && len <= SND_INDEX_MAX && !body_full(&b, scratch, len) &&
                !snd_index_parse((const char *)scratch, len, counts)) {
                have = 1;
                dice_index(counts);
            } else if (!why[0]) {
                why_to("bad index");
            }
        } else if (r == 0 && take_sound(&b, len, lane, job[lane].maxn, &s, &h) == 0) {
            dice_got(lane, s, k, h.name, h.src, shim_ms() - t1, b.got);
        } else {
            dice_failed(lane, why[0] ? why : "failed");
        }
        while (b.left && scratch && body_rd(&b, scratch, SND_INDEX_MAX) > 0)   /* the rest: the next one's way */
            ;
        if (b.left || last) {
            conn_close(&c);
            open = 0;
        }
    }
    if (open)
        conn_close(&c);
    free(scratch);
    dice_done(shim_ms() - t0);
    busy = 0;
}

int net_load(uint32_t mask, const load_t *what)
{
    int i;
    if (busy || !mask)
        return -1;
    for (i = 0; i < NLANE; i++)
        job[i] = what[i];
    job_mask = mask;
    busy = 1;
    if (plat_net_task(load_task, 0, "load")) {
        busy = 0;
        return -1;
    }
    return 0;
}
int net_busy(void) { return busy; }
