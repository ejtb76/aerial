/* SPDX-License-Identifier: GPL-3.0-only */
/* AERIAL's air: the Wi-Fi receiver on one channel, taking every frame (bad ones too), and the MAC's counters; each
 * main-loop frame closes a window of readings (as the probe's, probe/app.c), sends it to the computer
 * (tools/aerial_log.py) and turns five of them into the matrix's sources, 0..1 each:
 *
 *   TRAFFIC  frames a second
 *   SIGNAL   the busiest transmitter's signal (usually the router), dBm; held while it is silent
 *   NOISE    false CCA a second: energy the receiver heard that was not a frame
 *   BUSY     the channel's busy time, us a second
 *   ERRORS   frames with a bad CRC and PHY errors, a second
 *
 * Each source is ranged by what it did lately: its low and high follow it at once outward and relax inward over RANGE
 * (1 .. 120 s), so a source fills 0..1 whatever the room's level, and a steady one sits mid-way. Part of the unity
 * build (included by app.c): fm1-base's own Wi-Fi stack (device/wifi_own.c) is in scope on the device. */

enum { R_FRAMES, R_RSSI_A, R_RSSI_B, R_RSSI_C, R_STRONG, R_BUSIEST, R_CRC, R_PHY, R_CCA, R_PLCP, R_BUSY, R_IDLE, R_N };
#define R_RATES ((1u << R_FRAMES) | (1u << R_CRC) | (1u << R_PHY) | (1u << R_CCA) | (1u << R_PLCP) | (1u << R_BUSY) | \
                 (1u << R_IDLE))

typedef struct {
    int32_t sum, mn, mx, last;
    uint32_t n;
} acc_t;
static acc_t acc[R_N];
static void acc_add(acc_t *a, int32_t v)
{
    if (!a->n || v < a->mn)
        a->mn = v;
    if (!a->n || v > a->mx)
        a->mx = v;
    a->sum += v;
    a->n++;
    a->last = v;
}

static uint8_t air_ok, air_ever;         /* the receiver set up on the channel; once */
static uint32_t air_ch;                  /* the channel it is on */
static int32_t rd_val[R_N];              /* the last window's readings */
static uint8_t rd_has[R_N];
static uint32_t win_t0, win_dt;
#define RW 16u                           /* the counts' rate: over the last 16 windows (~0.27 s) */
static uint32_t rw_n[R_N][RW], rw_dt[RW], rw_at;
static uint32_t air_marker;              /* REC's count, in the log */

/* ---- the busiest transmitter: the frames' second address, counted (halved every second), its frames' signal */
#define TX_N 8u
static struct {
    uint8_t a[6];
    uint32_t cnt;
    int32_t rsum, rn;
} txs[TX_N];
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
    if (i == TX_N) {
        i = low;
        for (k = 0; k < 6u; k++)
            txs[i].a[k] = mac[k];
        txs[i].cnt = 0;
        txs[i].rsum = txs[i].rn = 0;
    }
    txs[i].cnt += 16u;
    txs[i].rsum += rssi;
    txs[i].rn++;
}

/* ---- the receiver: felucca-bsp's chip/fm1_wifi.h on fm1-base's own stack. Ralink's RT3070 MAC layout:
 * RX_STA_CNT0 0x1700 [15:0] bad CRC, [31:16] PHY errors; RX_STA_CNT1 0x1704 [15:0] false CCA, [31:16] PLCP errors (both
 * clear when read); CH_TIME_CFG 0x110C enables CH_IDLE_STA 0x1130 / CH_BUSY_STA 0x1134 (us since the last read). All
 * measured moving on an FM-1 with the probe (2026-11-25). The host simulator builds the app before wifi_own.c:
 * stand-in frames there */
