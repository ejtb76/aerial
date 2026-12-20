/* SPDX-License-Identifier: GPL-3.0-only */
/* AERIAL probe (see app.h). Three sources, one at a time, chosen with ALGORITHM:
 *
 *   BT    the Bluetooth receiver, its scanner parked on one frequency (K1: 2402..2480 MHz, or 37/38/39 as the stack
 *         has them): the control block's RSSI words, RX_GAIN, ANL_OUT and the AGC block, read every millisecond, and
 *         the advertising reports heard (how many a second, their RSSI word). hw/radio_probe.h says where each is.
 *   WIFI  the Wi-Fi receiver on one channel (K1: 1..13) taking every frame, bad ones too: frames a second, their
 *         signal on each of the RXWI's three RSSI bytes, the strongest, the loudest transmitter's own, and the MAC's
 *         counters (bad CRC, PHY errors, false CCA, PLCP errors, channel busy and idle time).
 *   KEYS  the keys' converter as the scan reads it (every key on the two analog rows every ~2.2 ms, 1023 open): one key
 *         (K1) and all of them, their mean and their span.
 *
 * Every frame (about 60 a second) each reading's window is closed: its mean (or its count a second), whether it moved,
 * into a history the graph draws, and to the computer as one SysEx frame (tools/aerial_log.py writes them to CSV).
 * SELECT picks the reading the graph shows and PLAY makes audible (a tone whose pitch follows it, over the range the
 * graph shows); ARP sweeps K1's range and draws the picked reading against frequency; REC puts a numbered marker in the
 * log ("hand on now"). A dot before a reading lights while it moves: that is the first thing to look at. */
#include "fastmath.h"
#include "hw/radio_probe.h"

enum { M_BT, M_WIFI, M_KEYS, M_N };
#define NCH 14u                          /* readings a source has, at most */
#define HN 232u                          /* history points: the graph's width */
static const char *const MODE_NAME[M_N] = {"BT", "WIFI", "KEYS"};
static const char *const CH_NAME[M_N][NCH] = {
    {"RSSI0", "RSSI1", "RSSI2", "RSSI3", "RX GAIN", "ANL OUT", "AGC 80", "AGC 84", "AGC 88", "AGC 8C", "AGC 90",
     "AGC 94", "ADV/S", "ADV RSSI"},
    {"FRAMES/S", "RSSI A", "RSSI B", "RSSI C", "STRONGEST", "LOUDEST TX", "CRC ERR/S", "PHY ERR/S", "FALSE CCA/S",
     "PLCP ERR/S", "BUSY US/S", "IDLE US/S"},
    {"KEY", "KEY SPAN", "ALL KEYS", "ALL SPAN", "SAMPLES/S"},
};
static const uint8_t NCH_OF[M_N] = {14, 12, 5};
/* the readings that are counts in a window, shown and logged per second */
#define RATE_BT ((1u << 12))
#define RATE_WIFI ((1u << 0) | (1u << 6) | (1u << 7) | (1u << 8) | (1u << 9) | (1u << 10) | (1u << 11))
#define RATE_KEYS ((1u << 4))
static const uint32_t RATE_OF[M_N] = {RATE_BT, RATE_WIFI, RATE_KEYS};

/* --------------------------------------------------------------- readings --- */
typedef struct {
    int32_t sum, mn, mx, last;
    uint32_t n, chg;                     /* samples, and how many differed from the one before */
} acc_t;
static acc_t acc[NCH];                   /* the open window: the tick, the scan and the main loop add */

static void acc_add(acc_t *a, int32_t v)
{
    if (!a->n || v < a->mn)
        a->mn = v;
    if (!a->n || v > a->mx)
        a->mx = v;
    if (a->n && v != a->last)
        a->chg++;
    a->sum += v;
    a->n++;
    a->last = v;
}

static volatile uint8_t mode;            /* M_* */
static int32_t tune[M_N] = {-1, 6, 0};   /* BT: MHz - 2402, -1 the stack's own 37/38/39; WIFI: channel; KEYS: key */
static uint8_t sel[M_N];                 /* the reading picked, per source */
static volatile uint8_t bt_ok;           /* BT: the scan runs (the tick reads and tunes) */
static volatile int32_t bt_off = -1;     /* the frequency the tick keeps the scanner on */
static uint8_t wifi_ok;                  /* WIFI: the receiver is set up on the channel */
static uint32_t marker;                  /* REC's count */

