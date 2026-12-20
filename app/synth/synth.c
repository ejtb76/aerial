/* SPDX-License-Identifier: GPL-3.0-only */
/* AERIAL's sound (synth.h).
 *
 * The steps: the app calls synth_step on every DIV of the clock (ours, or a MIDI clock followed). A step plays with
 * the chance DENSITY gives it (the matrix may move it). A step that plays takes a note of SCALE (a scale, or a chord:
 * its tones) from the root up to SPAN octaves, so the voice moves only in time and in key. It slides there with the
 * chance SLIDE gives (60 ms, in a straight line, landing on it), as a 303's slide; else it jumps at once, every note
 * on its pitch. Which note: ORDER AIR, the
 * PITCH destination as it is then (0..1 over the span); UP, DOWN, UP/DN, the next tone of an arpeggio, the PITCH
 * destination moving the whole pattern along the tones; it starts the envelope (STEP mode) and, with the chance BURST gives, a noise burst. With the chances
 * DLY THROW and REV THROW it is thrown whole into the delay or the reverb, until the next step: bursts of echo and
 * of space on single notes, over the steady part SEND gives. Any step, played or not, is a gap with the chance GAP:
 * the voice closes (5 ms ramps) until the next step, before the effects: their tails ring on in the silence.
 *
 * Per sample: two oscillators of the type OSC (WAVE moves each type's character: saw to square, a pulse's width, a
 * wavefolder's folds, a hard sync's slave, an FM index; the saws and pulses polyBLEP band-limited), a sine sub an
 * octave down, noise and
 * the burst's noise, a soft drive, a state-variable filter per channel (TPT, low / band / high pass) with its level
 * held as the resonance rises, the envelope, the crusher (sample-and-hold and fewer bits), then the sends: a ping-pong delay whose time is a note value at the tempo (halved until it
 * fits its 0.8 s), and a four-line reverb; their returns at their LEVELs, the gap's gate, and a soft limit. Every 16 samples (a control step):
 * the mod matrix, the smoothed parameters and the filter's coefficients. */
#include "synth.h"
#include "plat.h"
#include "fastmath.h"

#define SR 44100.0f
#define CTL 16u                          /* samples a control step */

/* ------------------------------------------------------------- the patch --- */
static const char *const DIV_NAME[] = {"1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/8T", "1/16T"};
const uint8_t DIV_PULSES[] = {96, 48, 24, 12, 6, 3, 8, 4};
/* SCALE: eleven scales, then eleven chords (their tones, on the root) */
#define SCALE_COUNT 22u
static const char *const SCALE_NAME[] = {"MAJOR", "MINOR", "DORIAN", "PHRYGIAN", "LYDIAN", "MIXOLYD", "HARM MIN",
                                         "PENTA MAJ", "PENTA MIN", "BLUES", "CHROMATIC",
                                         "MAJ", "MIN", "MAJ7", "MIN7", "DOM7", "SUS2", "SUS4", "ADD9", "MIN9", "DIM7",
                                         "5TH"};
static const uint8_t SCALE_N[] = {7, 7, 7, 7, 7, 7, 7, 5, 5, 6, 12, 3, 3, 4, 4, 4, 3, 3, 4, 5, 4, 2};
static const uint8_t SCALE_STEP[][12] = {
    {0, 2, 4, 5, 7, 9, 11}, {0, 2, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 9, 10}, {0, 1, 3, 5, 7, 8, 10},
    {0, 2, 4, 6, 7, 9, 11}, {0, 2, 4, 5, 7, 9, 10}, {0, 2, 3, 5, 7, 8, 11}, {0, 2, 4, 7, 9},
    {0, 3, 5, 7, 10},       {0, 3, 5, 6, 7, 10},    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11},
    {0, 4, 7}, {0, 3, 7}, {0, 4, 7, 11}, {0, 3, 7, 10}, {0, 4, 7, 10}, {0, 2, 7}, {0, 5, 7}, {0, 2, 4, 7},
    {0, 2, 3, 7, 10}, {0, 3, 6, 9}, {0, 7},
};
static const char *const ORDER_NAME[] = {"AIR", "UP", "DOWN", "UP/DN"};
static const char *const OSC_NAME[] = {"SAW>SQR", "PULSE", "FOLD", "SYNC", "FM", "SUPERSAW", "FORMANT", "PLUCK", "RING"};
enum { OSC_SAWSQR, OSC_PULSE, OSC_FOLD, OSC_SYNC, OSC_FM, OSC_SUPER, OSC_FORMANT, OSC_PLUCK, OSC_RING, OSC_N };
/* FORMANT: the vowels' first two formants (Hz), A E I O U; WAVE glides through them */
static const float VOWEL_F[5][2] = {{800.0f, 1200.0f}, {400.0f, 2000.0f}, {280.0f, 2250.0f}, {450.0f, 800.0f},
                                    {325.0f, 700.0f}};
static const char *const INTERVAL_NAME[] = {"UNISON", "+5TH", "+OCT", "-OCT", "+4TH"};
static const float INTERVAL_SEMI[] = {0.0f, 7.0f, 12.0f, -12.0f, 5.0f};
static const char *const FTYPE_NAME[] = {"LOW", "BAND", "HIGH"};
static const char *const EMODE_NAME[] = {"DRONE", "STEP"};
static const char *const DTIME_NAME[] = {"1/32", "1/16T", "1/16", "1/8T", "1/16.", "1/8", "1/4T", "1/8.", "1/4",
                                         "1/2T", "1/4.", "1/2"};
static const float DTIME_BEATS[] = {0.125f, 1.0f / 6.0f, 0.25f, 1.0f / 3.0f, 0.375f, 0.5f, 2.0f / 3.0f, 0.75f, 1.0f,
                                    4.0f / 3.0f, 1.5f, 2.0f};
const char *const SRC_NAME[SRC_N + 1] = {"OFF", "TRAFFIC", "SIGNAL", "NOISE", "BUSY", "ERRORS", "LFO", "RANDOM",
                                       "CRACKLE"};
