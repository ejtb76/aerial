/* SPDX-License-Identifier: GPL-3.0-only */
/* AERIAL (see app.h): the pages, the controls, the patch kept, the clock, and the air (air.c) handed to the sound
 * (synth/).
 *
 *   SELECT          the page: AERIAL (the landing page, a landscape of the sound), MOD MATRIX, STEP, VOICE, FILTER,
 *                   ENVELOPE, DELAY, REVERB, AIR
 *   K1-K4           the page's top row; SEL held + K1-K4 its second row
 *   ALGORITHM       MOD MATRIX: the slot (1-8)
 *   PRESETS         the scale, on any page
 *   ARP             throw the dice: on AERIAL and MOD MATRIX everything (every slot: source, destination, amount, smoothing, slot 1
 *                   always to PITCH; and every page's values), on another page its values within musical bounds; SEL
 *                   held + ARP: the last throw undone
 *   keys            the root: the scale's tonic and its lowest note (in STEP mode a key also starts the envelope)
 *   OCT- / OCT+     the keys an octave down / up
 *   PLAY            the voice on / off (a fade); after a MIDI clock's Stop (the voice off), PLAY runs ours again
 *   SAVE            keep the patch (it loads at power-on); SAVE held + a key: the patch kept as that key's preset (27)
 *   SEL + a key     load that key's preset: the sound, the matrix and the scale (the root, the tempo and the channel
 *                   stay as they are); SEL held + ARP takes it back
 *   REC             a marker in the computer's log (tools/aerial_log.py)
 *   EDIT            the connections page, and back: Bluetooth MIDI devices (SELECT the cursor, SAVE connects or lets
 *                   go), the USB port's role (SAVE: DEVICE or HOST), the MIDI channel the notes are heard on (K1)
 *   MIDI in         a note sets the root (USB, TRS, Bluetooth); clock, Start, Continue and Stop are followed
 *
 * Under every page the air moves: the five readings and the synth's two own sources as bars, 0..1 as the matrix takes
 * them. Part of the unity build, after the platform. */
#include "fastmath.h"
#include "synth.h"
#include "gk_clock.h"

static patch_t patch;
#include "air.c"

/* ------------------------------------------------------------ the patch kept --- */
#define KEEP_MAGIC 0x45544831u           /* "ETH1" */
#define KEEP_VERSION 6u                 /* (6: ORDER; a version 5 patch, and version 5 presets, are read and ORDER set to
                                         * AIR; older ones are not loaded) */
typedef struct {
    uint32_t magic;
    uint16_t version;
    int8_t octave;
    uint8_t root_key;
    patch_t pt;
} keep_t;
static keep_t keep;                      /* (the save's buffer) */
static int8_t octave;                    /* -2 .. +2 */
static uint8_t root_key = 4;             /* the key the root came from (lit): A (A2) */
static uint8_t dirty;                    /* changed since SAVE: SAVE is lit */
static volatile uint8_t midi_ch;         /* the notes heard: 0 every channel, 1..16 that one (kept with SAVE) */
enum { VIEW_TERRAIN, VIEW_RIDGES, VIEW_RINGS, VIEW_MOSAIC, VIEW_N };   /* the landing page's views */
static const char *const VIEW_NAME[VIEW_N] = {"TERRAIN", "RIDGES", "RINGS", "MOSAIC"};
static uint8_t home_view;                /* (kept with SAVE, beside the channel)  */
enum { PAL_N = 6 };                      /* the landing page's palettes */
static const char *const PAL_NAME[PAL_N] = {"AERIAL", "EMBER", "AURORA", "DUSK", "ICE", "MOSS"};
static uint8_t home_pal;                 /* (kept with SAVE too) */
static uint8_t boot_wait = 1;            /* the start: silent until the air is heard (boot_poll) */
static uint8_t boot_dice;                /* no patch kept: the start throws one (boot_poll) */
static uint32_t boot_heard;              /* when the air was first heard (0: not yet) */
/* the settings beside the patch: the MIDI channel the notes are heard on */
#define SETTINGS_MAGIC 0x45545331u       /* "ETS1" */
typedef struct {
    uint32_t magic;
    uint8_t midi_ch;
    uint8_t view;                        /* the landing page's view (0 in a record from before the views: TERRAIN) */
    uint8_t pal;                         /* .. its palette (0 in a record from before them: AERIAL) */
    uint8_t rsv[1];
} settings_t;

/* the presets: one a key (27), in two store objects (one holds 3840 bytes at most): keys 0..13, 14..26 */
#define PRESET_N NKEYS
#define PRESET_HALF 14u
#define PRESETS_MAGIC 0x45545031u        /* "ETP1" */
typedef struct {
    uint32_t magic;
    uint16_t version;                    /* KEEP_VERSION: the patch's format */
    uint16_t used;                       /* bit i: preset first + i holds one */
    patch_t p[PRESET_HALF];
} presets_t;
static presets_t presets[2];
static int8_t preset_last = -1;          /* the preset loaded or saved last (its key lit bright) */
static int preset_used(uint32_t k) { return presets[k / PRESET_HALF].used >> (k % PRESET_HALF) & 1u; }

static void patch_check(patch_t *pt)     /* every value in its range */
{
    uint32_t i;
    for (i = 0; i < P_N; i++)
        pt->p[i] = (int16_t)clamp(pt->p[i], P_INFO[i].lo, P_INFO[i].hi);
    for (i = 0; i < NSLOT; i++) {
        pt->slot[i][SL_SRC] = (int16_t)clamp(pt->slot[i][SL_SRC], 0, SRC_N);
        pt->slot[i][SL_DST] = (int16_t)clamp(pt->slot[i][SL_DST], 0, D_N - 1);
        pt->slot[i][SL_AMT] = (int16_t)clamp(pt->slot[i][SL_AMT], -100, 100);
        pt->slot[i][SL_SMOOTH] = (int16_t)clamp(pt->slot[i][SL_SMOOTH], 0, 100);
    }
}
static float root_of(uint32_t key) { return 41.0f + (float)key + 12.0f * (float)octave; }   /* key 0 (F3) is F2: the
                                                                       * notes go up from the root */

/* version 5's layout (before ORDER), read and turned into this one's: its parameters, ORDER at AIR, its slots */
typedef struct {
    int16_t p[P_N_V5];
    int16_t slot[NSLOT][SL_N];
} patch_v5_t;
typedef struct {
    uint32_t magic;
    uint16_t version;
    int8_t octave;
    uint8_t root_key;
    patch_v5_t pt;
} keep_v5_t;
typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t used;
    patch_v5_t p[PRESET_HALF];
} presets_v5_t;
static void patch_from_v5(patch_t *d, const patch_v5_t *o)
{
    uint32_t i, k;
    for (i = 0; i < P_N_V5; i++)
        d->p[i] = o->p[i];
    d->p[P_ORDER] = 0;
    for (i = 0; i < NSLOT; i++)
        for (k = 0; k < SL_N; k++)
            d->slot[i][k] = o->slot[i][k];
}
static union {                           /* (a load's buffer: this version's layout or version 5's) */
    keep_t k;
    keep_v5_t k5;
    presets_t ps;
    presets_v5_t ps5;
} ld;

void app_init(void)
{
    int n;
    boot_wait = 1;                       /* (set here, not only by the loader: the simulator's reboot keeps statics) */
    boot_dice = 0;
    boot_heard = 0;
    synth_defaults(&patch);
    n = plat_store_load(OBJ_PATCH, &ld, sizeof ld);
    if (n == (int)sizeof ld.k && ld.k.magic == KEEP_MAGIC && ld.k.version == KEEP_VERSION) {
        patch = ld.k.pt;
        octave = (int8_t)clamp(ld.k.octave, -2, 2);
        root_key = (uint8_t)(ld.k.root_key < NKEYS ? ld.k.root_key : 4u);
    } else if (n == (int)sizeof ld.k5 && ld.k5.magic == KEEP_MAGIC && ld.k5.version == 5u) {
        patch_from_v5(&patch, &ld.k5.pt);
        octave = (int8_t)clamp(ld.k5.octave, -2, 2);
        root_key = (uint8_t)(ld.k5.root_key < NKEYS ? ld.k5.root_key : 4u);
    } else {
        boot_dice = 1;                   /* no patch kept: a throw at the start, once the air is heard */
#ifdef PLAT_HOST
        boot_dice = getenv("AERIAL_BOOT_DICE") != 0;   /* (the simulator's scripts start from the default patch) */
#endif
    }
    patch_check(&patch);
    for (uint32_t h = 0; h < 2u; h++) {  /* the presets (version 5's turned into this one's; another format's, none: empty) */
        presets[h].magic = PRESETS_MAGIC;
        presets[h].version = KEEP_VERSION;
        presets[h].used = 0;
        n = plat_store_load(h ? OBJ_PRESETS_B : OBJ_PRESETS_A, &ld, sizeof ld);
        if (n == (int)sizeof ld.ps && ld.ps.magic == PRESETS_MAGIC && ld.ps.version == KEEP_VERSION) {
            presets[h] = ld.ps;
        } else if (n == (int)sizeof ld.ps5 && ld.ps5.magic == PRESETS_MAGIC && ld.ps5.version == 5u) {
            presets[h].used = ld.ps5.used;
            for (uint32_t i = 0; i < PRESET_HALF; i++)
                patch_from_v5(&presets[h].p[i], &ld.ps5.p[i]);
        }
        for (uint32_t i = 0; i < PRESET_HALF; i++)
            patch_check(&presets[h].p[i]);
    }
    {                                    /* the MIDI channel */
        settings_t st;
        if (plat_store_load(OBJ_SETTINGS, &st, sizeof st) == (int)sizeof st && st.magic == SETTINGS_MAGIC)
        {
            midi_ch = (uint8_t)(st.midi_ch > 16u ? 0u : st.midi_ch);
            home_view = (uint8_t)(st.view < VIEW_N ? st.view : 0u);
            home_pal = (uint8_t)(st.pal < PAL_N ? st.pal : 0u);
        }
    }
    synth_init();
    synth_on = 0;                        /* (silent until the air is heard: app_frame's boot_wait) */
    synth_root = root_of(root_key);
    synth_patch = &patch;
}