#define RX_STA_CNT0 0x1700u
#define RX_STA_CNT1 0x1704u
#define CH_TIME_CFG 0x110Cu
#define CH_IDLE_STA 0x1130u
#define CH_BUSY_STA 0x1134u
#ifndef PLAT_HOST
static uint32_t ww_cfg;
static int ww_up(void) { return own_radio_up() == 1; }
static void ww_chan(uint32_t ch) { fm1_wifi_set_channel(ch); }
static void ww_setup(uint32_t ch)
{
    fm1_wifi_mac_wr(FM1_WIFI_RX_FILTER, 0u);   /* every frame, bad CRC and PHY errors too */
    fm1_wifi_set_channel(ch);
    ww_cfg = fm1_wifi_mac_rd(CH_TIME_CFG);
    fm1_wifi_mac_wr(CH_TIME_CFG, 0x1Fu);       /* the busy time: the timer, TX, RX, NAV and EIFS as busy */
    (void)fm1_wifi_mac_rd(RX_STA_CNT0);
    (void)fm1_wifi_mac_rd(RX_STA_CNT1);
    (void)fm1_wifi_mac_rd(CH_IDLE_STA);
    (void)fm1_wifi_mac_rd(CH_BUSY_STA);
}
static const uint8_t *ww_rx(int32_t *n)
{
    *n = fm1_wifi_rx(wifi_rxb, OWN_RX_MAX);
    return (const uint8_t *)wifi_rxb + 4u;
}
static uint32_t ww_mpdu(const uint8_t *f) { return fm1_wifi_rx_mpdu_len(f); }
static void ww_counters(uint32_t c[6])   /* CRC, PHY, false CCA, PLCP, busy us, idle us since the last call */
{
    uint32_t c0 = fm1_wifi_mac_rd(RX_STA_CNT0), c1 = fm1_wifi_mac_rd(RX_STA_CNT1);
    c[0] = c0 & 0xFFFFu, c[1] = c0 >> 16, c[2] = c1 & 0xFFFFu, c[3] = c1 >> 16;
    c[4] = fm1_wifi_mac_rd(CH_BUSY_STA);
    c[5] = fm1_wifi_mac_rd(CH_IDLE_STA);
}
#else
/* the host: ~150 frames a second from three transmitters, in bursts, and counters that wander */
static uint32_t hr_seed = 12345u;
static uint32_t hr_rand(void) { hr_seed = hr_seed * 1664525u + 1013904223u; return hr_seed >> 8; }
static uint8_t ww_buf[64];
static uint32_t ww_t;
static int ww_up(void) { return 1; }
static void ww_chan(uint32_t ch) { (void)ch; }
static void ww_setup(uint32_t ch) { (void)ch; ww_t = plat_ms(); }
static const uint8_t *ww_rx(int32_t *n)
{
    uint32_t i, src, burst = (plat_ms() / 1500u) % 3u == 0u;
    *n = 0;
    if (plat_ms() - ww_t < (burst ? 2u : 9u))
        return ww_buf;
    ww_t = plat_ms();
    src = hr_rand() % 3u;
    for (i = 0; i < sizeof ww_buf; i++)
        ww_buf[i] = 0;
    ww_buf[2] = 40;
    ww_buf[8] = (uint8_t)(int8_t)(-50 - 15 * (int32_t)src - (int32_t)(hr_rand() % 5u));
    ww_buf[9] = (uint8_t)(int8_t)-95;
    ww_buf[16 + 10] = (uint8_t)(0x10u + src);
    *n = 56;
    return ww_buf;
}
static uint32_t ww_mpdu(const uint8_t *f) { return (uint32_t)(f[2] | f[3] << 8) & 0xFFFu; }
static void ww_counters(uint32_t c[6])
{
    uint32_t t = plat_ms() / 16u;
    c[0] = hr_rand() % 4u, c[1] = hr_rand() % 2u, c[2] = 6u + (t % 200u < 60u ? hr_rand() % 20u : hr_rand() % 4u);
    c[3] = 0, c[4] = 3000u + (t % 300u) * 20u, c[5] = 14000u;
}
#endif

/* every main-loop pass: the frames that wait, a few at a time */
void app_loop(void)
{
    uint32_t i;
    int32_t n;
    if (!air_ok) {
        for (i = 0; air_ever && i < 8u; i++)   /* (set up once and paused: its queue emptied) */
            if (ww_rx(&n), n <= 0)
                break;
        return;
    }
    for (i = 0; i < 32u; i++) {
        const uint8_t *f = ww_rx(&n);
        int32_t a, b, c, best = -128;
        if (n <= 0)
            break;
        a = (int8_t)f[8], b = (int8_t)f[9], c = (int8_t)f[10];
        best = a < 0 && a > best ? a : best;  /* (the strongest of A and B: C, measured near -27, is not a signal) */
        best = b < 0 && b > best ? b : best;
        acc[R_FRAMES].n++;
        acc_add(&acc[R_RSSI_A], a);
        acc_add(&acc[R_RSSI_B], b);
        acc_add(&acc[R_RSSI_C], c);
        if (best > -128)
            acc_add(&acc[R_STRONG], best);
        if ((uint32_t)n >= 16u + 16u && ww_mpdu(f) >= 16u)
            tx_frame(f + 16u + 10u, a);   /* (addr2: every frame but ACK and CTS has one) */
    }
}

/* the receiver up once the radio is (main loop, every frame); the channel followed */
static void air_poll(uint32_t ch)
{
    if (!air_ok && ww_up()) {
        ww_setup(ch);
        air_ch = ch;
        air_ok = 1;
        air_ever = 1;
    } else if (air_ok && ch != air_ch) {
        uint32_t i;
        ww_chan(ch);
        air_ch = ch;
        for (i = 0; i < TX_N; i++)
            txs[i].cnt = 0;
    }
}

/* ---- the sources, ranged */
typedef struct {
    float lo, hi, x;
    uint8_t has;
} rng_t;
static rng_t air_rng[SRC_AIR];
static const float RNG_MIN[SRC_AIR] = {20.0f, 4.0f, 60.0f, 40000.0f, 20.0f};   /* the narrowest span each is stretched
                                                                         * over (a steady source: no noise blown up) */
static float air_norm[SRC_AIR];            /* 0..1, what the synth gets */
static int32_t air_raw[SRC_AIR];           /* the readings themselves, for the AIR page */