static const char *const CRKSYNC_NAME[] = {"FREE", "1/16", "1/32"};
const char *const DST_NAME[D_N] = {"PITCH", "DENSITY", "GAP", "BURST", "CRACKLE", "CRUSH", "CUTOFF", "RESO", "WAVE",
                                   "DETUNE", "NOISE", "DRIVE", "ATTACK", "DECAY", "DLY THROW", "DLY FB", "REV THROW",
                                   "REV SIZE", "REV DAMP", "VOLUME", "DIV"};

const pinfo_t P_INFO[P_N] = {
    [P_DIV] = {"DIV", 0, 7, 3, DIV_NAME},
    [P_DENSITY] = {"DENSITY", 0, 100, 50, 0},   /* the chance a step plays */
    [P_SCALE] = {"SCALE", 0, SCALE_COUNT - 1, 8, SCALE_NAME},
    [P_SPAN] = {"SPAN", 1, 3, 2, 0},            /* octaves the matrix's PITCH reaches */
    [P_BURST] = {"BURST", 0, 100, 25, 0},       /* the chance a playing step has a noise burst (and its level) */
    [P_SLIDE] = {"SLIDE", 0, 100, 10, 0},       /* the chance a played step slides to its note (else it jumps) */
    [P_TEMPO] = {"TEMPO", 40, 240, 110, 0},     /* ours, when no MIDI clock is followed */
    [P_GAP] = {"GAP", 0, 100, 8, 0},            /* the chance a step is silent, effects and all */
    [P_OSC] = {"OSC", 0, OSC_N - 1, 0, OSC_NAME},
    [P_WAVE] = {"WAVE", 0, 100, 20, 0},         /* each OSC type's character (see OSC_NAME) */
    [P_DETUNE] = {"DETUNE", 0, 100, 25, 0},     /* 0 .. 60 cents between the two */
    [P_INTERVAL] = {"INTERVAL", 0, 4, 0, INTERVAL_NAME},
    [P_SUB] = {"SUB", 0, 100, 40, 0},
    [P_NOISE] = {"NOISE", 0, 100, 8, 0},
    [P_CRACKLE] = {"CRACKLE", 0, 100, 30, 0},   /* the crackle source's spikes: how often (up to ~30 a second) */
    [P_CRUSH] = {"CRUSH", 0, 100, 0, 0},
    [P_VOLUME] = {"VOLUME", 0, 100, 70, 0},
    [P_CUTOFF] = {"CUTOFF", 0, 127, 72, 0},     /* 20 Hz .. 18 kHz */
    [P_RESO] = {"RESO", 0, 100, 35, 0},
    [P_FTYPE] = {"TYPE", 0, 2, 0, FTYPE_NAME},
    [P_DRIVE] = {"DRIVE", 0, 100, 20, 0},
    [P_ENVCUT] = {"ENV>CUT", -100, 100, 30, 0}, /* the envelope on the cutoff, up to 6 octaves */
    [P_EMODE] = {"MODE", 0, 1, 1, EMODE_NAME},
    [P_ATTACK] = {"ATTACK", 0, 100, 15, 0},     /* 2 ms .. 5 s */
    [P_DECAY] = {"DECAY", 0, 100, 55, 0},       /* 10 ms .. 10 s */
    [P_FLOOR] = {"FLOOR", 0, 100, 20, 0},       /* STEP: the level the envelope falls back to (a drone beneath) */
    [P_DTIME] = {"TIME", 0, 11, 7, DTIME_NAME}, /* a note value at the tempo */
    [P_DFB] = {"FDBK", 0, 95, 45, 0},
    [P_DTHROW] = {"THROW", 0, 100, 25, 0},      /* the chance a played step is thrown in whole */
    [P_DSEND] = {"SEND", 0, 100, 0, 0},         /* the steady part sent */
    [P_DLEVEL] = {"LEVEL", 0, 100, 70, 0},
    [P_RSIZE] = {"SIZE", 0, 100, 75, 0},
    [P_RDAMP] = {"DAMP", 0, 100, 40, 0},
    [P_RTHROW] = {"THROW", 0, 100, 20, 0},
    [P_RSEND] = {"SEND", 0, 100, 10, 0},
    [P_RLEVEL] = {"LEVEL", 0, 100, 70, 0},
    [P_CHANNEL] = {"CHANNEL", 1, 13, 6, 0},     /* the app's: the Wi-Fi channel listened to */
    [P_LFORATE] = {"LFO RATE", 0, 100, 30, 0},  /* 0.01 .. 10 Hz */
    [P_RANGE] = {"RANGE", 0, 100, 40, 0},       /* the app's: how long the air's auto-range remembers, 1 .. 120 s */
    [P_CRKDECAY] = {"CRK DECAY", 0, 100, 40, 0},   /* how fast a spike falls away: 5 .. 200 ms */
    [P_CRKSYNC] = {"CRK SYNC", 0, 2, 2, CRKSYNC_NAME},   /* spikes anywhere, or only on the clock's 1/16 or 1/32 */
    [P_ORDER] = {"ORDER", 0, 3, 0, ORDER_NAME},   /* the notes: the matrix's PITCH, or an arpeggio up, down, up and down */
};

void synth_defaults(patch_t *pt)
{
    /* a matrix that plays from the start: the traffic picks the notes, the channel's business the rhythm's density,
     * bad frames the crackle's density, whose spikes blip the filter; random bursts, false CCA opens the filter and
     * throws notes into the reverb */
    static const int16_t SL[NSLOT][SL_N] = {
        {1 + SRC_TRAFFIC, D_PITCH, 60, 10},
        {1 + SRC_BUSY, D_DENSITY, 50, 50},
        {1 + SRC_ERRORS, D_CRACKLE, 60, 10},
        {1 + SRC_RANDOM, D_BURST, 40, 0},
        {1 + SRC_NOISE, D_CUTOFF, 30, 40},
        {1 + SRC_SIGNAL, D_RSIZE, 30, 80},
        {1 + SRC_CRACKLE, D_CUTOFF, 35, 0},    /* the crackle's spikes: blips of the filter */
        {1 + SRC_NOISE, D_RTHROW, 40, 20},    /* false CCA throws notes into the reverb */
    };
    uint32_t i, k;
    for (i = 0; i < P_N; i++)
        pt->p[i] = P_INFO[i].def;
    for (i = 0; i < NSLOT; i++)
        for (k = 0; k < SL_N; k++)
            pt->slot[i][k] = SL[i][k];
}

