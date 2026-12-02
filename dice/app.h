/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* DICE: a drum machine that fetches its sounds over WiFi. Eight lanes, a sound each, drawn at random from
 * sample-pi's one-shots of its kind (kick, snare, clap, closed and open hat, tom, perc, cymbal) and downloaded as
 * FLAC from GitHub; a 16-step sequencer on the white keys. */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "DICE"
#define APP_SPLASH_RGB RGB(255, 181, 71)
#define APP_BLOCK 256u
#define APP_CANVAS_PX (240u * 48u)       /* a strip at a time: WiFi's buffers need the pool (gfx.c) */
#define APP_BIG_FONT FONT_M
#define APP_SPLASH                       /* black at boot: the die rolls in from app_frame */

/* the store: the panel calibration (the platform's), the radio's address and calibration (OBJ_BLE), the networks
 * kept (OBJ_WIFI) */
enum { OBJ_PANEL, OBJ_BLE, OBJ_WIFI, OBJ_NOBJ };
#define APP_STORE_MAP {0xDC000u, 0xDE000u, 0xDA000u}

void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_splash(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