/* ------------------------------------------------------------- the clock --- */
/* The steps run on 24 pulses a quarter note, each on its own sample (app_render renders up to it, takes it, renders
 * on), at the time it is heard: a block is heard HEARD_TICKS after it is rendered. A step on every DIV's pulses.
 *   Ours: counted in frames at TEMPO.
 *   From outside (MIDI clock over USB, the TRS jack or Bluetooth): the tick reads each pulse with the time it came in
 *     (plat_midi_in_t24: Bluetooth's at its sender's time) and gk_clock.c's delay-locked loop (GABBERKIX's, Amenity's
 *     and FMLarynx's) turns those times into a smooth time line; the pulses are taken on that line, so USB's frames, a
 *     DAW's buffers and Bluetooth's bunching do not reach the steps. A Start: the voice on (however it was stopped),
 *     the first pulse after it a step (the bar's first); Continue the same, going on where it was; Stop: the voice off,
 *     the steps wait until a Start, or PLAY (ours again). Half a second without pulses and no Stop: ours runs on.
 * While ours runs, its pulses go out to USB and Bluetooth, each at the time it is heard (out_at, sent by the tick), so
 * another FM-1 or a DAW follows the sound: PLAY on sends Start (and our bar starts again with it), PLAY off Stop. What
 * comes in goes on to the other outputs at once (THRU), never back where it came from; incoming pulses are held back
 * while ours go out (no double clock). As GABBERKIX's, FMLarynx's and Amenity's. */
#define HEARD_TICKS ((uint32_t)((uint64_t)APP_BLOCK * PLAT_TICKS_PER_US * 1000000u / 44100u))
#define TICKS_PER_FRAME ((float)GK_TICK_HZ / 44100.0f)
#define INT_PULSE 26460000u                     /* ours: a pulse is 44100 x 60 x 10 (frames x BPM x 10 x 24) */
enum { LOCK_FAR = 6, MAX_PULSES = 48 };         /* (MAX_PULSES: a block takes at most these) */
static volatile uint8_t clock_ext;              /* tick: an outside clock is followed (gk_clock) */
static volatile uint16_t clock_bpm_x10;         /* tick: its tempo as the loop found it (BPM x 10) */
static volatile uint8_t ext_paused;             /* an outside Stop: the steps wait */
static volatile uint8_t resume_req;             /* main loop: PLAY turned on, ours again after a Stop */
static uint32_t pulse_n;                        /* audio interrupt: pulses since the last step */
static uint32_t int_acc;                        /* ours: frames x BPM x 10 x 24 into the pulse */
static uint32_t ext_k;                          /* outside: the next pulse to take, counted from the Start's first */
static uint8_t seen_start, was_state;
static volatile uint32_t pulses;                /* pulses taken (the host's checks) */
#define MIDI_TO (TO_USB | TO_BLE)               /* out: USB (or the device it hosts) and Bluetooth */
enum { RQ_NONE, RQ_START, RQ_STOP, RQ_BAR };   /* (RQ_BAR: our bar from its start, nothing sent: the boot's) */
static volatile uint8_t play_req;               /* main loop asks the audio interrupt: PLAY's Start or Stop */
static volatile uint8_t clock_sending;          /* ours runs, and goes out */
/* what the audio interrupt sends goes with the time it is heard: the tick sends each then */
enum { OUTQ = 64 };
static struct { uint32_t at, pkt; } outq[OUTQ];
static volatile uint32_t outq_w, outq_r;
static volatile uint32_t clocks_out;            /* pulses sent (the host's checks) */
static void out_at(uint32_t pkt, uint32_t at)   /* audio interrupt */
{
    uint32_t w = outq_w;
    if (w - outq_r >= OUTQ)
        return;
    outq[w % OUTQ].at = at;
    outq[w % OUTQ].pkt = pkt;
    __asm__ volatile("" ::: "memory");
    outq_w = w + 1u;
}
static void clock_out(uint32_t status, uint32_t at)   /* a realtime byte (CIN F) */
{
    out_at(0x0Fu | status << 8, at);
    if (status == 0xF8u)
        clocks_out++;
}

unsigned gk_tempo_x10(void) { return (unsigned)patch.p[P_TEMPO] * 10u; }

static uint32_t now24(void)
{
#ifdef PLAT_HOST
    return plat_ms() * 24000u;                  /* (the simulator's plat_ticks24 is real time) */
#else
    return plat_ticks24();
#endif
}

/* DIV in order of speed (DIV's own list keeps its order: patches saved before stay as they were), so the matrix's DIV
 * moves it a place at a time: 1/1, 1/2, 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32 */
static const uint8_t DIV_BY_SPEED[8] = {0, 1, 2, 3, 6, 4, 7, 5};
static const uint8_t DIV_SPEED[8] = {0, 1, 2, 3, 5, 7, 4, 6};   /* (a DIV's place in that order) */
static volatile uint8_t div_now;                /* the division the steps run at now, DIV moved by the matrix */
static void on_pulse(void)                      /* audio interrupt: a pulse; a step every DIV (the matrix's moved).
                                                 * pulse_n counts from the bar's start (every DIV divides 288):
                                                 * a new division takes up its own grid, in time */
{
    int32_t r = (int32_t)DIV_SPEED[patch.p[P_DIV] % 8] + (int32_t)(synth_mod[D_DIV] * 4.0f + (synth_mod[D_DIV] < 0.0f ? -0.5f : 0.5f));
    uint32_t d = DIV_BY_SPEED[clamp(r, 0, 7)], per = DIV_PULSES[d];
    div_now = (uint8_t)d;
    pulses++;
    synth_pulse();                              /* (the crackle's grid) */
    if (pulse_n % per == 0u)
        synth_step();
    pulse_n++;
    if (pulse_n >= 96u * 3u)                    /* (a common multiple of every DIV: the count stays small) */
        pulse_n = 0;
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t done = 0, fired = 0, now = now24() + HEARD_TICKS;   /* when this block's first frame is heard */
    float gain = (float)master_q12 / 4096.0f;
    struct gk_follow f;
    int follow, int_run;
    gk_follow_read(&f);
    follow = f.state == CLOCK_ARMED || f.state == CLOCK_RUNNING;
    if (f.state != CLOCK_OFF && f.start != seen_start) {   /* a Start or Continue from outside: the voice on */
        seen_start = f.start;
        ext_k = 0;
        ext_paused = 0;
        synth_on = 1;                    /* (as PLAY: stopped by PLAY or by a Stop, a Start plays again) */
        if (!f.resume)                   /* Start: a step at the first pulse */
            pulse_n = 0;
    }
    if (f.state == CLOCK_STOPPED && was_state != CLOCK_STOPPED) {   /* a Stop from outside: the steps wait, the voice off */
        ext_paused = 1;
        synth_on = 0;
    }
    was_state = f.state;
    if (resume_req) {
        resume_req = 0;
        ext_paused = 0;
    }
    int_run = !follow && !ext_paused;
    {
        uint8_t req = play_req;          /* PLAY: on ours, Start (the bar from its start) or Stop out */
        if (req) {
            play_req = RQ_NONE;
            if (int_run && req == RQ_START) {
                pulse_n = 0;
                int_acc = INT_PULSE;     /* (Start, and its first pulse at once: a step) */
                clock_out(0xFAu, now);
            } else if (int_run && req == RQ_STOP) {
                clock_out(0xFCu, now);
            } else if (int_run && req == RQ_BAR) {
                pulse_n = 0;
                int_acc = INT_PULSE;
            }
        }
    }
    clock_sending = (uint8_t)int_run;
    if (f.state == CLOCK_RUNNING && f.per > 0.0f)   /* the tempo the steps run at: the delay's time follows it */
        synth_bpm = 6.0e8f / f.per / 10.0f;
    else
        synth_bpm = (float)patch.p[P_TEMPO];
    while (done < n) {                   /* render up to each pulse, take it, render on */
        uint32_t at = n;
        if (int_run) {
            uint32_t inc = (uint32_t)patch.p[P_TEMPO] * 10u * 24u;
            uint32_t st = int_acc >= INT_PULSE ? 0u : (INT_PULSE - int_acc + inc - 1u) / inc;
            if (done + st < n)
                at = done + st;
            int_acc += (at - done) * inc;
        } else if (f.state == CLOCK_RUNNING && !ext_paused && fired < MAX_PULSES) {
            /* pulse ext_k on the loop's line: f.pulse at t0 + t0_frac, then f.per apart */
            float d = (float)(int32_t)(f.t0 - now) + f.t0_frac + (float)(int32_t)(ext_k - f.pulse) * f.per;
            if (d < -(float)LOCK_FAR * f.per) {   /* far behind: skip to the line, the pulses passing silently */
                uint32_t k = f.pulse + (uint32_t)(int32_t)(((float)(int32_t)(now - f.t0) - f.t0_frac) * f.inv_per);
                while ((int32_t)(k - ext_k) > 0) {
                    ext_k++;
                    pulse_n = (pulse_n + 1u) % (96u * 3u);
                }
                continue;
            }
            d *= 1.0f / TICKS_PER_FRAME;  /* in frames from the block's start */
            if (d < (float)n)
                at = d <= (float)done ? done : (uint32_t)(d + 0.5f);
            if (at > n)
                at = n;
        }
        if (at > done) {
            synth_render(lr + 2u * done, at - done, gain);
            done = at;
        }
        if (at < n) {                    /* a pulse here */
            if (int_run) {
                int_acc -= INT_PULSE;
                clock_out(0xF8u, now + (uint32_t)((float)at * TICKS_PER_FRAME));   /* (out when it is heard) */
            } else
                ext_k++;
            on_pulse();
            fired++;
        }
    }
}
void app_panic(void) { synth_on = 0; }