/* ------------------------------------------------------------- the state --- */
const patch_t *volatile synth_patch;
volatile float synth_air[SRC_AIR];
volatile float synth_root = 45.0f;
volatile float synth_bpm = 110.0f;
volatile uint8_t synth_on = 1;
static volatile uint32_t trig_req, trig_seen;
void synth_trigger(void) { trig_req++; }

volatile float synth_src[SRC_N];
volatile float synth_mod[D_N];
volatile float synth_slot_out[NSLOT];
volatile float synth_env;
volatile float synth_gate = 1.0f;
volatile float synth_peak;
volatile int16_t synth_note;
volatile float synth_pitch;
volatile uint32_t synth_steps, synth_fired;
volatile uint32_t synth_gaps, synth_dthrows, synth_rthrows;

#define DLY_N 35280u                     /* 0.8 s at 44.1 kHz */
static int16_t dly_l[DLY_N] PLAT_POOL, dly_r[DLY_N] PLAT_POOL;
#define KP_N 4096u                       /* PLUCK's string: a period down to ~11 Hz */
static float kp_buf[KP_N] PLAT_POOL;
static uint32_t dly_w;
static const uint32_t RV_LEN[4] = {1559u, 1907u, 2333u, 2797u};   /* the reverb's lines at full size (mutually prime) */
#define RV_MAX 2800u
static float rv_buf[4][RV_MAX] PLAT_POOL;
static uint32_t rv_w[4];
static float rv_lp[4];

static struct {
    float ph_a, ph_b, ph_s;              /* the oscillators' phases, 0..1 */
    float sl_a, sl_b;                    /* SYNC: the slaves' phases */
    float note, target;                  /* the note as it slides, and the one it slides to (MIDI) */
    float slide_step;                    /* SLIDE: semitones a control step, toward target (0: there) */
    uint32_t rnd;                        /* the noise's state */
    float f1[2], f2[2];                  /* the filters' state (TPT SVF: two integrators each) */
    float env;
    uint8_t env_stage;                   /* 0 attack, 1 decay (STEP) */
    float fade;                          /* PLAY's fade */
    float lfo_ph, rnd_val, rnd_target;
    float slot_v[NSLOT];                 /* each slot's smoothed source */
    float slot_a[NSLOT];                 /* .. its glide a control step, for .. */
    int16_t slot_sm[NSLOT];              /* .. this SMOOTH (-1: not yet worked out) */
    uint32_t ctl_n;                      /* samples to the next control step */
    uint32_t step_req;                   /* steps asked, not yet taken */
    float burst, burst_dec;              /* the noise burst's level and its fall a sample */
    float crk;                           /* the crackle source: the last spike, falling away */
    uint32_t crk_req;                    /* grid pulses since the last control step (CRK SYNC) */
    uint32_t pulse_n;
    float crush_hold[2];
    uint32_t crush_n;
    uint8_t gap, dthrow, rthrow;         /* this step: silent; thrown to the delay; to the reverb */
    float gate, dsend, rsend;            /* glided (2 ms): the output's gate, the sends */
    /* the control step's values, glided */
    float cut_oct, reso, wave, det, noise, drive, vol, dfb, crackle, crush, density, burst_amt, pitch_mod;
    float gap_p, dthrow_p, rthrow_p, dsend_base, rsend_base, rsize, rdamp;
    float dtime;                         /* samples */
    float g, k, a1, comp;                /* the filters' coefficients */
    float dt_a, dt_b, dt_s, g_drv, mk;   /* the oscillators' steps and the drive's gains (the control step's) */
    float crush_q;                       /* the crusher's levels (2^bits) */
    float ss[2][2];                      /* SUPERSAW: each oscillator's two other saws' phases */
    float fm_g[2], fm_a[2], fs1[2][2], fs2[2][2];   /* FORMANT: its two band-passes' g, their 1 / (1 + g (g + k)), state */
    uint32_t kp_w, kp_exc;               /* PLUCK: the string's write place, samples of excitation left */
    uint32_t arp_i;                      /* ORDER: the arpeggio's steps played */
    float dec_s;                         /* the envelope's DECAY now, seconds (a burst's length follows it) */
    float kp_lp, kp_len, kp_damp;        /* .. its loop's low-pass, its length (samples), its damping */
    uint32_t crush_len;                  /* .. and how many frames it holds */
    int init;
} v;

#define AI static inline                 /* (the render's helpers) */
AI float rnd_unit(void)                  /* -1..1 */
{
    v.rnd = v.rnd * 1664525u + 1013904223u;
    return (float)(int32_t)v.rnd * (1.0f / 2147483648.0f);
}
AI float rnd01(void) { return 0.5f + 0.5f * rnd_unit(); }

void synth_init(void)
{
    v.rnd = 0x13579BDFu;
    v.note = v.target = synth_root;
    v.fade = 0.0f;
    v.init = 0;
    v.rnd_val = v.rnd_target = 0.5f;
    v.ctl_n = 0;
    v.arp_i = 0;
    v.gate = 1.0f;
    {
        uint32_t i;
        for (i = 0; i < NSLOT; i++)
            v.slot_sm[i] = -1;
    }
}

void synth_step(void) { v.step_req++; }
void synth_pulse(void)                   /* a pulse: a grid point for the crackle every 6 (1/16) or 3 (1/32) */
{
    uint32_t every = synth_patch && synth_patch->p[P_CRKSYNC] == 1 ? 6u : 3u;
    if (v.pulse_n++ % every == 0u)
        v.crk_req++;
}