/* the closed windows: their values, and the history */
static int32_t val[NCH];
static uint8_t has[NCH], moved[NCH];
static uint32_t moved_at[NCH];           /* when each last moved (ms): the dot */
static int32_t hist[NCH][HN];
static uint8_t hist_ok[NCH][HN];
static uint32_t hist_at;                 /* the next point's index */
static uint32_t win_t0, win_dt;          /* the window's start (ms) and length */
#define RW 16u                           /* the counts' rate: over the last 16 windows (~0.27 s), steadier than one */
static uint32_t rw_n[NCH][RW], rw_dt[RW], rw_at;

/* the sweep: K1's range stepped, the picked reading's mean at each step */
#define SW_MAX 81u
static uint8_t sweep;
static int32_t sw_pos, sw_lo, sw_hi;
static uint32_t sw_t0, sw_dwell, sw_wins;
static int32_t sw_sum[NCH], sw_n[NCH];
static int32_t spec[NCH][SW_MAX];
static uint8_t spec_ok[NCH][SW_MAX];

/* -------------------------------------------------------------- the tick --- */
void app_tick(void)
{
    struct rp_ble r;
    uint32_t i;
    if (mode != M_BT || !bt_ok)
        return;
    rp_ble_tune(bt_off);                 /* (again every millisecond: a link start writes the tables back) */
    if (!rp_ble_read(&r))
        return;
    for (i = 0; i < 4u; i++)
        acc_add(&acc[i], r.rssi[i]);
    acc_add(&acc[4], (int32_t)r.rx_gain);
    acc_add(&acc[5], (int32_t)r.anl);
    for (i = 0; i < RP_NAGC; i++)
        acc_add(&acc[6u + i], (int32_t)r.agc[i]);
}

/* the scan's advertising reports (main loop, APP_BLE_PEERS) */
void app_ble_scan_report(const uint8_t *pdu, uint32_t n, uint32_t rssi)
{
    uint32_t f;
    (void)pdu, (void)n;
    if (mode != M_BT)
        return;
    f = plat_lock();
    acc[12].n++;                         /* (a count: the window's) */
    acc_add(&acc[13], (int32_t)rssi);
    plat_unlock(f);
}
void app_ble_device_keys(const struct plat_ble_keys *k) { (void)k; }

/* ------------------------------------------------------------------ Wi-Fi --- */
/* the loudest transmitter: the frames' second address, counted (halved every second), its frames' signal */
#define TX_N 8u
static struct {
    uint8_t a[6];
    uint32_t cnt;
    int32_t rsum, rn;
} txs[TX_N];
static int32_t top_tx = -1;

static void tx_frame(const uint8_t *mac, int32_t rssi)
{
    uint32_t i, k, low = 0;
    for (i = 0; i < TX_N; i++) {
        for (k = 0; k < 6u && txs[i].a[k] == mac[k]; k++)
            ;
        if (k == 6u)
            break;
        if (txs[i].cnt < txs[low].cnt)
            low = i;
    }
    if (i == TX_N) {                     /* a new one takes the quietest place */
        i = low;
        for (k = 0; k < 6u; k++)
            txs[i].a[k] = mac[k];
        txs[i].cnt = 0;
        txs[i].rsum = txs[i].rn = 0;
        if ((int32_t)i == top_tx)
            top_tx = -1;
    }
    txs[i].cnt += 16u;
    txs[i].rsum += rssi;
    txs[i].rn++;
}

/* the receiver: felucca-bsp's chip/fm1_wifi.h and fm1-base's own stack (device/wifi_own.c, in the unity build before
 * the app). The host simulator builds the app before wifi_own.c: stand-in frames there */
