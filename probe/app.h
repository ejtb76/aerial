/* SPDX-License-Identifier: GPL-3.0-only */
/* AERIAL probe: a measuring firmware for the FM-1's radio. It shows, logs over USB and makes audible the raw numbers
 * the Bluetooth and Wi-Fi receivers and the keys' converter give, to find which of them move with a hand, a phone, a
 * microwave oven or a running appliance near the FM-1: the ground the AERIAL drone synth will be built on. */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "AERIAL PROBE"
#define APP_SPLASH_RGB RGB(120, 200, 255)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */

#define APP_TICK                         /* 1 kHz: the Bluetooth registers read */
void app_tick(void);
#define APP_LOOP                         /* every main-loop pass: the Wi-Fi frames taken */
void app_loop(void);
#define APP_BLE_PEERS                    /* every advertising report the scan hears (app_ble_scan_report) */
#define APP_SYSEX                        /* plat_sysex_room: the stream to the computer never waits */
int app_sysex(const uint8_t *p, uint32_t n);

/* the keys' raw readings (plat_sense), not velocity: lib/touch.h's hooks, the app's own */
#define APP_KEY_SENSE
void app_key_sample(uint32_t key, uint32_t v, uint32_t ticks, int driven);
int app_key_drive(uint32_t key);
void app_key_probe(uint32_t key, uint32_t v, uint32_t pressed);
int app_key_led_ok(uint32_t key);
void app_host_key(uint32_t k, uint32_t vel, uint32_t press);
void app_host_tick(void);

/* the store: the panel calibration (the platform's), Bluetooth's address (the radio is Bluetooth's: ble_stack =
 * "own"), and the Wi-Fi record (plat.h PLAT_WIFI_STORE_SIZE; the probe never joins a network, so it stays MODE OFF) */
enum { OBJ_PANEL, OBJ_BLE, OBJ_WIFI, OBJ_NOBJ };
#define APP_STORE_MAP {0xDC000u, 0xDE000u, 0xD8000u}   /* (the Wi-Fi record at 0xD8000: GABBERKIX keeps its
                                                            * presets at 0xDA000, left alone) */

void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
