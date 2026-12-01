/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the COSMOS contributors (COSMOS PROBE), the DICE contributors */
/* DICE PROBE (COSMOS PROBE's WiFi and screens): how long the FM-1 takes to fetch drum samples from GitHub over HTTPS,
 * one, a kit of eight and a long file, and to write a 40 KB kit into flash. */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "DICE PROBE"
#define APP_SPLASH_RGB RGB(255, 255, 255)
#define APP_BLOCK 256u
#define APP_CANVAS_PX (240u * 48u)       /* a strip at a time: WiFi's buffers need the pool (gfx.c) */
#define APP_BIG_FONT FONT_M              /* the splash's name: 20 KB less than FONT_L */

/* the store: the networks kept (OBJ_WIFI, the platform's), the radio's address and calibration (OBJ_BLE), the
 * panel calibration (the platform's) */
enum { OBJ_PANEL, OBJ_BLE, OBJ_WIFI, OBJ_NOBJ };
#define APP_STORE_MAP {0xDC000u, 0xDE000u, 0xDA000u}

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

/* net.c (built apart, with lwIP's headers): the tests, in a task of their own */
typedef struct {
    int step;                            /* the test running (1..3), 0 none */
    int done;                            /* tests that finished, of 3 */
    char why[32];                        /* what went wrong, or "" */
    uint32_t a_dns, a_tcp, a_tls, a_total, a_bytes;   /* 1: one sample on a new connection, ms and bytes */
    uint32_t b_tls, b_total, b_bytes, b_files;        /* 2: eight on one connection */
    uint32_t c_total, c_bytes;                        /* 3: one long file, its body */
    uint32_t peak;                       /* the heap's most during the tests, bytes */
} net_res_t;
int net_fetch(void);                     /* 0 = started; -1 = one is running */
int net_busy(void);
const net_res_t *net_result(void);
void cosmos_entropy(uint8_t *p, unsigned n);   /* app.c: for the TLS random generator */