#ifndef PLAT_HOST
static uint32_t wifi_ch_cfg;             /* CH_TIME_CFG as found, put back on leaving */
static int ww_up(void) { return own_radio_up() == 1; }
static void ww_chan(uint32_t ch) { fm1_wifi_set_channel(ch); }
static void ww_setup(uint32_t ch)
{
    fm1_wifi_mac_wr(FM1_WIFI_RX_FILTER, 0u);   /* every frame, bad CRC and PHY errors too */
    fm1_wifi_set_channel(ch);
    wifi_ch_cfg = fm1_wifi_mac_rd(RP_CH_TIME_CFG);
    fm1_wifi_mac_wr(RP_CH_TIME_CFG, 0x1Fu);    /* the channel's busy time: the timer, TX, RX, NAV and EIFS as busy */
    (void)fm1_wifi_mac_rd(RP_RX_STA_CNT0);     /* (the counters from now) */
    (void)fm1_wifi_mac_rd(RP_RX_STA_CNT1);
    (void)fm1_wifi_mac_rd(RP_CH_IDLE_STA);
    (void)fm1_wifi_mac_rd(RP_CH_BUSY_STA);
}
static void ww_leave(void)
{
    fm1_wifi_mac_wr(FM1_WIFI_RX_FILTER, FM1_WIFI_RX_FILTER_STA);
    fm1_wifi_mac_wr(RP_CH_TIME_CFG, wifi_ch_cfg);
}
/* one waiting frame: its RXWI (16 bytes) then the 802.11 frame; n its bytes (0 none) */
static const uint8_t *ww_rx(int32_t *n)
{
    *n = fm1_wifi_rx(wifi_rxb, OWN_RX_MAX);
    return (const uint8_t *)wifi_rxb + 4u;
}
static uint32_t ww_mpdu(const uint8_t *f) { return fm1_wifi_rx_mpdu_len(f); }
static void ww_counters(uint32_t c[6])   /* CRC, PHY, false CCA, PLCP errors, busy us, idle us since the last call */
{
    uint32_t c0 = fm1_wifi_mac_rd(RP_RX_STA_CNT0), c1 = fm1_wifi_mac_rd(RP_RX_STA_CNT1);
    c[0] = c0 & 0xFFFFu, c[1] = c0 >> 16, c[2] = c1 & 0xFFFFu, c[3] = c1 >> 16;
    c[4] = fm1_wifi_mac_rd(RP_CH_BUSY_STA);
    c[5] = fm1_wifi_mac_rd(RP_CH_IDLE_STA);
}
#else
static uint8_t ww_buf[64];
static uint32_t ww_t;
static int ww_up(void) { return 1; }
static void ww_chan(uint32_t ch) { (void)ch; }
static void ww_setup(uint32_t ch) { (void)ch; ww_t = plat_ms(); }
static void ww_leave(void) {}
static const uint8_t *ww_rx(int32_t *n)  /* ~150 frames a second from three transmitters */
{
    uint32_t i, src;
    *n = 0;
    if (plat_ms() - ww_t < 7u)
        return ww_buf;
    ww_t = plat_ms();
    src = rp_rand() % 3u;
    for (i = 0; i < sizeof ww_buf; i++)
        ww_buf[i] = 0;
    ww_buf[2] = 40;
    ww_buf[8] = (uint8_t)(int8_t)(-40 - 15 * (int32_t)src - (int32_t)(rp_rand() % 5u));
    ww_buf[9] = (uint8_t)(int8_t)-95;
    ww_buf[16 + 10] = (uint8_t)(0x10u + src);
    *n = 56;
    return ww_buf;
}
static uint32_t ww_mpdu(const uint8_t *f) { return (uint32_t)(f[2] | f[3] << 8) & 0xFFFu; }
static void ww_counters(uint32_t c[6])
{
    c[0] = rp_rand() % 3u, c[1] = 0, c[2] = rp_rand() % 6u, c[3] = 0, c[4] = 3000u + rp_rand() % 500u, c[5] = 14000u;
}
#endif
#define WW_RXWI 16u                      /* (FM1_WIFI_RXWI) */

static void wifi_setup(void) { ww_setup((uint32_t)tune[M_WIFI]); }
static void wifi_leave(void)
{
    if (!wifi_ok)
        return;
    wifi_ok = 0;
    ww_leave();
}

static uint8_t wifi_ever;                /* the receiver was set up once: its queue is emptied in the other sources too */
void app_loop(void)                      /* every main-loop pass: the frames that wait, a few at a time */
{
    uint32_t i;
    if (mode != M_WIFI || !wifi_ok) {
        int32_t n;
        for (i = 0; wifi_ever && i < 8u; i++)
            if (ww_rx(&n), n <= 0)
                break;
        return;
    }
    for (i = 0; i < 32u; i++) {
        int32_t n;
        const uint8_t *f = ww_rx(&n);
        int32_t a, b, c, best;
        if (n <= 0)
            break;
        a = (int8_t)f[8], b = (int8_t)f[9], c = (int8_t)f[10];
        best = -128;                     /* the strongest chain that read anything (a chain not there reads 0) */
        best = a < 0 && a > best ? a : best;
        best = b < 0 && b > best ? b : best;
        best = c < 0 && c > best ? c : best;
        acc[0].n++;
        acc_add(&acc[1], a);
        acc_add(&acc[2], b);
        acc_add(&acc[3], c);
        if (best > -128)
            acc_add(&acc[4], best);
        if ((uint32_t)n >= WW_RXWI + 16u && ww_mpdu(f) >= 16u)
            tx_frame(f + WW_RXWI + 10u, a);   /* (addr2: every frame but ACK and CTS has one) */
    }
}