/* The tick (1 kHz, the timer interrupt): MIDI in, stamped (read here, not in the main loop, so the screen never holds
 * it up): the clock's messages to the loop, a note on to the root. */
#define STAMP_OFF ((int32_t)(120 * 24000))       /* 120 ms, in ticks: a Bluetooth stamp further off is wrong, not late */
void app_tick(void)
{
    uint32_t pkt, now;
    unsigned bpm;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu, cin = pkt & 0xFu;
        uint32_t from = plat_midi_in_from();
        (void)port;
        if (cin >= 2u && (cin < 4u || cin > 7u) && !(st == 0xF8u && clock_sending))
            plat_midi_send(pkt & ~0xF0u, MIDI_TO & ~from);   /* THRU (not SysEx; cable 0: the jack's come in as 1) */
        if (st == 0xF8u || st == 0xFAu || st == 0xFBu || st == 0xFCu) {
#ifdef PLAT_HOST
            uint32_t stamp = now24();
#else
            uint32_t stamp = plat_midi_in_t24();
#endif
            uint32_t read = now24();
            int32_t age = (int32_t)(read - stamp);
            if (age > STAMP_OFF || age < -STAMP_OFF)   /* (FMLarynx's lesson: such a stamp is taken as read) */
                stamp = read;
            gk_midi_realtime(st, from, stamp);
        } else if ((st & 0xF0u) == 0x90u && d2 && (!midi_ch || (st & 0x0Fu) == midi_ch - 1u)) {
            synth_root = (float)d1;
            if (patch.p[P_EMODE] == 1)
                synth_trigger();
        }
    }
    now = now24();                       /* (after the reads: their stamps may be later than the tick's start) */
    clock_ext = (uint8_t)gk_clock(&bpm, now);
    clock_bpm_x10 = (uint16_t)(bpm > 65535u ? 65535u : bpm);
    while (outq_r != outq_w) {           /* what the audio interrupt sent, when it is heard */
        uint32_t r = outq_r;
        if ((int32_t)(now - outq[r % OUTQ].at) < 0)
            break;
        plat_midi_send(outq[r % OUTQ].pkt, MIDI_TO);
        outq_r = r + 1u;
    }
}

/* -------------------------------------------------------------------- pages --- */
enum { PG_HOME, PG_MOD, PG_STEP, PG_VOICE, PG_FILTER, PG_ENV, PG_DELAY, PG_REVERB, PG_AIR, PG_N };
static const char *const PAGE_NAME[PG_N] = {"AERIAL", "MOD MATRIX", "STEP", "VOICE", "FILTER", "ENVELOPE", "DELAY",
                                            "REVERB", "AIR"};
#define NONE -1
static const int8_t PAGE_P[PG_N][8] = {   /* top row K1-K4, then SEL + K1-K4 */
    {NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE},
    {NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE},
    {P_DIV, P_DENSITY, P_ORDER, P_SPAN, P_BURST, P_GAP, P_SLIDE, P_TEMPO},   /* (SCALE: PRESETS, on any page) */
    {P_OSC, P_WAVE, P_DETUNE, P_INTERVAL, P_SUB, P_NOISE, P_CRUSH, P_VOLUME},
    {P_CUTOFF, P_RESO, P_FTYPE, P_DRIVE, P_ENVCUT, NONE, NONE, NONE},
    {P_EMODE, P_ATTACK, P_DECAY, P_FLOOR, NONE, NONE, NONE, NONE},
    {P_DTIME, P_DFB, P_DTHROW, P_DSEND, P_DLEVEL, NONE, NONE, NONE},
    {P_RSIZE, P_RDAMP, P_RTHROW, P_RSEND, P_RLEVEL, NONE, NONE, NONE},
    {P_CHANNEL, P_LFORATE, P_RANGE, NONE, P_CRACKLE, P_CRKDECAY, P_CRKSYNC, NONE},
};
static int8_t dst_of(int32_t p)          /* the destination that moves parameter p (-1: none) */
{
    switch (p) {
    case P_DENSITY: return D_DENSITY;
    case P_BURST: return D_BURST;
    case P_CRACKLE: return D_CRACKLE;
    case P_CRUSH: return D_CRUSH;
    case P_WAVE: return D_WAVE;
    case P_DETUNE: return D_DETUNE;
    case P_NOISE: return D_NOISE;
    case P_VOLUME: return D_VOLUME;
    case P_CUTOFF: return D_CUTOFF;
    case P_RESO: return D_RESO;
    case P_DRIVE: return D_DRIVE;
    case P_ATTACK: return D_ATTACK;
    case P_DECAY: return D_DECAY;
    case P_GAP: return D_GAP;
    case P_DFB: return D_DFB;
    case P_DTHROW: return D_DTHROW;
    case P_RTHROW: return D_RTHROW;
    case P_RSIZE: return D_RSIZE;
    case P_RDAMP: return D_RDAMP;
    default: return -1;
    }
}