AI float blep(float t, float dt)         /* polyBLEP: the saw's step at the wrap, smoothed */
{
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}
AI float osc(float ph, float dt, float w)   /* saw (w 0) .. square (w 1), -1..1 */
{
    float saw = 2.0f * ph - 1.0f - blep(ph, dt), ph2 = ph + 0.5f, sq;
    if (ph2 >= 1.0f)
        ph2 -= 1.0f;
    sq = saw - (2.0f * ph2 - 1.0f - blep(ph2, dt));   /* two saws half a turn apart: a square */
    return saw + (sq - saw) * w;
}
/* one oscillator of type t at phase ph (step dt), WAVE w; sl: a SYNC slave's phase (moved here). -1..1 */
AI float osc_of(uint32_t t, float ph, float dt, float w, float *sl, float *ss)
{
    switch (t) {
    case OSC_SUPER: {                    /* three saws, the outer two spread 0.2 % .. 3 % around the note */
        float sp = 0.002f + 0.028f * w, d1 = dt * (1.0f - sp), d2 = dt * (1.0f + sp);
        float out = 2.0f * ph - 1.0f - blep(ph, dt);
        out += 2.0f * ss[0] - 1.0f - blep(ss[0], d1);
        out += 2.0f * ss[1] - 1.0f - blep(ss[1], d2);
        ss[0] += d1;
        if (ss[0] >= 1.0f)
            ss[0] -= 1.0f;
        ss[1] += d2;
        if (ss[1] >= 1.0f)
            ss[1] -= 1.0f;
        return out * 0.55f;
    }
    case OSC_RING:                       /* (the voice rings A with B: each here a sine) */
        return fm_sin_turns(ph);
    case OSC_PULSE: {                    /* a pulse: square at WAVE 0, a narrow needle at 100 (PWM) */
        float pw = 0.5f - 0.45f * w, ph2 = ph + pw, saw;
        if (ph2 >= 1.0f)
            ph2 -= 1.0f;
        saw = 2.0f * ph - 1.0f - blep(ph, dt);
        /* (two saws pw apart: its mean is 0); a narrow pulse has less in it: half of that made up, +3.6 dB at most */
        return (saw - (2.0f * ph2 - 1.0f - blep(ph2, dt))) * fm_sqrtf(fm_sqrtf(0.25f / (pw * (1.0f - pw))));
    }
    case OSC_FOLD: {                     /* a triangle folded: a sine at WAVE 0, more folds (brighter) up to 100 */
        float tri = 4.0f * fm_fabsf(ph - 0.5f) - 1.0f;
        return fm_sinf(1.5707963f * tri * (1.0f + 5.0f * w));
    }
    case OSC_SYNC: {                     /* a saw slave at 1 .. 8 times the note, restarted at every turn of the master */
        float r = 1.0f + 7.0f * w, sdt = dt * r, out;
        if (sdt > 0.45f)
            sdt = 0.45f;
        out = 2.0f * *sl - 1.0f - blep(*sl, sdt);
        *sl += sdt;
        if (*sl >= 1.0f)
            *sl -= 1.0f;
        if (ph + dt >= 1.0f)             /* (the master wraps at the next sample: the slave starts again) */
            *sl = 0.0f;
        return out;
    }
    case OSC_FM: {                       /* a sine modulated by one at twice the note, index 0 .. 6 */
        float ph2 = ph + ph;
        if (ph2 >= 1.0f)
            ph2 -= 1.0f;
        return fm_sinf(6.2831853f * ph + 6.0f * w * fm_sin_turns(ph2));
    }
    default:
        return osc(ph, dt, w);
    }
}
AI float sat(float x)                    /* soft saturation, odd, ~tanh; -1..1 for any x */
{
    x = fm_clampf(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}
AI float glide1(float cur, float target, float a) { return cur + (target - cur) * a; }
AI float ms_of(int32_t p, float lo, float ratio) { return lo * fm_powf(ratio, (float)p / 100.0f); }

/* the note a step plays: x (0..1, the matrix's PITCH) to a degree of the scale over SPAN octaves above the root */
AI float quantize(const patch_t *pt, float x)
{
    uint32_t sc = (uint32_t)pt->p[P_SCALE] % SCALE_COUNT, n = SCALE_N[sc], tones = n * (uint32_t)pt->p[P_SPAN];
    int32_t deg = (int32_t)(fm_clampf(x, 0.0f, 1.0f) * (float)tones + 0.5f), oct, d;
    float root = (float)(int32_t)(synth_root + 0.5f);
    uint32_t ord = (uint32_t)pt->p[P_ORDER] % 4u;
    if (ord) {                           /* an arpeggio: the next tone, the matrix's PITCH moving the pattern along */
        uint32_t len = tones + 1u, i = v.arp_i++, pos;   /* (the root to the top's octave, both ends) */
        if (ord == 1u)
            pos = i % len;
        else if (ord == 2u)
            pos = len - 1u - i % len;
        else {
            uint32_t per = len > 1u ? 2u * len - 2u : 1u, k = i % per;
            pos = k < len ? k : per - k;
        }
        deg = (int32_t)((pos + (uint32_t)deg) % len);
    }
    oct = deg / (int32_t)n, d = deg % (int32_t)n;
    return root + (float)(12 * oct + SCALE_STEP[sc][d]);
}

/* ---------------------------------------------------------- the matrix --- */
AI void control(const patch_t *pt, float dt_ctl, float *mod)
{
    uint32_t i;
    float lfo_hz = 0.01f * fm_powf(1000.0f, (float)pt->p[P_LFORATE] / 100.0f), src[SRC_N];
    v.lfo_ph += lfo_hz * dt_ctl;         /* the synth's own sources: a sine LFO, random steps at its rate, glided */
    if (v.lfo_ph >= 1.0f) {
        v.lfo_ph -= 1.0f;
        v.rnd_target = rnd01();
    }
    v.rnd_val = glide1(v.rnd_val, v.rnd_target, fm_minf(1.0f, dt_ctl * lfo_hz * 4.0f));
    for (i = 0; i < SRC_AIR; i++)
        src[i] = fm_clampf(synth_air[i], 0.0f, 1.0f);
    src[SRC_LFO] = 0.5f + 0.5f * fm_sin_turns(v.lfo_ph);
    src[SRC_RANDOM] = v.rnd_val;
    {                                    /* crackle: spikes of a random height, each falling away over CRK DECAY */
        float dens = v.crackle, dec = 0.005f * fm_powf(40.0f, (float)pt->p[P_CRKDECAY] / 100.0f), hit = 0.0f;
        if (pt->p[P_CRKSYNC] == 0) {     /* free: up to ~30 a second, anywhere */
            if (rnd01() < 30.0f * dens * dens * dt_ctl)
                hit = 1.0f;
        } else {                         /* on the grid: each point with the chance CRACKLE gives */
            for (; v.crk_req; v.crk_req--)
                if (rnd01() < dens)
                    hit = 1.0f;
        }
        v.crk *= fm_expf(-dt_ctl * 4.6f / dec);   /* (-40 dB in CRK DECAY) */
        if (hit) {
            float h = 0.4f + 0.6f * rnd01();
            if (h > v.crk)
                v.crk = h;
        }
        if (pt->p[P_CRKSYNC] == 0)
            v.crk_req = 0;
        src[SRC_CRACKLE] = v.crk;
    }
    for (i = 0; i < SRC_N; i++)
        synth_src[i] = src[i];
    for (i = 0; i < D_N; i++)
        mod[i] = 0.0f;
    for (i = 0; i < NSLOT; i++) {
        const int16_t *s = pt->slot[i];
        float tau, a;
        if (s[SL_SRC] <= 0 || s[SL_SRC] > (int16_t)SRC_N || s[SL_DST] < 0 || s[SL_DST] >= (int16_t)D_N) {
            synth_slot_out[i] = 0.0f;
            continue;
        }
        /* smoothing 0..100: 0 at once, else a time constant of 5 ms .. 10 s (worked out when it changes) */
        if (v.slot_sm[i] != s[SL_SMOOTH]) {
            v.slot_sm[i] = s[SL_SMOOTH];
            tau = s[SL_SMOOTH] <= 0 ? 0.0f : 0.005f * fm_powf(2000.0f, (float)s[SL_SMOOTH] / 100.0f);
            v.slot_a[i] = tau > 0.0f ? 1.0f - fm_expf(-dt_ctl / tau) : 1.0f;
        }
        a = v.slot_a[i];
        v.slot_v[i] = glide1(v.slot_v[i], src[s[SL_SRC] - 1], a);
        synth_slot_out[i] = v.slot_v[i] * (float)s[SL_AMT] / 100.0f;
        mod[s[SL_DST]] += synth_slot_out[i];
    }
    for (i = 0; i < D_N; i++)
        synth_mod[i] = mod[i];
}

/* a step of the clock: does it play, and what */
AI void take_step(const patch_t *pt)
{
    synth_steps++;
    v.gap = rnd01() < v.gap_p;           /* (any step: silent, or not, until the next) */
    v.dthrow = v.rthrow = 0;
    synth_gaps += v.gap;
    if (rnd01() >= v.density)
        return;
    synth_fired++;
    v.target = quantize(pt, v.pitch_mod);
    if (rnd01() * 100.0f < (float)pt->p[P_SLIDE] && v.target != v.note)   /* a slide: 60 ms to the note */
        v.slide_step = (v.target - v.note) / (0.06f * SR / (float)CTL);
    else
        v.note = v.target, v.slide_step = 0.0f;   /* a jump: on its pitch at once */
    v.kp_exc = (uint32_t)(SR / (440.0f * fm_exp2f((v.target - 69.0f) / 12.0f)));   /* PLUCK: a period of noise */
    synth_note = (int16_t)v.target;
    if (pt->p[P_EMODE] == 1)
        trig_req++;
    v.dthrow = rnd01() < v.dthrow_p;     /* thrown whole into the delay, the reverb, until the next step */
    v.rthrow = rnd01() < v.rthrow_p;
    synth_dthrows += v.dthrow;
    synth_rthrows += v.rthrow;
    if (rnd01() < v.burst_amt) {         /* a noise burst: louder with BURST, 20 .. 120 ms, a little different each;
                                          * shorter with a short DECAY (a fifth at most): ticks, with a short envelope */
        float len = (0.02f + 0.1f * rnd01()) * fm_clampf(v.dec_s / 0.4f, 0.2f, 1.0f);
        v.burst = 0.3f + 0.7f * v.burst_amt;
        v.burst_dec = fm_expf(-6.9f / (len * SR));
    }
}

/* ---------------------------------------------------------- the render --- */
void synth_render(int32_t *lr, uint32_t n, float gain)
{
    const patch_t *pt = synth_patch;
    float mod[D_N], peak = synth_peak;
    const float a_ctl = 0.25f;
    uint32_t i;
    if (!pt) {
        for (i = 0; i < 2u * n; i++)
            lr[i] = 0;
        return;
    }
    for (i = 0; i < n; i++) {
        float dt_a, dt_b, dt_s, s_a, s_b, s_s, nz, in_l, in_r, out[2], wet_l, wet_r, x;
        uint32_t c;
        if (v.ctl_n == 0u) {             /* ---- the control step */
            const float dtc = (float)CTL / SR;
            float cut;
            v.ctl_n = CTL;
            control(pt, dtc, mod);
            if (!v.init) {               /* (the first step: no glide from zero) */
                v.init = 1;
                v.note = v.target = synth_root;
                v.cut_oct = (float)pt->p[P_CUTOFF] / 127.0f * 9.8f;
                v.dtime = 0.25f * SR;
            }
            v.pitch_mod = mod[D_PITCH];  /* (taken as it is at a step) */
            v.density = fm_clampf((float)pt->p[P_DENSITY] / 100.0f + mod[D_DENSITY], 0.0f, 1.0f);
            v.burst_amt = fm_clampf((float)pt->p[P_BURST] / 100.0f + mod[D_BURST], 0.0f, 1.0f);
            if (v.note != v.target) {    /* a slide: a straight line, landing on the note exactly */
                float d = v.target - v.note;
                if (v.slide_step == 0.0f || fm_fabsf(d) <= fm_fabsf(v.slide_step))
                    v.note = v.target, v.slide_step = 0.0f;
                else
                    v.note += v.slide_step;
            }
            cut = (float)pt->p[P_CUTOFF] / 127.0f * 9.8f + mod[D_CUTOFF] * 6.0f +
                  (float)pt->p[P_ENVCUT] / 100.0f * 6.0f * v.env;
            v.cut_oct = glide1(v.cut_oct, fm_clampf(cut, 0.0f, 9.8f), a_ctl);
            v.reso = glide1(v.reso, fm_clampf((float)pt->p[P_RESO] / 100.0f + mod[D_RESO], 0.0f, 1.0f), a_ctl);
            v.wave = glide1(v.wave, fm_clampf((float)pt->p[P_WAVE] / 100.0f + mod[D_WAVE], 0.0f, 1.0f), a_ctl);
            v.det = glide1(v.det, fm_clampf((float)pt->p[P_DETUNE] / 100.0f + mod[D_DETUNE], 0.0f, 1.0f), a_ctl);
            x = fm_clampf((float)pt->p[P_NOISE] / 100.0f + mod[D_NOISE], 0.0f, 1.0f);
            v.noise = glide1(v.noise, x * x, a_ctl);
            v.drive = glide1(v.drive, fm_clampf((float)pt->p[P_DRIVE] / 100.0f + mod[D_DRIVE], 0.0f, 1.0f), a_ctl);
            x = fm_clampf((float)pt->p[P_VOLUME] / 100.0f + mod[D_VOLUME], 0.0f, 1.0f);
            v.vol = glide1(v.vol, x * x, a_ctl);
            v.dfb = glide1(v.dfb, fm_clampf((float)pt->p[P_DFB] / 100.0f + mod[D_DFB] * 0.95f, 0.0f, 0.95f), a_ctl);
            v.gap_p = fm_clampf((float)pt->p[P_GAP] / 100.0f + mod[D_GAP], 0.0f, 1.0f);
            v.dthrow_p = fm_clampf((float)pt->p[P_DTHROW] / 100.0f + mod[D_DTHROW], 0.0f, 1.0f);
            v.rthrow_p = fm_clampf((float)pt->p[P_RTHROW] / 100.0f + mod[D_RTHROW], 0.0f, 1.0f);
            v.dsend_base = (float)pt->p[P_DSEND] / 100.0f;
            v.rsend_base = (float)pt->p[P_RSEND] / 100.0f;
            v.rsize = glide1(v.rsize, fm_clampf((float)pt->p[P_RSIZE] / 100.0f + mod[D_RSIZE], 0.0f, 1.0f), a_ctl);
            v.rdamp = glide1(v.rdamp, fm_clampf((float)pt->p[P_RDAMP] / 100.0f + mod[D_RDAMP], 0.0f, 1.0f), a_ctl);
            v.crackle = glide1(v.crackle, fm_clampf((float)pt->p[P_CRACKLE] / 100.0f + mod[D_CRACKLE], 0.0f, 1.0f), a_ctl);
            v.crush = glide1(v.crush, fm_clampf((float)pt->p[P_CRUSH] / 100.0f + mod[D_CRUSH], 0.0f, 1.0f), a_ctl);
            {                            /* the delay's time: a note value at the tempo, halved until it fits */
                float bpm = fm_clampf(synth_bpm, 20.0f, 400.0f);
                float t = DTIME_BEATS[pt->p[P_DTIME] % 12] * 60.0f / bpm * SR;
                while (t > (float)(DLY_N - 4u))
                    t *= 0.5f;
                v.dtime = glide1(v.dtime, t, 0.02f);   /* (a slow glide: a tempo change bends, no clicks) */
            }
            /* the envelope (DRONE: up to 1 and held; STEP: attack, then decay to FLOOR; a step or a key restarts it) */
            {
                float att = ms_of(pt->p[P_ATTACK], 2.0f, 2500.0f) * fm_exp2f(mod[D_ATTACK] * 4.0f) / 1000.0f;
                float dec = ms_of(pt->p[P_DECAY], 10.0f, 1000.0f) * fm_exp2f(mod[D_DECAY] * 4.0f) / 1000.0f;
                v.dec_s = dec;
                float floor = pt->p[P_EMODE] == 1 ? (float)pt->p[P_FLOOR] / 100.0f : 1.0f;
                if (trig_seen != trig_req) {
                    trig_seen = trig_req;
                    v.env_stage = 0;
                    if (!v.kp_exc)           /* (a key: PLUCK plucked too) */
                        v.kp_exc = (uint32_t)v.kp_len;
                }
                if (v.env_stage == 0 || pt->p[P_EMODE] == 0) {
                    v.env += dtc / att;  /* (linear rise) */
                    if (v.env >= 1.0f) {
                        v.env = 1.0f;
                        if (pt->p[P_EMODE] == 1)
                            v.env_stage = 1;
                    }
                } else {
                    v.env = floor + (v.env - floor) * fm_expf(-dtc * 6.9f / dec);   /* (-60 dB in DECAY) */
                }
                synth_env = v.env;
                synth_gate = v.gate;
            }
            v.fade = glide1(v.fade, synth_on ? 1.0f : 0.0f,   /* in 30 ms (a Start's first beat is there), out in 300 */
                            synth_on ? 1.0f - fm_expf(-dtc / 0.03f) : 1.0f - fm_expf(-dtc / 0.3f));
            /* the filters' coefficients (TPT state-variable, Zavalishin): g from the cutoff, k the damping (Q from 0.5
             * to ~16), the input scaled by k / 8 + 0.75 so a resonant peak does not lift the level much (FMLarynx's
             * lesson: steady volume) */
            v.g = fm_tanf(3.14159265f * fm_minf(20.0f * fm_exp2f(v.cut_oct), 0.45f * SR) / SR);
            v.k = 2.0f - 1.94f * v.reso;
            v.a1 = 1.0f / (1.0f + v.g * (v.g + v.k));
            v.comp = 0.75f + 0.125f * v.k;
            synth_pitch = v.note;
            {                            /* the oscillators' steps from the note (it slides a control step at a time) */
                float hz = 440.0f * fm_exp2f((v.note - 69.0f) / 12.0f);
                float cents = v.det * v.det * 60.0f, iv = INTERVAL_SEMI[pt->p[P_INTERVAL] % 5];
                v.dt_a = fm_clampf(hz * fm_exp2f(-cents / 2400.0f) / SR, 0.0f, 0.45f);
                v.dt_b = fm_clampf(hz * fm_exp2f((cents / 2.0f + iv * 100.0f) / 1200.0f) / SR, 0.0f, 0.45f);
                v.dt_s = hz * 0.5f / SR;
            }
            v.g_drv = fm_exp2f(v.drive * 4.0f);   /* drive: up to +24 dB into the saturation, its level made up for */
            v.mk = 1.0f / (1.0f + v.drive * 1.5f);
            if ((uint32_t)pt->p[P_OSC] % OSC_N == OSC_FORMANT) {   /* the vowel: WAVE 0 A .. 1 U, glided between */
                float pos = v.wave * 4.0f;
                uint32_t i0 = (uint32_t)pos;
                float fr = pos - (float)i0;
                if (i0 >= 4u)
                    i0 = 3u, fr = 1.0f;
                for (uint32_t f = 0; f < 2u; f++) {
                    float hz = VOWEL_F[i0][f] + (VOWEL_F[i0 + 1u][f] - VOWEL_F[i0][f]) * fr;
                    v.fm_g[f] = fm_tanf(3.14159265f * hz / SR);
                    v.fm_a[f] = 1.0f / (1.0f + v.fm_g[f] * (v.fm_g[f] + 0.25f));
                }
            }
            {                            /* PLUCK: the string's length (the note's period), its brightness (WAVE) */
                float hz = 440.0f * fm_exp2f((v.note - 69.0f) / 12.0f);
                v.kp_len = fm_clampf(SR / hz, 2.0f, (float)(KP_N - 2u));
                v.kp_damp = 0.15f + 0.8f * v.wave;
            }
            v.crush_q = fm_exp2f(15.0f - 11.0f * v.crush);   /* the crusher: 16 .. 4 bits, held 1 .. 24 frames */
            v.crush_len = 1u + (uint32_t)(v.crush * v.crush * 23.0f);
        }
        v.ctl_n--;
        while (v.step_req) {             /* ---- a step of the clock, at this frame */
            v.step_req--;
            take_step(pt);
        }
        v.gate += ((v.gap ? 0.0f : 1.0f) - v.gate) * 0.0045f;   /* (5 ms: the gap closes and opens softly) */
        v.dsend += ((v.dthrow ? 1.0f : v.dsend_base) - v.dsend) * 0.011f;
        v.rsend += ((v.rthrow ? 1.0f : v.rsend_base) - v.rsend) * 0.011f;
        /* ---- the voice */
        dt_a = v.dt_a, dt_b = v.dt_b, dt_s = v.dt_s;
        {
            uint32_t ot = (uint32_t)pt->p[P_OSC] % 5u;
            s_a = osc_of(ot, v.ph_a, dt_a, ot == OSC_FORMANT ? 0.0f : v.wave, &v.sl_a, v.ss[0]);
            s_b = osc_of(ot, v.ph_b, dt_b, ot == OSC_FORMANT ? 0.0f : v.wave, &v.sl_b, v.ss[1]);
            if (ot == OSC_RING) {        /* A times B: WAVE from A's sine alone to the ring */
                float ring = s_a * (2.0f * v.ph_b - 1.0f);
                s_a = s_a + (1.4f * ring - s_a) * v.wave;
                s_b = s_a;
            } else if (ot == OSC_PLUCK) {   /* the string: read a period back, the loop low-passed, plucked by a step */
                float rd = (float)v.kp_w - v.kp_len, fr, y;
                uint32_t i0, i1;
                if (rd < 0.0f)
                    rd += (float)KP_N;
                i0 = (uint32_t)rd;
                fr = rd - (float)i0;
                i0 %= KP_N;
                i1 = i0 + 1u >= KP_N ? 0u : i0 + 1u;
                y = kp_buf[i0] + (kp_buf[i1] - kp_buf[i0]) * fr;
                v.kp_lp += (y - v.kp_lp) * v.kp_damp;
                kp_buf[v.kp_w] = fm_flush(v.kp_lp * 0.997f) + (v.kp_exc ? (v.kp_exc--, rnd_unit() * 0.9f) : 0.0f);
                v.kp_w = v.kp_w + 1u >= KP_N ? 0u : v.kp_w + 1u;
                s_a = s_b = y * 1.6f;
            }
        }
        s_s = fm_sin_turns(v.ph_s);
        v.ph_a += dt_a;
        if (v.ph_a >= 1.0f)
            v.ph_a -= 1.0f;
        v.ph_b += dt_b;
        if (v.ph_b >= 1.0f)
            v.ph_b -= 1.0f;
        v.ph_s += dt_s;
        if (v.ph_s >= 1.0f)
            v.ph_s -= 1.0f;
        nz = rnd_unit();
        x = (float)pt->p[P_SUB] / 100.0f * s_s + nz * v.noise;
        in_l = 0.5f * (0.75f * s_a + 0.25f * s_b) + 0.5f * x;   /* A to the left, B to the right */
        in_r = 0.5f * (0.25f * s_a + 0.75f * s_b) + 0.5f * x;
        if ((uint32_t)pt->p[P_OSC] % OSC_N == OSC_FORMANT) {   /* two band-passes at the vowel's formants */
            float io[2] = {in_l, in_r};
            for (c = 0; c < 2u; c++) {
                float o = 0.0f;
                for (uint32_t f = 0; f < 2u; f++) {
                    float *st = f ? v.fs2[c] : v.fs1[c], g = v.fm_g[f], a1 = v.fm_a[f];
                    float v3 = io[c] - st[1], v1 = a1 * (st[0] + g * v3), v2 = st[1] + g * v1;
                    st[0] = fm_flush(2.0f * v1 - st[0]);
                    st[1] = fm_flush(2.0f * v2 - st[1]);
                    o += (f ? 0.7f : 1.0f) * v1 * 0.25f;   /* (k 0.25: a band-pass's peak at its own level) */
                }
                io[c] = o * 2.2f;
            }
            in_l = io[0];
            in_r = io[1];
        }
        in_l = sat(in_l * v.g_drv) * v.mk;   /* the drive */
        in_r = sat(in_r * v.g_drv) * v.mk;
        x = v.env * v.vol * v.fade;      /* (the burst after the envelope: its own) */
        {
            float b = 0.0f;
            if (v.burst > 1e-4f) {
                b = rnd_unit() * v.burst * v.vol * v.fade;
                v.burst *= v.burst_dec;
            }
            in_l = in_l * x + b;
            in_r = in_r * x + b;
        }
        /* ---- the filters */
        {
            float g = v.g, k = v.k, a1 = v.a1, ins[2];
            uint32_t type = (uint32_t)pt->p[P_FTYPE] % 3u;
            ins[0] = in_l * v.comp;
            ins[1] = in_r * v.comp;
            for (c = 0; c < 2u; c++) {
                float v3 = ins[c] - v.f2[c], v1 = a1 * (v.f1[c] + g * v3), v2 = v.f2[c] + g * v1;
                v.f1[c] = fm_flush(2.0f * v1 - v.f1[c]);
                v.f2[c] = fm_flush(2.0f * v2 - v.f2[c]);
                out[c] = type == 0u ? v2 : type == 1u ? v1 * k : ins[c] - k * v1 - v2;
            }
        }
        /* ---- the crusher: the sample held 1 .. 24 frames, 16 .. 4 bits */
        if (v.crush > 0.01f) {
            uint32_t hold = v.crush_len;
            float q = v.crush_q;
            if (v.crush_n == 0u) {
                v.crush_n = hold;
                for (c = 0; c < 2u; c++) {
                    float s = out[c] * q;
                    v.crush_hold[c] = (float)(int32_t)(s + (s < 0.0f ? -0.5f : 0.5f)) / q;
                }
            }
            v.crush_n--;
            out[0] = v.crush_hold[0];
            out[1] = v.crush_hold[1];
        }
        out[0] *= v.gate;                /* the gap: the voice, its bursts and crackle; the effects' tails ring on */
        out[1] *= v.gate;
        /* ---- the delay: a cross-fed stereo pair (ping-pong), fed by its send, its time glided */
        {
            float rd = (float)dly_w - v.dtime, fr, dl, dr;
            uint32_t i0, i1;
            if (rd < 0.0f)
                rd += (float)DLY_N;
            i0 = (uint32_t)rd;
            fr = rd - (float)i0;
            i1 = i0 + 1u >= DLY_N ? 0u : i0 + 1u;
            i0 %= DLY_N;
            dl = ((float)dly_l[i0] + ((float)dly_l[i1] - (float)dly_l[i0]) * fr) * (1.0f / 32767.0f);
            dr = ((float)dly_r[i0] + ((float)dly_r[i1] - (float)dly_r[i0]) * fr) * (1.0f / 32767.0f);
            dly_l[dly_w] = (int16_t)(fm_clampf(out[0] * v.dsend + dr * v.dfb, -1.0f, 1.0f) * 32767.0f);
            dly_r[dly_w] = (int16_t)(fm_clampf(out[1] * v.dsend + dl * v.dfb, -1.0f, 1.0f) * 32767.0f);
            dly_w = dly_w + 1u >= DLY_N ? 0u : dly_w + 1u;
            x = (float)pt->p[P_DLEVEL] / 100.0f;
            dl *= x;
            dr *= x;
            wet_l = out[0] + dl;
            wet_r = out[1] + dr;
        }
        /* ---- the reverb: four lines, a Hadamard mix, a lowpass in each loop; fed by its send (the echoes too, at
         * half), its return at LEVEL */
        {
            float fb = 0.70f + 0.27f * v.rsize, damp = 0.05f + 0.85f * v.rdamp;
            float o[4], h[4], len_f = 0.55f + 0.45f * v.rsize;
            float rin = 0.25f * v.rsend * (out[0] + out[1] + 0.5f * (wet_l - out[0] + wet_r - out[1]));
            for (c = 0; c < 4u; c++) {
                uint32_t len = (uint32_t)((float)RV_LEN[c] * len_f), r = rv_w[c] >= len ? rv_w[c] - len : rv_w[c] + RV_MAX - len;
                o[c] = rv_buf[c][r];
            }
            h[0] = 0.5f * (o[0] + o[1] + o[2] + o[3]);
            h[1] = 0.5f * (o[0] - o[1] + o[2] - o[3]);
            h[2] = 0.5f * (o[0] + o[1] - o[2] - o[3]);
            h[3] = 0.5f * (o[0] - o[1] - o[2] + o[3]);
            for (c = 0; c < 4u; c++) {
                rv_lp[c] = fm_flush(rv_lp[c] + (h[c] * fb - rv_lp[c]) * (1.0f - damp));
                rv_buf[c][rv_w[c]] = rv_lp[c] + rin;
                rv_w[c] = rv_w[c] + 1u >= RV_MAX ? 0u : rv_w[c] + 1u;
            }
            x = 1.2f * (float)pt->p[P_RLEVEL] / 100.0f;
            wet_l += (o[0] + o[2]) * x;
            wet_r += (o[1] + o[3]) * x;
        }
        /* ---- out: +6 dB into a soft limit, MASTER */
        wet_l = sat(wet_l * 2.0f);
        wet_r = sat(wet_r * 2.0f);
        x = fm_maxf(fm_fabsf(wet_l), fm_fabsf(wet_r));
        if (x > peak)
            peak = x;
        lr[2u * i] = (int32_t)(wet_l * gain * 8388607.0f);
        lr[2u * i + 1u] = (int32_t)(wet_r * gain * 8388607.0f);
    }
    synth_peak = peak;
}