static void wifi_window(uint32_t dt)     /* the window's end: the counters, and the loudest transmitter */
{
    static uint32_t halved;
    uint32_t i, best = 0;
    int32_t top = -1;
    uint32_t c[6];
    ww_counters(c);
    for (i = 0; i < 6u; i++)
        acc[6u + i].n += c[i];
    (void)dt;
    for (i = 0; i < TX_N; i++)
        if (txs[i].cnt > best)
            best = txs[i].cnt, top = (int32_t)i;
    top_tx = top;
    if (top >= 0 && txs[top].rn)
        acc_add(&acc[5], txs[top].rsum / txs[top].rn);
    for (i = 0; i < TX_N; i++)
        txs[i].rsum = txs[i].rn = 0;
    if (plat_ms() - halved >= 1000u) {
        halved = plat_ms();
        for (i = 0; i < TX_N; i++)
            txs[i].cnt /= 2u;
    }
}

/* ------------------------------------------------------------------- keys --- */
static volatile int32_t key_pick;        /* the key KEY and KEY SPAN read */

void app_key_sample(uint32_t key, uint32_t v, uint32_t ticks, int driven)
{
    (void)ticks, (void)driven;
    if (mode != M_KEYS)
        return;
    acc_add(&acc[2], (int32_t)v);        /* (the scan's interrupt: the main loop locks around its window) */
    acc[4].n++;
    if ((int32_t)key == key_pick)
        acc_add(&acc[0], (int32_t)v);
}
int app_key_drive(uint32_t key) { (void)key; return 0; }   /* never driven: the pull-up's reading only */
void app_key_probe(uint32_t key, uint32_t v, uint32_t pressed) { (void)key, (void)v, (void)pressed; }
int app_key_led_ok(uint32_t key) { (void)key; return 1; }

#ifdef PLAT_HOST
static uint8_t host_down[NKEYS];
void app_host_key(uint32_t k, uint32_t vel, uint32_t press)
{
    (void)press;
    if (k < NKEYS)
        host_down[k] = vel != 0u;
}
void app_host_tick(void)                 /* every ms: the analog keys in turn, as the scan's ~2.2 ms a key */
{
    static uint32_t k;
    uint32_t i;
    for (i = 0; i < 9u; i++, k = (k + 1u) % 20u)
        app_key_sample(k, host_down[k] ? 300u + rp_rand() % 20u : 1023u - (rp_rand() % 3u == 0u), 0, 0);
}
#else
void app_host_key(uint32_t k, uint32_t vel, uint32_t press) { (void)k, (void)vel, (void)press; }
void app_host_tick(void) {}
#endif

/* ------------------------------------------------------------------ sound --- */
/* PLAY: a tone whose pitch follows the picked reading over the graph's range, 110 Hz at its bottom, 880 at its top */
static volatile uint8_t son_on;
static volatile float son_hz = 220.0f;
static float son_ph1, son_ph2, son_f, son_lvl, gain_now;

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i;
    float target = son_on ? 0.2f : 0.0f, hz = son_hz;
    float gain = (float)master_q12 / 4096.0f * 8300000.0f;
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port))
        ;                                /* (MIDI in is not used: emptied) */
    for (i = 0; i < n; i++) {
        float s;
        son_f += (hz - son_f) * 0.0015f;               /* a glide of ~15 ms */
        son_lvl += (target - son_lvl) * 0.002f;
        gain_now += (gain - gain_now) * 0.004f;
        son_ph1 += son_f / 44100.0f;
        son_ph2 += son_f * 1.003f / 44100.0f;
        if (son_ph1 >= 1.0f)
            son_ph1 -= 1.0f;
        if (son_ph2 >= 1.0f)
            son_ph2 -= 1.0f;
        s = (fm_sinf(son_ph1 * 6.2831853f) + 0.5f * fm_sinf(son_ph2 * 6.2831853f)) * son_lvl * gain_now;
        lr[2 * i] = (int32_t)s;
        lr[2 * i + 1] = (int32_t)s;
    }
}
void app_panic(void)
{
    son_on = 0;
    son_lvl = 0.0f;
}

int app_sysex(const uint8_t *p, uint32_t n)
{
    (void)p, (void)n;
    return 0;
}

/* ------------------------------------------------------------- the source --- */
static void reset_readings(void)
{
    uint32_t f = plat_lock(), i, k;
    for (i = 0; i < NCH; i++) {
        acc[i].n = acc[i].chg = 0;
        acc[i].sum = 0;
        has[i] = moved[i] = 0;
        moved_at[i] = 0;
        for (k = 0; k < HN; k++)
            hist_ok[i][k] = 0;
        for (k = 0; k < SW_MAX; k++)
            spec_ok[i][k] = 0;
        for (k = 0; k < RW; k++)
            rw_n[i][k] = 0;
        sw_sum[i] = sw_n[i] = 0;
    }
    plat_unlock(f);
}

