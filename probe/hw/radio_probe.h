/* SPDX-License-Identifier: GPL-3.0-only */
/* AERIAL probe: the register reads and the few writes the probe makes to the FM-1's radio, kept apart from the app
 * (fm1.toml vendored = ["hw/"]: an app's own hardware code outside the BSP, tools/build.py). Everything here is an
 * experiment: which of these numbers move with the air around the FM-1 is what the probe is for.
 *
 * Bluetooth (fm1-base's own stack, docs/bt/BLE-HW-FACTS.md):
 *   - the baseband RAM block's base is in 0x2FC84 (§2.2); link 0's 324-byte control block is at +0x40 (§4);
 *   - in it, RSSI0-3 at 0x138 ("engine-written; dBm = 21 - (RSSI2 & 63) - T[(RSSI2 >> 8) & 63]", §3), RX_GAIN0 at
 *     0x124 and ANL_OUT at 0x140 (both "0, unused for 1M": we look anyway);
 *   - the BT AGC configuration words 0x2FD80-0x2FD94 (§2.2; 0x2FD8C read back as the inquiry RSSI in BT Classic,
 *     BT-CLASSIC.md §10). 0x2FD98 / 0x2FD9C (the AGC table's index and data port) are never touched: a read of a data
 *     port may move its index;
 *   - the tuning: while the stack scans (state 1) the engine listens on channel index 37, 38, 39 in turn, and FRQ_TBL0
 *     / FRQ_TBL1 (0x0B8 / 0x0E0, 40 bytes each) give each index's frequency as MHz - 2402. Writing all three to one
 *     value parks the scanner on that frequency (the PLL table has one entry per MHz, 2402..2482: §2.4). Whether the
 *     engine takes the tables at each event or only at the scan's start is part of what we measure: the advertising
 *     reports stop arriving when it really listens elsewhere. The driver writes the tables again at every link start
 *     (hw_link_open, cb_channels), so the app applies its value every millisecond while it tunes.
 *
 * Wi-Fi (fm1-base's own stack on felucca-bsp's chip/fm1_wifi.h: Ralink's RT3070 MAC layout):
 *   - RX_STA_CNT0 0x1700: [15:0] frames with a bad CRC, [31:16] PHY errors; RX_STA_CNT1 0x1704: [15:0] false CCA (the
 *     receiver saw energy that was not a frame), [31:16] PLCP errors. Both clear when read. (RX_STA_CNT2 0x1708 is
 *     fm1-base's own reading: left alone.)
 *   - CH_IDLE_STA 0x1130, CH_BUSY_STA 0x1134: the channel's idle and busy time (us) since the last read, counted while
 *     CH_TIME_CFG 0x110C enables it (bit 0 the timer, bits 1-4 TX, RX, NAV, EIFS count as busy), as Linux's rt2800
 *     driver uses them for its channel survey. Whether JieLi's "wl30" core has them is part of what we measure. */
#pragma once
#include <stdint.h>

#define RP_TBL0 0x0B8u                   /* FRQ_TBL0 in the control block */
#define RP_TBL1 0x0E0u                   /* FRQ_TBL1 */
#define RP_NAGC 6u                       /* 0x2FD80 .. 0x2FD94 */

struct rp_ble {                          /* one reading of the Bluetooth side */
    uint16_t rssi[4];
    uint32_t rx_gain, anl, agc[RP_NAGC];
};

#define RP_RX_STA_CNT0 0x1700u
#define RP_RX_STA_CNT1 0x1704u
#define RP_CH_TIME_CFG 0x110Cu
#define RP_CH_IDLE_STA 0x1130u
#define RP_CH_BUSY_STA 0x1134u

#ifndef PLAT_HOST
static inline uint32_t rp_rd32(uint32_t a) { return *(volatile uint32_t *)(uintptr_t)a; }
static inline uint16_t rp_rd16(uint32_t a) { return *(volatile uint16_t *)(uintptr_t)a; }
static inline void rp_wr8(uint32_t a, uint8_t v) { *(volatile uint8_t *)(uintptr_t)a = v; }

/* link 0's control block, 0 while the baseband has no RAM block (Bluetooth not started) or it is not in the SRAM */
static uint32_t rp_cb(void)
{
    uint32_t b = rp_rd32(0x2FC84u);
    return b >= 0x01C00000u && b < 0x01C80000u ? b + 0x40u : 0u;
}
static int rp_ble_read(struct rp_ble *r)
{
    uint32_t cb = rp_cb(), i;
    if (!cb)
        return 0;
    for (i = 0; i < 4u; i++)
        r->rssi[i] = rp_rd16(cb + 0x138u + 2u * i);
    r->rx_gain = rp_rd32(cb + 0x124u);
    r->anl = rp_rd32(cb + 0x140u);
    for (i = 0; i < RP_NAGC; i++)
        r->agc[i] = rp_rd32(0x2FD80u + 4u * i);
    return 1;
}
/* the scanner's three channels to 2402 + off MHz (0..80); off < 0: back to 37 / 38 / 39 (2402, 2426, 2480) */
static void rp_ble_tune(int32_t off)
{
    static const uint8_t ADV[3] = {0, 24, 78};
    uint32_t cb = rp_cb(), i;
    if (!cb)
        return;
    for (i = 0; i < 3u; i++) {
        uint8_t v = off < 0 ? ADV[i] : (uint8_t)off;
        rp_wr8(cb + RP_TBL0 + 37u + i, v);
        rp_wr8(cb + RP_TBL1 + 37u + i, v);
    }
}
static uint32_t rp_ble_tuned(void)       /* FRQ_TBL0[37] as it is: the frequency the scanner is given, MHz - 2402 */
{
    uint32_t cb = rp_cb();
    return cb ? *(volatile uint8_t *)(uintptr_t)(cb + RP_TBL0 + 37u) : 0u;
}
#else
/* the host simulator: stand-ins that move a little, so the screens and the log can be tried */
static uint32_t rp_seed = 12345u;
static uint32_t rp_rand(void) { rp_seed = rp_seed * 1664525u + 1013904223u; return rp_seed >> 8; }
static int32_t rp_host_off = -1;
static int rp_ble_read(struct rp_ble *r)
{
    uint32_t i;
    for (i = 0; i < 4u; i++)
        r->rssi[i] = (uint16_t)(i == 2u ? 0x1800u + (rp_rand() & 7u) : 0u);
    r->rx_gain = 0;
    r->anl = 0;
    for (i = 0; i < RP_NAGC; i++)
        r->agc[i] = 0x100u * i + (i == 3u ? (uint32_t)(800 + (int32_t)(rp_rand() % 400u)) : 0u);
    return 1;
}
static void rp_ble_tune(int32_t off) { rp_host_off = off; }
static uint32_t rp_ble_tuned(void) { return rp_host_off < 0 ? 0u : (uint32_t)rp_host_off; }
#endif
