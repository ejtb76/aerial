/* SPDX-License-Identifier: GPL-3.0-only */
/* AERIAL: a synth for the FM-1 that the air plays. The Wi-Fi receiver listens to one channel and counts what it hears
 * (traffic, the router's signal, energy that is not a frame, the channel's busy time, bad frames); those readings,
 * through a mod matrix of eight slots, choose the notes (in a scale, on a clock's steps: ours or a MIDI clock
 * followed) and move the filter, the noise, the crackle and the effects. The keys choose the root and the key. */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "AERIAL"
#define APP_SPLASH_RGB RGB(120, 200, 255)
#define APP_SPLASH                       /* the picture (assets/splash.png) and the version: app_splash, app.c */
void app_splash(void);
#define APP_BOOT                         /* app_boot: the splash stays a while */
void app_boot(void);
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */

#define APP_TICK                         /* app_tick: MIDI in (stamped), the clock, THRU, clock out: 1 kHz */
#define APP_BTDEV                        /* Bluetooth MIDI devices (lib/btdev.h): the connections page (EDIT) */
#define APP_USB_HOST_NAME                /* the USB device hosted, by its own name: HOST TO AMENITY */
void app_tick(void);
#define APP_LOOP                         /* every main-loop pass: the Wi-Fi frames taken */
void app_loop(void);
#define APP_SYSEX                        /* plat_sysex_room: the readings' stream to the computer never waits */
int app_sysex(const uint8_t *p, uint32_t n);

/* the store: the patch (OBJ_PATCH), the panel calibration (the platform's), Bluetooth's address (the radio is
 * Bluetooth's: ble_stack = "own"), the Wi-Fi record (AERIAL never joins a network: MODE OFF). The patch and the Wi-Fi
 * record sit apart from GABBERKIX's presets (0xDA000) and settings (0xFC000) */
enum { OBJ_PANEL, OBJ_BLE, OBJ_WIFI, OBJ_PATCH, OBJ_PRESETS_A, OBJ_PRESETS_B, OBJ_SETTINGS, OBJ_NOBJ };   /* (numbered for
                                         * good: only ever added). The 27 presets, one a key: keys 0..13 in A, 14..26 in
                                         * B. OBJ_SETTINGS: the MIDI channel (kept with SAVE) */
#define APP_STORE_MAP {0xDC000u, 0xDE000u, 0xD8000u, 0xD6000u, 0xD4000u, 0xD2000u, 0xD0000u}

void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
#define APP_HOST_CMD                     /* "splash": the start's picture (the simulator's start skips it) */
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d);