static void sweep_range(void)
{
    if (mode == M_BT)
        sw_lo = 0, sw_hi = 78, sw_dwell = 60u;
    else
        sw_lo = 1, sw_hi = 13, sw_dwell = 300u;
}

/* the source's tuning applied (K1, a sweep's step) */
static void apply_tune(void)
{
    uint32_t i;
    if (mode == M_BT)
        bt_off = tune[M_BT];
    else if (mode == M_WIFI && wifi_ok)
        ww_chan((uint32_t)tune[M_WIFI]);
    else if (mode == M_KEYS)
        key_pick = tune[M_KEYS];
    for (i = 0; i < TX_N; i++)
        txs[i].cnt = 0;
}

static void leave_mode(void)
{
    if (mode == M_BT) {
        bt_ok = 0;
        rp_ble_tune(-1);
        plat_ble_scan(0);
    } else if (mode == M_WIFI) {
        wifi_leave();
    } else {
        plat_sense(0);
    }
}

static void set_mode(int m)
{
    leave_mode();
    mode = (uint8_t)m;
    sweep = 0;
    reset_readings();
    if (m == M_KEYS)
        plat_sense(1);
    apply_tune();                        /* (BT and WIFI start in app_frame, once their radio is up) */
}

/* the radio started for the source asked (main loop, every frame) */
static void radio_poll(void)
{
    if (mode == M_BT && !bt_ok && plat_ble_radio() == BLE_READY) {
        plat_ble_scan(1);
        bt_off = tune[M_BT];
        bt_ok = 1;
    } else if (mode == M_WIFI && !wifi_ok && ww_up()) {
        wifi_setup();
        wifi_ok = 1;
        wifi_ever = 1;
    }
}

/* -------------------------------------------------------------- windows --- */
static void send_frame(uint32_t now);

static void close_window(uint32_t now)
{
    acc_t w[NCH];
    uint32_t i, f, nch = NCH_OF[mode], rate = RATE_OF[mode], dt = now - win_t0;
    if (dt == 0u)
        return;
    if (mode == M_WIFI && wifi_ok)
        wifi_window(dt);
    f = plat_lock();
    for (i = 0; i < NCH; i++) {
        w[i] = acc[i];
        acc[i].n = acc[i].chg = 0;
        acc[i].sum = 0;
    }
    plat_unlock(f);
    win_t0 = now;
    win_dt = dt;
    rw_dt[rw_at] = dt;
    for (i = 0; i < nch; i++)
        rw_n[i][rw_at] = w[i].n;
    rw_at = (rw_at + 1u) % RW;
    for (i = 0; i < nch; i++) {
        int32_t v;
        int ok = 1, mv;
        if (rate >> i & 1u) {
            uint32_t k, sn = 0, sd = 0;
            for (k = 0; k < RW; k++)
                sn += rw_n[i][k], sd += rw_dt[k];
            v = (int32_t)(!sd ? 0u : sn < 4000000u ? sn * 1000u / sd : sn / sd * 1000u);   /* (no 64-bit divide) */
        }
        else if (mode == M_KEYS && (i == 1u || i == 3u))   /* the spans: of the key, and of all keys */
            ok = w[i - 1u].n != 0u, v = ok ? w[i - 1u].mx - w[i - 1u].mn : 0;
        else
            ok = w[i].n != 0u, v = ok ? w[i].sum / (int32_t)w[i].n : 0;
        mv = ok && has[i] && (v != val[i] || ((rate >> i & 1u) ? 0 : w[i].mn != w[i].mx));
        if (rate >> i & 1u)
            mv = has[i] && v != val[i];
        moved[i] = (uint8_t)mv;
        if (mv)
            moved_at[i] = now;
        if (ok)
            val[i] = v;
        has[i] = (uint8_t)ok;
        hist[i][hist_at] = v;
        hist_ok[i][hist_at] = (uint8_t)ok;
    }
    hist_at = (hist_at + 1u) % HN;
    if (sweep) {                         /* the step's mean (its first window left out: the retune's) */
        if (sw_wins++ > 0u)
            for (i = 0; i < nch; i++)
                if (has[i])
                    sw_sum[i] += val[i], sw_n[i]++;
        if (now - sw_t0 >= sw_dwell) {
            for (i = 0; i < nch; i++) {
                spec[i][sw_pos - sw_lo] = sw_n[i] ? sw_sum[i] / sw_n[i] : 0;
                spec_ok[i][sw_pos - sw_lo] = sw_n[i] != 0;
                sw_sum[i] = sw_n[i] = 0;
            }
            sw_pos = sw_pos >= sw_hi ? sw_lo : sw_pos + 1;
            tune[mode] = sw_pos;
            apply_tune();
            sw_t0 = now;
            sw_wins = 0;
        }
    }
    send_frame(now);
}