static struct {
    uint8_t page, slot;
    char msg[2][24];
    uint32_t msg_until;
    uint32_t btn;
    uint32_t drawn;
    uint8_t full;                        /* everything again at the next draw */
    uint8_t save_down, save_used;        /* SAVE held; a key took it (a preset), so its release saves nothing */
    uint8_t link, link_row;              /* the connections page is up; its cursor */
    uint32_t link_sig, link_ms;          /* what it showed, and when (drawn again on a change) */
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
static void note_text(int32_t note, char *b)
{
    static const char *const N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    char o[12];
    b[0] = 0;
    if (note < 0)
        note = 0;
    text_cat(b, N[note % 12]);
    int_text(note / 12 - 1, o);
    text_cat(b, o);
}
static void param_text(int32_t p, char *t)   /* a parameter's value as the page shows it */
{
    const pinfo_t *in = &P_INFO[p];
    int32_t v = patch.p[p];
    char n[12];
    t[0] = 0;
    if (in->names) {
        text_cat(t, in->names[v - in->lo]);
        if (p == P_DIV && div_now != v) {   /* the matrix moves it: what plays now too */
            text_cat(t, ">");
            text_cat(t, in->names[div_now]);
        }
        return;
    }
    switch (p) {
    case P_CUTOFF:
        int_text((int32_t)(20.0f * fm_exp2f((float)v / 127.0f * 9.8f)), n);
        text_cat(t, n);
        return;
    case P_ATTACK:
        int_text((int32_t)(2.0f * fm_powf(2500.0f, (float)v / 100.0f)), n);
        text_cat(t, n);
        text_cat(t, "MS");
        return;
    case P_DECAY:
        int_text((int32_t)(10.0f * fm_powf(1000.0f, (float)v / 100.0f)), n);
        text_cat(t, n);
        text_cat(t, "MS");
        return;
    case P_SLIDE:
        int_text(v, n);
        text_cat(t, n);
        text_cat(t, "%");
        return;
    case P_LFORATE: {
        int32_t mhz = (int32_t)(10.0f * fm_powf(1000.0f, (float)v / 100.0f));
        int_text(mhz / 1000, n);
        text_cat(t, n);
        text_cat(t, ".");
        n[0] = (char)('0' + (mhz / 100) % 10), n[1] = (char)('0' + (mhz / 10) % 10), n[2] = 0;
        text_cat(t, n);
        text_cat(t, "HZ");
        return;
    }
    case P_RANGE:
        int_text((int32_t)(fm_powf(120.0f, (float)v / 100.0f) + 0.5f), n);
        text_cat(t, n);
        text_cat(t, "S");
        return;
    case P_CHANNEL:
        int_text(v, n);
        text_cat(t, "CH ");
        text_cat(t, n);
        return;
    case P_CRKDECAY:
        int_text((int32_t)(5.0f * fm_powf(40.0f, (float)v / 100.0f)), n);
        text_cat(t, n);
        text_cat(t, "MS");
        return;
    case P_SPAN:
        int_text(v, n);
        text_cat(t, n);
        text_cat(t, " OCT");
        return;
    case P_TEMPO:
        int_text(v, n);
        text_cat(t, n);
        text_cat(t, " BPM");
        return;
    default:
        int_text(v, n);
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
    ui.msg_until = plat_ms() + 1200u;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        text_cat(t, " ");
        text_cat(t, ui.msg[1]);
        ann_say(t, 0, ANN_NOW);
    }
}

/* ------------------------------------------------------------------- input --- */
static void turn_param(int32_t p, int32_t e)
{
    const pinfo_t *in = &P_INFO[p];
    int32_t span = in->hi - in->lo, step = (in->names || span <= 20) ? 1 : e > 2 || e < -2 ? 3 : 1;
    int32_t v = clamp(patch.p[p] + e * step, in->lo, in->hi);
    char t[24];
    if (v == patch.p[p])
        return;
    patch.p[p] = (int16_t)v;
    dirty = 1;
    param_text(p, t);
    app_say(in->name, t);
}
static void turn_slot(uint32_t k, int32_t e)
{
    int16_t *s = patch.slot[ui.slot];
    char t[24], n[12];
    if (k == 0)
        s[SL_SRC] = (int16_t)clamp(s[SL_SRC] + (e > 0 ? 1 : -1), 0, SRC_N);
    else if (k == 1)
        s[SL_DST] = (int16_t)clamp(s[SL_DST] + (e > 0 ? 1 : -1), 0, D_N - 1);
    else if (k == 2)
        s[SL_AMT] = (int16_t)clamp(s[SL_AMT] + e, -100, 100);
    else
        s[SL_SMOOTH] = (int16_t)clamp(s[SL_SMOOTH] + e, 0, 100);
    dirty = 1;
    t[0] = 0;
    text_cat(t, SRC_NAME[s[SL_SRC]]);
    text_cat(t, ">");
    text_cat(t, DST_NAME[s[SL_DST]]);
    int_text(k == 3u ? s[SL_SMOOTH] : s[SL_AMT], n);
    app_say(t, k >= 2u ? n : "");
}

/* ---- the dice (ARP), as GABBERKIX's: a throw on the page shown, SEL + ARP takes the last one back */
static patch_t undo;
static int8_t undo_octave;
static uint8_t has_undo;
static uint32_t dice_s;
static uint32_t dice(uint32_t n)         /* 0 .. n-1 */
{
    if (!dice_s)
        dice_s = plat_ticks24() | 1u;
    dice_s ^= dice_s << 13;
    dice_s ^= dice_s >> 17;
    dice_s ^= dice_s << 5;
    return n ? dice_s % n : 0u;
}
static void dice_values(uint32_t page)   /* a page's values, each within its DICE bounds */
{
    uint32_t k;
    for (k = 0; k < 8u; k++)
        if (PAGE_P[page][k] != NONE)
            (void)synth_dice_param(&patch, PAGE_P[page][k], dice);
}
static void dice_page(uint32_t page)     /* MOD MATRIX: everything; another page: its own */
{
    uint32_t pg;
    undo = patch;
    undo_octave = octave;
    has_undo = 1;
    synth_dice_begin(dice);              /* (the throw's character: TONAL or RADIO) */
    if (page == PG_MOD || page == PG_HOME) {
        synth_dice_matrix(&patch, dice);
        octave = (int8_t)synth_dice_octave(41 + (int)root_key, dice);   /* (the keys' octave too: lower likelier) */
        home_view = (uint8_t)dice(VIEW_N);   /* (and the landing page's view and palette) */
        home_pal = (uint8_t)dice(PAL_N);
        synth_root = root_of(root_key);
        for (pg = 0; pg < PG_N; pg++)
            if (pg != PG_MOD && pg != PG_HOME)
                dice_values(pg);
    } else {
        dice_values(page);
    }
    patch_check(&patch);
    dirty = 1;
    app_say("RANDOM", page == PG_MOD || page == PG_HOME ? "ALL" : PAGE_NAME[page]);
}

/* SAVE alone: the patch kept, loaded at power-on (the flash's erase holds the sound a moment: only when asked) */
static void save_patch(void)
{
    keep.magic = KEEP_MAGIC;
    keep.version = KEEP_VERSION;
    keep.octave = octave;
    keep.root_key = root_key;
    keep.pt = patch;
    if (plat_store_save(OBJ_PATCH, &keep, sizeof keep) == 0) {
        settings_t st = {SETTINGS_MAGIC, midi_ch, home_view, home_pal, {0}};
        (void)plat_store_save(OBJ_SETTINGS, &st, sizeof st);   /* (the MIDI channel, with it) */
        dirty = 0;
        app_say("SAVED", "");
    } else {
        app_say("SAVE", "FAILED");
    }
}

/* a key with SAVE held: the patch kept as its preset; with SEL held: its preset loaded. A preset is the sound, the
 * matrix and the scale (or chord); loading keeps the root (not in the patch: the key played last), the tempo and the
 * Wi-Fi channel, so the sound and the chord change while the music stays on its root and in time */
static void preset_key(uint32_t k, int save)
{
    presets_t *h = &presets[k / PRESET_HALF];
    uint32_t bit = 1u << (k % PRESET_HALF);
    char t[8];
    int_text((int32_t)k + 1, t);
    if (save) {
        ui.save_used = 1;
        h->p[k % PRESET_HALF] = patch;
        h->used |= (uint16_t)bit;
        if (plat_store_save(k < PRESET_HALF ? OBJ_PRESETS_A : OBJ_PRESETS_B, h, sizeof *h) == 0) {
            preset_last = (int8_t)k;
            app_say("SAVED PRESET", t);
        } else {
            app_say("SAVE", "FAILED");
        }
        return;
    }
    if (!(h->used & bit)) {
        app_say("PRESET", "EMPTY");
        return;
    }
    {
        int16_t tempo = patch.p[P_TEMPO], ch = patch.p[P_CHANNEL];
        undo = patch;                    /* (SEL + ARP takes it back) */
        undo_octave = octave;
        has_undo = 1;
        patch = h->p[k % PRESET_HALF];
        patch.p[P_TEMPO] = tempo;
        patch.p[P_CHANNEL] = ch;
        patch_check(&patch);
    }
    preset_last = (int8_t)k;
    dirty = 1;
    app_say("PRESET", t);
}

/* ---- the connections page (EDIT), as GABBERKIX's, FMLarynx's and Amenity's: the Bluetooth MIDI devices found (a
 * row each, SAVE connects to the one under the cursor, or lets the one connected go), the USB port's role (SAVE: DEVICE
 * for a computer, HOST for a MIDI device such as another FM-1), and the MIDI channel the notes are heard on (K1) */
static const char *upper(const char *s)  /* a device's name as the screen's fonts have it: capitals */
{
    static char b[32];
    uint32_t i;
    for (i = 0; i < sizeof b - 1u && s[i]; i++)
        b[i] = s[i] >= 'a' && s[i] <= 'z' ? (char)(s[i] - 32) : s[i];
    b[i] = 0;
    return b;
}
static int link_devrows(void) { return btdev_busy() || plat_ble_linked() ? 1 : btdev_count() ? btdev_count() : 1; }
static int link_usb_row(void) { return link_devrows(); }
static int link_ch_row(void) { return link_usb_row() + 1; }
static const char *link_action(void)
{
    if (ui.link_row >= link_ch_row())
        return "";
    if (ui.link_row >= link_usb_row())
        return plat_usb_host_state() == USBH_OFF ? "HOST" : "DEVICE";
    return btdev_busy() ? "LET GO" : plat_ble_linked() ? "" : btdev_count() ? "CONNECT" : "";
}
static void link_enter(void)             /* SAVE on the connections page: its row's action */
{
    if (ui.link_row >= link_ch_row())
        return;
    if (ui.link_row >= link_usb_row()) {
        plat_usb_host(plat_usb_host_state() == USBH_OFF);
        return;
    }
    if (btdev_busy() || (btdev_count() && !plat_ble_linked())) {
        int ev;
        if (!btdev_busy())
            btdev_choose(ui.link_row);
        ev = btdev_save();
        app_say(ev == BTDEV_CONNECTING ? "CONNECTING" : "BLUETOOTH",
                ev == BTDEV_CONNECTING ? upper(btdev_name()) : btdev_word(ev));
    }
}
static void ch_text(char *t)             /* the MIDI channel: "ALL", "10" */
{
    t[0] = 0;
    if (midi_ch)
        int_text(midi_ch, t);
    else
        text_cat(t, "ALL");
}
static void link_ch_turn(int32_t e)      /* K1 on the channel's row: ALL, 1 .. 16 (kept with SAVE) */
{
    char t[8];
    midi_ch = (uint8_t)clamp((int)midi_ch + (e > 0 ? 1 : -1), 0, 16);
    dirty = 1;
    ch_text(t);
    app_say("MIDI CHANNEL", t);
}
static void link_line(int32_t y, int row, const char *label, const char *text, uint16_t c)
{
    int on = ui.link_row == row;
    if (label)
        cv_text(6, y + 2, &FONT_XS, label, C_GRAY);
    if (on)
        cv_text(34, y + 2, &FONT_XS, ">", C_HI);
    cv_text(44, y + 2, &FONT_XS, text, on ? C_HI : c);
}
static void link_draw(void)              /* in the page's place, under the header */
{
    char t[40], name[24];
    int n = btdev_count(), u = plat_usb_host_state(), rows = link_devrows(), first, i;
    int32_t y = 16;
    cv_begin(240, 94, C_BLACK);
    if (plat_ble_connected())
        cv_text(234 - text_w(&FONT_XS, "COMPUTER: BT"), 2, &FONT_XS, "COMPUTER: BT", C_GRAY);
    first = ui.link_row < rows ? (int)ui.link_row : rows - 2;   /* two device rows at most, the cursor's seen */
    first = first > rows - 2 ? rows - 2 : first;
    first = first < 0 ? 0 : first;
    if (btdev_busy()) {
        t[0] = 0;
        text_cat(t, upper(btdev_name()));
        text_cat(t, btdev_ready() ? "  CONNECTED" : "  CONNECTING");
        t[26] = 0;
        link_line(y, 0, "BT", t, btdev_ready() ? C_HI : C_GRAY);
        y += 14;
    } else if (plat_ble_linked()) {      /* the other side connected to us (its name is not known here) */
        link_line(y, 0, "BT", "CONNECTED", C_HI);
        y += 14;
    } else if (!n) {
        link_line(y, 0, "BT", "LOOKING...", C_GRAY);
        y += 14;
    } else
        for (i = first; i < first + 2 && i < n; i++, y += 14)
            if (btdev_found(i, name, 0))
                link_line(y, i, i == first ? "BT" : 0, upper(name), C_GRAY);
    if (u == USBH_OFF)
        link_line(y, rows, "USB", "DEVICE", C_GRAY);
    else if (u == USBH_CONNECTED) {
        const char *dev = upper(plat_usb_host_name());
        t[0] = 0;
        text_cat(t, "HOST TO ");
        text_cat(t, dev[0] ? dev : "A DEVICE");
        t[24] = 0;
        link_line(y, rows, "USB", t, C_HI);
    } else
        link_line(y, rows, "USB", "HOST - LOOKING", C_GRAY);
    y += 14;
    t[0] = 0;
    text_cat(t, "CHANNEL ");
    ch_text(t + 8);
    link_line(y, rows + 1, "MIDI", t, midi_ch ? C_HI : C_GRAY);
    if (ui.link_row == link_ch_row())
        cv_text(6, 78, &FONT_XS, "K1=CHANNEL", C_AMB);
    else if (link_action()[0]) {         /* what SAVE does on the row: "SAVE=CONNECT" */
        t[0] = 0;
        text_cat(t, "SAVE=");
        text_cat(t, link_action());
        cv_text(6, 78, &FONT_XS, t, C_AMB);
    }
    cv_text(234 - text_w(&FONT_XS, "EDIT=BACK"), 78, &FONT_XS, "EDIT=BACK", C_DIM);
    cv_blit(0, 26);
}
static void link_poll(void)              /* every frame: the scan while the page is up, what happened */
{
    int ev;
    btdev_page(ui.link);
    while ((ev = btdev_event()) != BTDEV_NONE)
        app_say("BLUETOOTH", btdev_word(ev));
    switch (plat_usb_host_msg()) {
    case USBH_MSG_ON: app_say("USB", "HOST"); break;
    case USBH_MSG_OFF: app_say("USB", "DEVICE"); break;
    case USBH_MSG_MIDI:
        app_say("USB HOST TO", plat_usb_host_name()[0] ? upper(plat_usb_host_name()) : "A DEVICE");
        break;
    case USBH_MSG_NOMIDI: app_say("USB", "NOT A MIDI DEVICE"); break;
    case USBH_MSG_LOW: app_say("USB", "NEEDS POWER"); break;
    case USBH_MSG_LOST: app_say("USB", "DEVICE LOST"); break;
    default: break;
    }
    if (ui.link_row > link_ch_row())
        ui.link_row = (uint8_t)link_ch_row();
}

static void input(void)
{
    uint32_t btn = plat_buttons(), down = btn & ~ui.btn, keys = plat_keys(), k;
    static uint32_t keys_was;
    int sel = (btn >> B_SEL) & 1u;
    int32_t e;
    if ((e = plat_enc(EN_SELECT)) != 0 && ui.link) {   /* the connections page: its cursor */
        int r = (int)ui.link_row + (e > 0 ? 1 : -1), last = link_ch_row();
        ui.link_row = (uint8_t)(r < 0 ? 0 : r > last ? last : r);
        if (ui.link_row < link_usb_row() && !btdev_busy() && btdev_count())
            btdev_choose(ui.link_row);
    } else if (e != 0) {
        ui.page = (uint8_t)((ui.page + (e > 0 ? 1 : PG_N - 1)) % PG_N);
        ui.full = 1;
        app_say(PAGE_NAME[ui.page], "");
    }
    if (down >> B_EDIT & 1u) {           /* EDIT: the connections page, and back */
        ui.link = (uint8_t)!ui.link;
        ui.full = 1;
        app_say(ui.link ? "CONNECTIONS" : PAGE_NAME[ui.page], "");
    }
    if ((e = plat_enc(EN_PRESET)) != 0)  /* PRESETS, on any page: the scale */
        turn_param(P_SCALE, e > 0 ? 1 : -1);
    if ((e = plat_enc(EN_ALGO)) != 0 && ui.page == PG_HOME && !ui.link) {   /* the landing page: its view; with SEL
                                                                               * held, its palette */
        if (sel) {
            home_pal = (uint8_t)((home_pal + (e > 0 ? 1u : PAL_N - 1u)) % PAL_N);
            app_say("PALETTE", PAL_NAME[home_pal]);
        } else {
            home_view = (uint8_t)((home_view + (e > 0 ? 1u : VIEW_N - 1u)) % VIEW_N);
            app_say("VIEW", VIEW_NAME[home_view]);
        }
        dirty = 1;
    } else if (e != 0 && ui.page == PG_MOD) {
        char t[4];
        ui.slot = (uint8_t)((ui.slot + (e > 0 ? 1u : NSLOT - 1u)) % NSLOT);
        t[0] = (char)('1' + ui.slot), t[1] = 0;
        app_say("SLOT", t);
    }
    for (k = 0; k < 4u; k++) {
        if ((e = plat_enc((int)(EN_K1 + k))) == 0)
            continue;
        if (ui.link) {                   /* the connections page: K1 the channel on its row */
            if (k == 0u && ui.link_row == link_ch_row())
                link_ch_turn(e);
        } else if (ui.page == PG_MOD)
            turn_slot(k, e);
        else if (PAGE_P[ui.page][k + (sel ? 4u : 0u)] != NONE)
            turn_param(PAGE_P[ui.page][k + (sel ? 4u : 0u)], e);
    }
    for (k = 0; k < NKEYS; k++)          /* a key: the root; with SAVE held, a preset kept there; with SEL, loaded */
        if ((keys >> k & 1u) && !(keys_was >> k & 1u)) {
            char t[8];
            if (ui.save_down || sel) {
                preset_key(k, ui.save_down);
                continue;
            }
            root_key = (uint8_t)k;
            synth_root = root_of(k);
            if (patch.p[P_EMODE] == 1)
                synth_trigger();
            dirty = 1;
            note_text((int32_t)synth_root, t);
            app_say("ROOT", t);
        }
    keys_was = keys;
    if ((down >> B_OCTDN & 1u) || (down >> B_OCTUP & 1u)) {
        char t[4];
        octave = (int8_t)clamp(octave + ((down >> B_OCTUP & 1u) ? 1 : -1), -2, 2);
        synth_root = root_of(root_key);
        dirty = 1;
        t[0] = octave < 0 ? '-' : '+', t[1] = (char)('0' + (octave < 0 ? -octave : octave)), t[2] = 0;
        app_say("OCTAVE", t);
    }
    if (down >> B_PLAY & 1u) {
        synth_on = (uint8_t)!synth_on;
        if (synth_on)
            resume_req = 1;             /* (after an outside Stop: ours again) */
        play_req = synth_on ? RQ_START : RQ_STOP;   /* (on ours: Start or Stop out) */
        app_say("DRONE", synth_on ? "ON" : "OFF");
    }
    if (down >> B_ARP & 1u) {
        if (sel) {
            if (has_undo) {
                patch = undo;
                octave = undo_octave;
                synth_root = root_of(root_key);
                has_undo = 0;
                dirty = 1;
                app_say("UNDO", "");
            }
        } else {
            dice_page(ui.page);
        }
    }
    if (down >> B_REC & 1u) {
        char t[8];
        air_marker++;
        int_text((int32_t)air_marker, t);
        app_say("MARKER", t);
    }
    if (down >> B_SAVE & 1u) {           /* SAVE: on release, unless a key took it (a preset) */
        ui.save_down = 1;
        ui.save_used = 0;
    }
    if (ui.save_down && !(btn >> B_SAVE & 1u)) {
        ui.save_down = 0;
        if (!ui.save_used) {
            if (ui.link)
                link_enter();            /* (the connections page: its row's action) */
            else
                save_patch();
        }
    }
    ui.btn = btn;
    {
        uint32_t lit = (synth_on ? 1u << B_PLAY : 0u) | (dirty ? 1u << B_SAVE : 0u) | (sel ? 1u << B_SEL : 0u);
        if (sel || ui.save_down) {       /* the presets: dim where one is kept, the last one bright */
            uint32_t dim = 0;
            for (k = 0; k < NKEYS; k++)
                if (preset_used(k))
                    dim |= 1u << k;
            plat_lights(lit, preset_last >= 0 ? 1u << preset_last : 0u, 0u, dim, 1);
        } else {
            plat_glow(1);
            plat_leds(lit, 1u << root_key);
        }
    }
}
void app_input_only(void) { input(); }

/* -------------------------------------------------------------------- draw --- */
static const uint16_t SRC_RGB[SRC_N] = {RGB(90, 200, 255), RGB(120, 255, 160), RGB(255, 120, 200), RGB(255, 200, 80),
                                      RGB(255, 90, 80), RGB(170, 150, 255), RGB(200, 200, 200), RGB(255, 150, 60)};

static void draw_header(uint32_t now)
{
    char t[24], n[8];
    cv_begin(240, 24, C_BLACK);
    if (now < ui.msg_until) {
        int32_t x = cv_text(6, 4, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 4, &FONT_B, ui.msg[1], C_HI);
    } else {
        static uint32_t fired_seen, lit_until;
        int32_t x;
        cv_text(6, 4, &FONT_B, ui.link ? "CONNECTIONS" : PAGE_NAME[ui.page], C_WHITE);
        if (synth_fired != fired_seen) { /* a step played: the dot lights a moment */
            fired_seen = synth_fired;
            lit_until = now + 90u;
        }
        t[0] = 0;
        if (!synth_on)
            text_cat(t, "OFF ");
        note_text(synth_fired ? synth_note : (int32_t)(synth_root + 0.5f), n);
        text_cat(t, n);
        text_cat(t, "  ");
        if (clock_ext) {                 /* an outside clock: EXT and its tempo, to 0.1 */
            text_cat(t, ext_paused ? "STOP " : "EXT ");
            int_text(clock_bpm_x10 / 10u, n);
            text_cat(t, n);
            n[0] = '.', n[1] = (char)('0' + clock_bpm_x10 % 10u), n[2] = 0;
            text_cat(t, n);
        } else {
            int_text(patch.p[P_TEMPO], n);
            text_cat(t, ext_paused ? "STOP " : "");
            text_cat(t, n);
        }
        x = 226 - text_w(&FONT_XS, t);
        cv_text(x, 6, &FONT_XS, t, synth_on ? C_HI : C_DIM);
        cv_rect(230, 10, 6, 6, now < lit_until ? C_WHITE : C_LINE);
    }
    cv_rect(0, 23, 240, 1, C_LINE);
    cv_blit(0, 0);
}

/* a parameter's cell: its name, its value, a bar with where the matrix has moved it */
static void cell(int32_t x, int32_t y, int32_t p, int dim)
{
    char t[16];
    const pinfo_t *in;
    int32_t w = 56, bx;
    int8_t d;
    if (p == NONE)
        return;
    in = &P_INFO[p];
    cv_text(x, y, &FONT_T, in->name, dim ? C_DIM : C_GRAY);
    param_text(p, t);
    cv_text(x, y + 12, &FONT_XS, t, dim ? C_AMB : C_HI);
    cv_rect(x, y + 29, w, 3, C_LINE);
    bx = (patch.p[p] - in->lo) * w / (in->hi - in->lo ? in->hi - in->lo : 1);
    cv_rect(x, y + 29, bx, 3, dim ? C_DIM : C_AMB);
    d = dst_of(p);
    if (d >= 0 && synth_mod[d] != 0.0f) {   /* the moved value: a white tick */
        float m = synth_mod[d] * (d == D_CUTOFF ? 6.0f / 9.8f : 1.0f);
        int32_t mx = bx + (int32_t)(m * (float)w);
        mx = clamp(mx, 0, w - 1);
        cv_rect(x + mx - 1, y + 27, 3, 7, C_WHITE);
    }
}

static void draw_page(void)
{
    uint32_t i;
    cv_begin(240, 94, C_BLACK);
    if (ui.page == PG_MOD) {             /* the eight slots, each its source's colour and its live share */
        for (i = 0; i < NSLOT; i++) {
            const int16_t *s = patch.slot[i];
            int32_t y = (int32_t)i * 9 + 2, bw;
            char t[16];
            int on = s[SL_SRC] > 0;
            if (i == ui.slot)
                cv_rect(0, y - 1, 240, 9, C_LINE);
            t[0] = (char)('1' + i), t[1] = 0;
            cv_text(4, y - 2, &FONT_T, t, i == ui.slot ? C_WHITE : C_GRAY);
            cv_text(16, y - 2, &FONT_T, SRC_NAME[s[SL_SRC]], on ? SRC_RGB[s[SL_SRC] - 1] : C_DIM);
            if (on) {                    /* the source as it is now */
                cv_rect(56, y + 3, 12, 3, C_DIM);
                cv_rect(56, y + 3, clamp((int32_t)(synth_src[s[SL_SRC] - 1] * 12.0f), 0, 12), 3, SRC_RGB[s[SL_SRC] - 1]);
            }
            cv_text(74, y - 2, &FONT_T, DST_NAME[s[SL_DST]], on ? C_HI : C_DIM);
            int_text(s[SL_AMT], t);
            cv_text(150 - text_w(&FONT_T, t), y - 2, &FONT_T, t, on ? C_HI : C_DIM);
            int_text(s[SL_SMOOTH], t);
            cv_text(176 - text_w(&FONT_T, t), y - 2, &FONT_T, t, on ? C_GRAY : C_DIM);
            cv_rect(182, y + 3, 54, 3, C_DIM);
            bw = (int32_t)(fm_fabsf(synth_slot_out[i]) * 54.0f);
            if (on && bw > 0)
                cv_rect(182, y + 3, clamp(bw, 0, 54), 3, s[SL_AMT] < 0 ? C_AMB : SRC_RGB[s[SL_SRC] - 1]);
        }
        {                                /* the key: the root's name and the scale (PRESETS turns it) */
            char t[40], n[24];
            static const char *const PC[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
            int32_t r = (int32_t)(synth_root + 0.5f);
            t[0] = 0;
            text_cat(t, PC[(r % 12 + 12) % 12]);
            text_cat(t, " ");
            param_text(P_SCALE, n);
            text_cat(t, n);
            cv_text(4, 76, &FONT_XS, t, C_WHITE);
            cv_text(236 - text_w(&FONT_T, "PRESETS: SCALE"), 79, &FONT_T, "PRESETS: SCALE", C_DIM);
        }
    } else {
        int sel = (ui.btn >> B_SEL) & 1u, lower = 0;
        for (i = 0; i < 4u; i++)         /* the row K1-K4 turn bright, the other dim: SEL held, the lower one */
            cell(4 + (int32_t)i * 60, 4, PAGE_P[ui.page][i], sel);
        for (i = 0; i < 4u; i++) {
            cell(4 + (int32_t)i * 60, 50, PAGE_P[ui.page][4u + i], !sel);
            lower |= PAGE_P[ui.page][4u + i] != NONE;
        }
        if (lower)                       /* how to reach the lower row */
            cv_text(4, 82, &FONT_T, "HOLD SEL: K1-K4 TURN THIS ROW", sel ? C_HI : C_DIM);
    }
    cv_blit(0, 26);
}

/* the air: every source's bar as the matrix takes it; on the AIR page the readings themselves too */
static void draw_air(void)
{
    static const char *const UNIT[SRC_AIR] = {"/S", "DBM", "/S", "%", "/S"};
    uint32_t i;
    cv_begin(240, 118, C_BLACK);
    cv_rect(0, 0, 240, 1, C_LINE);
    for (i = 0; i < SRC_N; i++) {
        int32_t y = 5 + (int32_t)i * 12, w = (int32_t)(synth_src[i] * 120.0f);
        cv_text(4, y - 2, &FONT_T, SRC_NAME[i + 1], SRC_RGB[i]);
        cv_rect(60, y + 2, 120, 4, C_LINE);
        cv_rect(60, y + 2, clamp(w, 0, 120), 4, SRC_RGB[i]);
        if (i < SRC_AIR && (ui.page == PG_AIR || i == SRC_SIGNAL)) {
            char t[16];
            int_text(i == SRC_BUSY ? air_raw[i] / 10000 : air_raw[i], t);   /* (busy: us a second as %) */
            text_cat(t, UNIT[i]);
            cv_text(236 - text_w(&FONT_T, t), y - 2, &FONT_T, t, C_GRAY);
        }
    }
    {                                    /* the envelope and the output's level */
        int32_t y = 106, ew = (int32_t)(synth_env * 100.0f), pk = (int32_t)(synth_peak * 100.0f);
        synth_peak = 0.0f;
        cv_text(4, y - 2, &FONT_T, "ENV", C_GRAY);
        cv_rect(30, y + 2, clamp(ew * 50 / 100, 0, 50), 4, C_HI);
        if (ui.page == PG_AIR) {         /* the audio's share of the CPU (the render's time in its block) */
            char t[12];
            int_text((int32_t)plat_cpu_pct(), t);
            text_cat(t, "% CPU");
            cv_text(76, y - 4, &FONT_XS, t, C_WHITE);
        }
        cv_text(140, y - 2, &FONT_T, "OUT", C_GRAY);
        cv_rect(166, y + 2, clamp(pk * 70 / 100, 0, 70), 4, pk > 95 ? RGB(255, 80, 60) : C_HI);
    }
    cv_blit(0, 122);
}

/* ---------------------------------------------------------- the landing page --- */
/* AERIAL's first page: the sound as a landscape of points, seen from above at an angle (isometric), drifting away from
 * the viewer. The front row is now; every other frame a new one comes in and the older ones move back, so the field
 * is the last second or two. In a row (left to right):
 *   - each of the eight sources a hill at its own place, as high as the source is;
 *   - RESO narrows the hills, CUTOFF sets how high the relief rises, the envelope lifts the whole field;
 *   - OSC and WAVE a ripple over the surface, each type its own;
 *   - a step that plays: a wave from the note's place (low notes left, high right), spreading as it ages: a wake
 *     through the field;
 *   - a gap presses the row flat.
 * Each point coloured by its height (deep violet, blue, cyan, warm white), dimmer and smaller with distance. */
#define HW 29u                           /* points a row */
#define HD 24u                           /* rows */
#define HRIP 4u                          /* waves at once */
static float home_h[HD][HW];             /* the field: row 0 the oldest */
static uint32_t home_rows;               /* rows made (the field fills from the front) */
static struct {
    float x, age;                        /* where the note was (0..1), frames since */
    uint8_t on;
} rip[HRIP];
static uint32_t home_fired, home_tick;

static void home_row(void)               /* a new row at the front, the others one back */
{
    float row[HW], sig = 0.035f + 0.09f * (1.0f - (float)patch.p[P_RESO] / 100.0f);
    float relief = 0.35f + 0.65f * (float)patch.p[P_CUTOFF] / 127.0f, env = synth_env, gate = synth_gate;
    float tex_f = 3.0f + (float)(patch.p[P_OSC] * 2 + 1) * (1.0f + 3.0f * (float)patch.p[P_WAVE] / 100.0f);
    float tex_a = 0.04f + 0.05f * (float)patch.p[P_WAVE] / 100.0f;
    uint32_t c, r, k;
    if (synth_fired != home_fired) {     /* a step played: a wave at its note */
        float span = 12.0f * (float)patch.p[P_SPAN], x = ((float)synth_note - (float)(int32_t)(synth_root + 0.5f)) / span;
        home_fired = synth_fired;
        for (k = 0; k < HRIP; k++)
            if (!rip[k].on || rip[k].age > 30.0f)
                break;
        if (k == HRIP)
            k = 0;
        rip[k].on = 1;
        rip[k].age = 0.0f;
        rip[k].x = 0.08f + 0.84f * fm_clampf(x, 0.0f, 1.0f);
    }
    home_tick++;
    for (c = 0; c < HW; c++) {
        float x = (float)c / (float)(HW - 1u), h = 0.0f;
        for (k = 0; k < SRC_N; k++) {      /* the sources' hills */
            float d = x - ((float)k + 0.5f) / (float)SRC_N;
            h += synth_src[k] * fm_expf(-d * d / (2.0f * sig * sig));
        }
        h = h * 0.8f * relief + 0.15f * env;
        h += tex_a * fm_sinf(tex_f * x * 6.2831853f + (float)home_tick * 0.21f);   /* the oscillator's ripple */
        for (k = 0; k < HRIP; k++) {     /* the notes' waves */
            float d, ring;
            if (!rip[k].on)
                continue;
            d = fm_fabsf(x - rip[k].x) - rip[k].age * 0.035f;
            ring = fm_expf(-d * d / 0.0025f) * fm_expf(-rip[k].age * 0.12f);
            h += 0.45f * ring;
        }
        row[c] = h * (0.25f + 0.75f * gate);
    }
    for (k = 0; k < HRIP; k++)
        if (rip[k].on && (rip[k].age += 1.0f) > 40.0f)
            rip[k].on = 0;
    for (r = 0; r + 1u < HD; r++)
        for (c = 0; c < HW; c++)
            home_h[r][c] = home_h[r + 1u][c];
    for (c = 0; c < HW; c++)
        home_h[HD - 1u][c] = row[c];
    if (home_rows < HD)
        home_rows++;
}

/* the palettes: four colours each, from the field's low to its high (SEL + ALGORITHM on the landing page; ARP throws
 * one too) */
static const uint8_t PALETTE[PAL_N][4][3] = {
    {{70, 40, 140}, {40, 120, 230}, {110, 230, 255}, {255, 215, 150}},   /* AERIAL: violet, blue, cyan, warm white */
    {{90, 10, 10}, {220, 70, 20}, {255, 170, 40}, {255, 245, 200}},      /* EMBER: dark red, orange, yellow, white */
    {{10, 70, 80}, {20, 170, 110}, {150, 240, 140}, {210, 170, 255}},    /* AURORA: teal, green, light green, lilac */
    {{70, 20, 100}, {190, 50, 150}, {250, 130, 120}, {255, 210, 170}},   /* DUSK: purple, magenta, salmon, peach */
    {{40, 60, 90}, {100, 130, 170}, {180, 205, 230}, {245, 250, 255}},   /* ICE: steel blue, grey blue, ice, white */
    {{20, 60, 30}, {100, 120, 40}, {200, 190, 80}, {250, 240, 200}},     /* MOSS: dark green, olive, moss, cream */
};

static uint16_t home_rgb(float h, float near)   /* a point's colour: by height, in the palette, dimmer far away */
{
    const uint8_t(*ST)[3] = PALETTE[home_pal % PAL_N];
    float t = fm_clampf(h * 1.5f, 0.0f, 1.0f) * 3.0f, f, l = 0.55f + 0.45f * near;   /* (the colours reach their
                                                         * warm top at two thirds of a hill's height; far rows still seen) */
    uint32_t i = (uint32_t)t;
    uint8_t c[3];
    if (i >= 3u)
        i = 2u;
    f = t - (float)i;
    for (uint32_t k = 0; k < 3u; k++)
        c[k] = (uint8_t)(((float)ST[i][k] + ((float)ST[i + 1u][k] - (float)ST[i][k]) * f) * l);
    return RGB(c[0], c[1], c[2]);
}

/* the field drawn into the canvas, which shows the screen's rows y0 .. y0 + its height */
static void home_points(int32_t y0, int32_t hgt)
{
    uint32_t r, c;
    for (r = HD - home_rows; r < HD; r++) {   /* back to front: the near points over the far */
        float near = (float)r / (float)(HD - 1u);
        int32_t sz = 2 + (int32_t)(near * 2.2f);   /* 2 px far, 4 near */
        for (c = 0; c < HW; c++) {
            float h = home_h[r][c];
            /* isometric: across the row to the lower right, back in time to the upper right; centred (c - r runs
             * -23 .. 28, its middle 2.5), 4.5 pixels across and 2.25 down a step */
            int32_t x = 120 + (((int32_t)c - (int32_t)r) * 9 - 22) / 2;
            int32_t y = 84 + (((int32_t)c + (int32_t)r) * 9) / 4 - (int32_t)(h * 80.0f) - y0;
            if (y < -3 || y >= hgt + 3)
                continue;
            cv_rect(x - sz / 2, y - sz / 2, sz, sz, home_rgb(h, near));
        }
    }
}

/* the other views of the same field (ALGORITHM on the landing page; ARP throws one too: home_view, at the top) */

/* RIDGES: each row a line across, seen from the front: the newest at the bottom, the older ones higher up and behind,
 * each newer one hiding what lies behind it (the ground under its line filled black) */
static void home_ridges(int32_t y0, int32_t hgt)
{
    uint32_t r, c;
    for (r = HD - home_rows; r < HD; r++) {   /* back (the top) to front: the near ridges over the far */
        float near = (float)r / (float)(HD - 1u);
        int32_t base = 64 + (int32_t)r * 6, px = 0, py = 0;
        for (c = 0; c < HW; c++) {
            float h = home_h[r][c];
            int32_t x = 10 + (int32_t)c * 220 / (int32_t)(HW - 1u), y = base - (int32_t)(h * 44.0f) - y0;
            if (c) {                     /* the ground under the segment, then the line */
                int32_t xx, bot = base + 10 - y0;
                for (xx = px; xx < x; xx++) {
                    int32_t yy = py + (y - py) * (xx - px) / (x - px);
                    if (bot > yy)
                        cv_rect(xx, yy + 1, 1, bot - yy, C_BLACK);
                }
                cv_line(px, py, x, y, home_rgb(0.5f * (h + home_h[r][c - 1u]), near));
            }
            px = x, py = y;
        }
    }
    (void)hgt;
}

/* RINGS: each row a ring around the middle, the newest the innermost, the older ones further out, as waves on water;
 * the field's height lifts a point outward */
static void home_rings(int32_t y0, int32_t hgt)
{
    uint32_t r, c;
    for (r = HD - home_rows; r < HD; r++) {
        float age = (float)(HD - 1u - r) / (float)(HD - 1u), near = 1.0f - age;   /* (the newest the brightest) */
        int32_t sz = 1 + (int32_t)(near * 2.2f);
        for (c = 0; c < HW; c++) {
            float h = home_h[r][c], a = 6.2831853f * (float)c / (float)HW, rad = 18.0f + age * 78.0f + h * 26.0f;
            int32_t x = 120 + (int32_t)(rad * fm_cosf(a)), y = 116 + (int32_t)(rad * 0.82f * fm_sinf(a)) - y0;
            if (y < -3 || y >= hgt + 3)
                continue;
            cv_rect(x - sz / 2, y - sz / 2, sz, sz, home_rgb(h, near));
        }
    }
}

/* MOSAIC: the field from above, a tile a point, coloured by its height: time running down (the newest at the bottom) */
static void home_mosaic(int32_t y0, int32_t hgt)
{
    uint32_t r, c;
    for (r = HD - home_rows; r < HD; r++)
        for (c = 0; c < HW; c++) {
            int32_t x = 4 + (int32_t)c * 8, y = 30 + (int32_t)r * 7 - y0;
            if (y < -7 || y >= hgt)
                continue;
            cv_rect(x, y, 7, 6, home_rgb(home_h[r][c], 0.5f + 0.5f * (float)r / (float)(HD - 1u)));
        }
}

static void home_view_draw(int32_t y0, int32_t hgt)
{
    switch (home_view) {
    case VIEW_RIDGES: home_ridges(y0, hgt); break;
    case VIEW_RINGS: home_rings(y0, hgt); break;
    case VIEW_MOSAIC: home_mosaic(y0, hgt); break;
    default: home_points(y0, hgt); break;
    }
}

static void draw_home(uint32_t now)
{
    static uint32_t frames, lit_until, fired_seen;
    char t[40], n[24];
    static const char *const PC[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    int32_t rnote = (int32_t)(synth_root + 0.5f);
    if ((frames++ & 1u) == 0u)           /* a new row every other frame: ~10 a second */
        home_row();
    if (synth_fired != fired_seen) {
        fired_seen = synth_fired;
        lit_until = now + 90u;
    }
    synth_peak = 0.0f;                   /* (the meter's, read elsewhere: kept from piling up) */
    /* the top half: the name, the note and the tempo, the field's back */
    cv_begin(240, 120, C_BLACK);
    home_view_draw(0, 120);
    if (now < ui.msg_until) {
        int32_t x = cv_text(8, 6, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], C_HI);
    } else {
        cv_text(8, 6, &FONT_B, "AERIAL", home_rgb(0.5f, 1.0f));   /* (the palette's light colour) */
        t[0] = 0;
        note_text(synth_fired ? synth_note : rnote, n);
        text_cat(t, n);
        text_cat(t, "  ");
        if (clock_ext) {
            text_cat(t, ext_paused ? "STOP " : "EXT ");
            int_text(clock_bpm_x10 / 10u, n);
        } else {
            text_cat(t, ext_paused ? "STOP " : "");
            int_text(patch.p[P_TEMPO], n);
        }
        text_cat(t, n);
        cv_text(222 - text_w(&FONT_XS, t), 8, &FONT_XS, t, synth_on ? C_HI : C_DIM);
        cv_rect(226, 12, 6, 6, now < lit_until ? C_WHITE : C_LINE);
    }
    cv_blit(0, 0);
    /* the bottom half: the field's front, the key */
    cv_begin(240, 120, C_BLACK);
    home_view_draw(120, 120);
    t[0] = 0;
    text_cat(t, PC[(rnote % 12 + 12) % 12]);
    text_cat(t, " ");
    param_text(P_SCALE, n);
    text_cat(t, n);
    if (boot_wait)
        text_cat(t, "  LISTENING...");
    else if (!synth_on)
        text_cat(t, "  OFF");
    cv_text(8, 98, &FONT_XS, t, C_WHITE);
    if (!boot_wait)                      /* (how to throw; not beside LISTENING...) */
        cv_text(232 - text_w(&FONT_XS, "ARP=RANDOMIZE"), 98, &FONT_XS, "ARP=RANDOMIZE", C_DIM);
    cv_blit(0, 120);
}

/* the splash: the picture (assets/splash.png, 240 x 240, made app/splash.inc by tools/make_splash.py: a palette of
 * 64 RGB565 colours and an index a pixel) and the version, drawn in two bands of 120 lines, as GABBERKIX's */
#include "splash.inc"
void app_splash(void)
{
    uint32_t band, y, x;
    for (band = 0; band < 2u; band++) {
        cv_begin(240, 120, C_BLACK);
        for (y = 0; y < 120u; y++)
            for (x = 0; x < 240u; x++)
                cv_pset((int32_t)x, (int32_t)y, SPLASH_PAL[SPLASH_PX[(band * 120u + y) * 240u + x] & 63u]);
        if (band == 1u) {                /* the version, at the bottom */
            char v[24] = "";
            if (APP_VERSION[0] >= '0' && APP_VERSION[0] <= '9')
                text_cat(v, "V");
            text_cat(v, APP_VERSION);
            cv_text((240 - text_w(&FONT_XS, v)) / 2, 104, &FONT_XS, v, C_GRAY);
        }
        cv_blit(0, band * 120u);
    }
}

#define SPLASH_MS 2500u                  /* the splash, from power-on (AERIAL is silent meanwhile: boot_poll) */
void app_boot(void)
{
#ifndef PLAT_HOST
    while (plat_ms() < SPLASH_MS) {      /* the platform is up: Bluetooth polled, the watchdog fed, meanwhile */
        fm1_wdt_feed();
        plat_yield();
        fm1_delay_ms(10);
    }
#endif
}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    win_t0 = plat_ms();
    ui.full = 1;
}

/* the start: silent until the radio listens (Bluetooth starts it, then the Wi-Fi side: a few seconds, its first one
 * holding the sound), so what plays first is the air's and not a bare patch cut by the radio's start; then the voice
 * fades in and our bar starts from its beginning (no Start sent: an FM-1 switched on does not start the others). After
 * BOOT_MAX_MS without the air (a radio that cannot start) it plays anyway */
#define BOOT_MAX_MS 8000u
static void boot_poll(uint32_t now)
{
    if (!boot_wait)
        return;
    if (synth_on) {                      /* (a Start from outside, or PLAY, came first: that) */
        boot_wait = 0;
        return;
    }
    if (air_ok && !boot_heard)
        boot_heard = now ? now : 1u;
    if ((boot_heard && now - boot_heard >= 400u) || now >= BOOT_MAX_MS) {   /* (the air's ranges settled a moment) */
        boot_wait = 0;
        if (boot_dice) {                 /* no patch kept: a throw, everything, seeded by the air just heard (the
                                          * start's timing alone is much the same every time: so would the throw be) */
            uint32_t k, h = plat_ticks24() ^ 0x9E3779B9u;
            for (k = 0; k < R_N; k++)
                h = (h ^ (uint32_t)rd_val[k]) * 16777619u;
            dice_s = h | 1u;
            dice_page(PG_HOME);
            has_undo = 0;                /* (nothing before it to go back to) */
        }
        play_req = RQ_BAR;
        synth_on = 1;
    }
}

void app_frame(void)
{
    uint32_t now = plat_ms();
    input();
    link_poll();
    air_poll((uint32_t)patch.p[P_CHANNEL]);
    boot_poll(now);
    air_window(now, patch.p[P_RANGE]);
    if (now - ui.drawn >= 50u || ui.full) {   /* 20 a second */
        ui.drawn = now;
        ui.full = 0;
        static int was_home = -1;
        int home = ui.page == PG_HOME && !ui.link;
        if (home != was_home) {          /* (the landing page and the others share no layout: the screen cleared) */
            was_home = home;
            lcd_fill(0, 0, 240, 240, C_BLACK);
        }
        if (home) {
            draw_home(now);
        } else {
            draw_header(now);
            if (ui.link)
                link_draw();
            else
                draw_page();
            draw_air();
        }
    }
    ann_tick(now);
}

#ifdef PLAT_HOST
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d)
{
    (void)a, (void)b, (void)c, (void)d;
    if (!strcmp(cmd, "splash")) {
        app_splash();
        return 1;
    }
    return 0;
}