static void range_add(uint32_t s, float x, float dt, float mem_s)
{
    rng_t *r = &air_rng[s];
    float a = dt / mem_s, span, mid;
    if (!r->has) {
        r->lo = r->hi = x;
        r->has = 1;
    }
    r->lo = x < r->lo ? x : r->lo + (x - r->lo) * a;
    r->hi = x > r->hi ? x : r->hi + (x - r->hi) * a;
    span = r->hi - r->lo, mid = 0.5f * (r->hi + r->lo);
    if (span < RNG_MIN[s])
        span = RNG_MIN[s];
    air_norm[s] = fm_clampf((x - (mid - 0.5f * span)) / span, 0.0f, 1.0f);
}

static void send_frame(uint32_t now);

/* the window's end (main loop, every frame): the readings, the sources, the log */
static void air_window(uint32_t now, int32_t range_param)
{
    acc_t w[R_N];
    uint32_t i, f, dt = now - win_t0, c[6], best = 0;
    int32_t top = -1;
    float mem_s, src[SRC_AIR];
    if (dt == 0u)
        return;
    if (air_ok) {
        ww_counters(c);
        for (i = 0; i < 6u; i++)
            acc[R_CRC + i].n += c[i];
        for (i = 0; i < TX_N; i++)
            if (txs[i].cnt > best)
                best = txs[i].cnt, top = (int32_t)i;
        if (top >= 0 && txs[top].rn)
            acc_add(&acc[R_BUSIEST], txs[top].rsum / txs[top].rn);
        for (i = 0; i < TX_N; i++)
            txs[i].rsum = txs[i].rn = 0;
        {
            static uint32_t halved;
            if (now - halved >= 1000u) {
                halved = now;
                for (i = 0; i < TX_N; i++)
                    txs[i].cnt /= 2u;
            }
        }
    }
    f = plat_lock();
    for (i = 0; i < R_N; i++) {
        w[i] = acc[i];
        acc[i].n = 0;
        acc[i].sum = 0;
    }
    plat_unlock(f);
    win_t0 = now;
    win_dt = dt;
    rw_dt[rw_at] = dt;
    for (i = 0; i < R_N; i++)
        rw_n[i][rw_at] = w[i].n;
    rw_at = (rw_at + 1u) % RW;
    for (i = 0; i < R_N; i++) {
        if (R_RATES >> i & 1u) {
            uint32_t k, sn = 0, sd = 0;
            for (k = 0; k < RW; k++)
                sn += rw_n[i][k], sd += rw_dt[k];
            rd_val[i] = (int32_t)(!sd ? 0u : sn < 4000000u ? sn * 1000u / sd : sn / sd * 1000u);
            rd_has[i] = air_ok;
        } else if (w[i].n) {
            rd_val[i] = w[i].sum / (int32_t)w[i].n;
            rd_has[i] = 1;
        } else {
            rd_has[i] = i == R_BUSIEST && rd_has[i];   /* (the router's signal held between its frames) */
        }
    }
    if (!air_ok)
        return;
    src[SRC_TRAFFIC] = (float)rd_val[R_FRAMES];
    src[SRC_SIGNAL] = (float)rd_val[R_BUSIEST];
    src[SRC_NOISE] = (float)rd_val[R_CCA];
    src[SRC_BUSY] = (float)rd_val[R_BUSY];
    src[SRC_ERRORS] = (float)(rd_val[R_CRC] + rd_val[R_PHY]);
    mem_s = fm_powf(120.0f, (float)range_param / 100.0f);   /* 1 .. 120 s */
    for (i = 0; i < SRC_AIR; i++) {
        air_raw[i] = (int32_t)src[i];
        if (i == SRC_SIGNAL && !rd_has[R_BUSIEST])
            continue;                    /* (no router heard yet) */
        range_add(i, src[i], (float)dt / 1000.0f, mem_s);
        synth_air[i] = air_norm[i];
    }
    send_frame(now);
}

/* the window to the computer, as the probe's WIFI frames (tools/aerial_log.py reads both): F0 7D 45 54 01, mode 1,
 * channel + 1 (2 x 7), marker (2 x 7), dt ms (2 x 7), time ms (4 x 7), 12 readings each a flags byte and 5 x 7 bits, F7 */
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
    uint8_t b[16 + R_N * 6u + 2u], *p = b;
    uint32_t i;
    *p++ = 0xF0, *p++ = 0x7D, *p++ = 0x45, *p++ = 0x54, *p++ = 0x01;
    *p++ = 1;
    p = put7(p, air_ch + 1u, 2);
    p = put7(p, air_marker, 2);
    p = put7(p, win_dt, 2);
    p = put7(p, now, 4);
    *p++ = (uint8_t)R_N;
    for (i = 0; i < R_N; i++) {
        *p++ = (uint8_t)rd_has[i];
        p = put7(p, (uint32_t)rd_val[i], 5);
    }
    *p++ = 0xF7;
    if (plat_sysex_room() < (uint32_t)(p - b) + 8u || plat_sysex_send(b, (uint32_t)(p - b)) != 0) {
        if (sx_sent)
            sx_dropped++;
        return;
    }
    sx_sent++;
}
int app_sysex(const uint8_t *p, uint32_t n)
{
    (void)p, (void)n;
    return 0;
}