/* the window to the computer: F0 7D 45 54 01, mode, tune + 1 (2 x 7 bits), marker (2 x 7), dt ms (2 x 7), time ms
 * (4 x 7), the count of readings, then each: flags (bit 0 has a value, bit 1 moved) and the value (5 x 7 bits, two's
 * complement), F7. Sent only when the ring has room: a frame never waits (dropped frames are counted on screen) */
static uint32_t sx_sent, sx_dropped;
static uint8_t *put7(uint8_t *p, uint32_t v, uint32_t n)
{
    while (n--) {
        *p++ = (uint8_t)(v & 0x7Fu);
        v >>= 7;
    }
    return p;
}
static void send_frame(uint32_t now)
{
    uint8_t b[16 + NCH * 6u + 2u], *p = b;
    uint32_t i, nch = NCH_OF[mode];
    *p++ = 0xF0, *p++ = 0x7D, *p++ = 0x45, *p++ = 0x54, *p++ = 0x01;
    *p++ = mode;
    p = put7(p, (uint32_t)(tune[mode] + 1), 2);
    p = put7(p, marker, 2);
    p = put7(p, win_dt, 2);
    p = put7(p, now, 4);
    *p++ = (uint8_t)nch;
    for (i = 0; i < nch; i++) {
        *p++ = (uint8_t)(has[i] | moved[i] << 1);
        p = put7(p, (uint32_t)val[i], 5);
    }
    *p++ = 0xF7;
    if (plat_sysex_room() < (uint32_t)(p - b) + 8u || plat_sysex_send(b, (uint32_t)(p - b)) != 0) {
        if (plat_sysex_room() || sx_sent)
            sx_dropped++;
        return;
    }
    sx_sent++;
}

/* --------------------------------------------------------------------- UI --- */
static struct {
    char msg[2][24];
    uint32_t msg_until;
    uint32_t btn;
    uint32_t rec_lit;
    uint32_t drawn_list, drawn_graph;
} ui;

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}
static void int_text(int32_t v, char *b)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}
static void key_name(int32_t k, char *b)
{
    static const char *const N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    int32_t note = 53 + k;
    char o[12];
    b[0] = 0;
    text_cat(b, N[note % 12]);
    int_text(note / 12 - 1, o);
    text_cat(b, o);
}
static void tune_text(char *t)           /* K1's setting as the header shows it */
{
    char n[12];
    t[0] = 0;
    if (mode == M_BT) {
        if (tune[M_BT] < 0) {
            text_cat(t, "37/38/39");
        } else {
            int_text(2402 + tune[M_BT], n);
            text_cat(t, n);
            text_cat(t, " MHZ");
        }
    } else if (mode == M_WIFI) {
        int_text(tune[M_WIFI], n);
        text_cat(t, "CH ");
        text_cat(t, n);
    } else {
        key_name(tune[M_KEYS], n);
        text_cat(t, "KEY ");
        text_cat(t, n);
    }
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        text_cat(t, " ");
        text_cat(t, ui.msg[1]);
        ann_say(t, 0, ANN_NOW);
    }
}

static void say_tune(void)
{
    char t[24];
    tune_text(t);
    app_say(MODE_NAME[mode], t);
}

static void turn_tune(int32_t e)
{
    int32_t lo = mode == M_BT ? -1 : mode == M_WIFI ? 1 : 0, hi = mode == M_BT ? 80 : mode == M_WIFI ? 13 : 26;
    int32_t v = clamp(tune[mode] + e, lo, hi);
    if (mode == M_KEYS)                  /* the keys on the analog rows only (the top row has no converter) */
        while (v >= lo && v <= hi && !(plat_analog_mask() >> v & 1u))
            v += e > 0 ? 1 : -1;
    if (v < lo || v > hi || v == tune[mode])
        return;
    tune[mode] = v;
    sweep = 0;
    apply_tune();
    reset_readings();
    say_tune();
}