int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "page"))
        *got = ui.page;
    else if (!strcmp(what, "root"))
        *got = (int)(synth_root + 0.5f);
    else if (!strcmp(what, "on"))
        *got = synth_on;
    else if (!strcmp(what, "air_ok"))
        *got = air_ok;
    else if (!strcmp(what, "dirty"))
        *got = dirty;
    else if (!strcmp(what, "steps"))
        *got = (int)synth_steps;
    else if (!strcmp(what, "fired"))
        *got = (int)synth_fired;
    else if (!strcmp(what, "note"))
        *got = synth_note;
    else if (!strcmp(what, "pulses"))
        *got = (int)pulses;
    else if (!strcmp(what, "ext"))
        *got = clock_ext;
    else if (!strcmp(what, "boot_dice"))
        *got = boot_dice;
    else if (!strcmp(what, "boot"))
        *got = boot_wait;
    else if (!strcmp(what, "view"))
        *got = home_view;
    else if (!strcmp(what, "pal"))
        *got = home_pal;
    else if (!strcmp(what, "octave"))
        *got = octave;
    else if (!strcmp(what, "link"))
        *got = ui.link;
    else if (!strcmp(what, "midi_ch"))
        *got = midi_ch;
    else if (!strcmp(what, "clocks_out"))
        *got = (int)clocks_out;
    else if (!strcmp(what, "div"))
        *got = div_now;
    else if (!strcmp(what, "gaps"))
        *got = (int)synth_gaps;
    else if (!strcmp(what, "dthrows"))
        *got = (int)synth_dthrows;
    else if (!strcmp(what, "rthrows"))
        *got = (int)synth_rthrows;
    else if (what[0] == 'p' && what[1] >= '0' && what[1] <= '9')
        *got = patch.p[atoi(what + 1) % P_N];
    else
        return 0;
    return 1;
}
#endif