static void input(void)
{
    uint32_t btn = plat_buttons(), down = btn & ~ui.btn;
    int32_t e;
    if ((e = plat_enc(EN_ALGO)) != 0) {
        int m = ((int)mode + (e > 0 ? 1 : M_N - 1)) % M_N;
        set_mode(m);
        say_tune();
    }
    if ((e = plat_enc(EN_SELECT)) != 0) {
        int32_t n = NCH_OF[mode];
        sel[mode] = (uint8_t)(((int32_t)sel[mode] + e % n + n) % n);
        app_say(CH_NAME[mode][sel[mode]], "");
    }
    if ((e = plat_enc(EN_K1)) != 0)
        turn_tune(e);
    if (down >> B_PLAY & 1u) {
        son_on = (uint8_t)!son_on;
        app_say("SOUND", son_on ? "ON" : "OFF");
    }
    if ((down >> B_ARP & 1u) && mode != M_KEYS) {
        sweep = (uint8_t)!sweep;
        if (sweep) {
            uint32_t i, k;
            sweep_range();
            sw_pos = sw_lo;
            tune[mode] = sw_pos;
            apply_tune();
            sw_t0 = plat_ms();
            sw_wins = 0;
            for (i = 0; i < NCH; i++) {
                sw_sum[i] = sw_n[i] = 0;
                for (k = 0; k < SW_MAX; k++)
                    spec_ok[i][k] = 0;
            }
        }
        app_say("SWEEP", sweep ? "ON" : "OFF");
    }
    if (down >> B_REC & 1u) {
        char t[12];
        marker++;
        ui.rec_lit = plat_ms() + 400u;
        int_text((int32_t)marker, t);
        app_say("MARKER", t);
    }
    ui.btn = btn;
    plat_glow(1);
    plat_leds((son_on ? 1u << B_PLAY : 0u) | (sweep ? 1u << B_ARP : 0u) |
                  (plat_ms() < ui.rec_lit ? 1u << B_REC : 0u),
              mode == M_KEYS && tune[M_KEYS] >= 0 ? 1u << tune[M_KEYS] : 0u);
}
void app_input_only(void) { input(); }

/* the range the graph shows (and the tone follows): the visible history's, or the sweep's */
static int range_of(uint32_t c, int32_t *lo, int32_t *hi)
{
    uint32_t i, n = sweep ? (uint32_t)(sw_hi - sw_lo + 1) : HN;
    int any = 0;
    for (i = 0; i < n; i++) {
        int ok = sweep ? spec_ok[c][i] : hist_ok[c][i];
        int32_t v = sweep ? spec[c][i] : hist[c][i];
        if (!ok)
            continue;
        if (!any || v < *lo)
            *lo = v;
        if (!any || v > *hi)
            *hi = v;
        any = 1;
    }
    return any;
}

static void draw_header(uint32_t now)
{
    char t[24];
    uint32_t i;
    int32_t x = 6;
    cv_begin(240, 24, C_BLACK);
    if (now < ui.msg_until) {
        x = cv_text(6, 4, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 4, &FONT_B, ui.msg[1], C_HI);
    } else {
        for (i = 0; i < M_N; i++)
            x = cv_text(x, 4, &FONT_B, MODE_NAME[i], i == mode ? C_WHITE : C_DIM) + 8;
        tune_text(t);
        cv_text(234 - text_w(&FONT_XS, t), 6, &FONT_XS, t, sweep ? C_AMB : C_HI);
    }
    cv_rect(0, 23, 240, 1, C_LINE);
    cv_blit(0, 0);
}

static void draw_list(uint32_t now)
{
    uint32_t i, nch = NCH_OF[mode];
    char t[16];
    cv_begin(240, 94, C_BLACK);
    for (i = 0; i < nch; i++) {
        int32_t x = (int32_t)(i / 7u) * 120, y = (int32_t)(i % 7u) * 13 + 2;
        int on = i == sel[mode], live = moved_at[i] && now - moved_at[i] < 2000u;
        if (on)
            cv_rect(x + 1, y - 1, 118, 13, C_LINE);
        cv_rect(x + 3, y + 4, 4, 4, live ? RGB(80, 255, 120) : C_DIM);
        cv_text(x + 10, y, &FONT_T, CH_NAME[mode][i], on ? C_WHITE : C_GRAY);
        if (has[i])
            int_text(val[i], t);
        else
            t[0] = '-', t[1] = 0;
        cv_text(x + 116 - text_w(&FONT_T, t), y, &FONT_T, t, has[i] ? C_HI : C_DIM);
    }
    cv_blit(0, 26);
}

static void draw_graph(void)
{
    uint32_t c = sel[mode], i, n;
    int32_t lo = 0, hi = 0, span, px = -1, py = 0;
    char t[48], v[12];
    const int32_t top = 16, h = 86;
    cv_begin(240, 118, C_BLACK);
    t[0] = 0;
    text_cat(t, CH_NAME[mode][c]);
    if (sweep)
        text_cat(t, mode == M_BT ? "  2402-2480 MHZ" : "  CH 1-13");
    cv_text(4, 1, &FONT_T, t, C_WHITE);
    if (range_of(c, &lo, &hi)) {
        int_text(lo, v);
        t[0] = 0;
        text_cat(t, v);
        text_cat(t, " .. ");
        int_text(hi, v);
        text_cat(t, v);
        cv_text(236 - text_w(&FONT_T, t), 1, &FONT_T, t, C_GRAY);
    }
    span = hi - lo;
    cv_rect(4, top, 232, 1, C_LINE);
    cv_rect(4, top + h - 1, 232, 1, C_LINE);
    if (sweep) {                         /* bars: the picked reading at each step, the step now marked */
        n = (uint32_t)(sw_hi - sw_lo + 1);
        for (i = 0; i < n; i++) {
            int32_t x0 = 4 + (int32_t)(i * 232u / n), x1 = 4 + (int32_t)((i + 1u) * 232u / n) - 1, bh;
            if (x1 < x0)
                x1 = x0;
            if (spec_ok[c][i]) {
                bh = span ? (spec[c][i] - lo) * (h - 4) / span + 2 : h / 2;
                cv_rect(x0, top + h - 1 - bh, x1 - x0 + 1, bh, C_HI);
            }
            if ((int32_t)i == sw_pos - sw_lo)
                cv_rect(x0, top + h + 1, x1 - x0 + 1, 2, C_WHITE);
        }
    } else {                             /* the history, oldest at the left */
        for (i = 0; i < HN; i++) {
            uint32_t k = (hist_at + i) % HN;
            int32_t y;
            if (!hist_ok[c][k]) {
                px = -1;
                continue;
            }
            y = top + h - 2 - (span ? (hist[c][k] - lo) * (h - 4) / span : (h - 4) / 2);
            if (px >= 0)
                cv_line(px, py, 4 + (int32_t)i, y, C_HI);
            else
                cv_pset(4 + (int32_t)i, y, C_HI);
            px = 4 + (int32_t)i, py = y;
        }
    }
    t[0] = 0;                            /* the foot: the marker, the stream */
    int_text((int32_t)marker, v);
    text_cat(t, "M ");
    text_cat(t, v);
    text_cat(t, son_on ? "  SOUND" : "");
    cv_text(4, 105, &FONT_T, t, C_GRAY);
    t[0] = 0;
    if (sx_sent) {
        int_text((int32_t)sx_dropped, v);
        text_cat(t, "USB LOG");
        if (sx_dropped) {
            text_cat(t, " LOST ");
            text_cat(t, v);
        }
    }
    if (mode == M_BT && !bt_ok)
        text_cat(t, "BT STARTING");
    if (mode == M_WIFI && !wifi_ok)
        text_cat(t, "WIFI STARTING");
    cv_text(236 - text_w(&FONT_T, t), 105, &FONT_T, t, C_GRAY);
    cv_blit(0, 122);
}

/* the tone's pitch from the picked reading */
static void sound_follow(void)
{
    uint32_t c = sel[mode];
    int32_t lo = 0, hi = 0, v;
    float x;
    if (!son_on || !range_of(c, &lo, &hi))
        return;
    v = sweep ? spec[c][sw_pos - sw_lo] : val[c];
    x = hi > lo ? (float)(v - lo) / (float)(hi - lo) : 0.5f;
    son_hz = 110.0f * fm_exp2f(3.0f * fm_clampf(x, 0.0f, 1.0f));
}

void app_init(void) {}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    win_t0 = plat_ms();
    set_mode(M_BT);
}

void app_frame(void)
{
    uint32_t now = plat_ms();
    input();
    radio_poll();
    close_window(now);
    sound_follow();
    if (now - ui.drawn_graph >= 50u) {   /* 20 a second: the main loop never waits long on the screen */
        ui.drawn_graph = now;
        draw_header(now);
        draw_graph();
    }
    if (now - ui.drawn_list >= 200u) {
        ui.drawn_list = now;
        draw_list(now);
    }
    ann_tick(now);
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "mode"))
        *got = mode;
    else if (!strcmp(what, "tune"))
        *got = tune[mode];
    else if (!strcmp(what, "bt_ok"))
        *got = bt_ok;
    else if (!strcmp(what, "wifi_ok"))
        *got = wifi_ok;
    else if (!strcmp(what, "marker"))
        *got = (int)marker;
    else if (!strncmp(what, "has", 3))
        *got = has[atoi(what + 3) % NCH];
    else if (!strncmp(what, "val", 3))
        *got = val[atoi(what + 3) % NCH];
    else
        return 0;
    return 1;
}
#endif
