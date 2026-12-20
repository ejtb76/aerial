/* SPDX-License-Identifier: GPL-3.0-only */
/* AERIAL's sound: a voice (two oscillators, a sub, noise, drive, a resonant state-variable filter, an envelope) that
 * steps through a scale on a clock, rhythmic noise bursts, a crusher and gaps for the raw edges, crackle as a source, a delay in
 * time with the clock and a reverb, each fed by a send and by throws (a step sent whole), and the mod matrix that lets
 * the air's readings move it all. Compiled apart at -O2 (fm1.toml o2); the app
 * gives it the patch, the root note, the sources and the clock's steps, and calls synth_render from the audio
 * interrupt. Single-precision float throughout (the FM-1 has an FPU). */
#pragma once
#include <stdint.h>

/* the patch's parameters, each an integer in its own range (synth.c P_INFO: name, range, default) */
enum {
    P_DIV, P_DENSITY, P_SCALE, P_SPAN, P_BURST, P_SLIDE, P_TEMPO, P_GAP,
    P_OSC, P_WAVE, P_DETUNE, P_INTERVAL, P_SUB, P_NOISE, P_CRACKLE, P_CRUSH, P_VOLUME,
    P_CUTOFF, P_RESO, P_FTYPE, P_DRIVE, P_ENVCUT,
    P_EMODE, P_ATTACK, P_DECAY, P_FLOOR,
    P_DTIME, P_DFB, P_DTHROW, P_DSEND, P_DLEVEL,
    P_RSIZE, P_RDAMP, P_RTHROW, P_RSEND, P_RLEVEL,
    P_CHANNEL, P_LFORATE, P_RANGE, P_CRKDECAY, P_CRKSYNC,
    P_ORDER,                             /* (added last: a patch saved before it is read with ORDER at AIR) */
    P_N
};
/* the sources: five readings of the air (the app's, conditioned to 0..1), and three of the synth's own: an LFO, random
 * steps, and crackle (sparse spikes that fall away, free or on the clock's grid) */
enum { SRC_TRAFFIC, SRC_SIGNAL, SRC_NOISE, SRC_BUSY, SRC_ERRORS, SRC_LFO, SRC_RANDOM, SRC_CRACKLE, SRC_N };
#define SRC_AIR 5u                          /* the first five are the air's */
/* the destinations */
enum { D_PITCH, D_DENSITY, D_GAP, D_BURST, D_CRACKLE, D_CRUSH, D_CUTOFF, D_RESO, D_WAVE, D_DETUNE, D_NOISE,
       D_DRIVE, D_ATTACK, D_DECAY, D_DTHROW, D_DFB, D_RTHROW, D_RSIZE, D_RDAMP, D_VOLUME, D_DIV, D_N };
/* (D_DIV: the step's division moved up to 4 places along DIV's order by speed: the app's clock takes it) */
#define NSLOT 8u
enum { SL_SRC, SL_DST, SL_AMT, SL_SMOOTH, SL_N };   /* a slot: source (0 off, 1 + S_*), destination, amount -100..100,
                                                    * smoothing 0..100 */

typedef struct {
    int16_t p[P_N];
    int16_t slot[NSLOT][SL_N];
} patch_t;

typedef struct {
    const char *name;
    int16_t lo, hi, def;
    const char *const *names;            /* a list's names (lo .. hi), or 0 for a number */
} pinfo_t;
extern const pinfo_t P_INFO[P_N];
extern const char *const SRC_NAME[SRC_N + 1];   /* OFF, then the sources */
extern const char *const DST_NAME[D_N];
extern const uint8_t DIV_PULSES[];       /* P_DIV's pulses a step (24 a quarter note) */

#define P_N_V5 (P_N - 1)                 /* the parameters a version 5 patch has (before ORDER) */
void synth_defaults(patch_t *pt);
/* the dice (dice.c): dice(n) gives 0 .. n-1. A parameter within its bounds (1 thrown, 0 never thrown: the tempo,
 * the scale, the levels ...), the matrix's eight slots, the keys' octave (-2 .. +2) */
typedef uint32_t (*synth_dice_fn)(uint32_t n);
void synth_dice_begin(synth_dice_fn dice);   /* a throw's start: its character (TONAL two in three, RADIO: noise ticks) */
int synth_dice_character(void);          /* 0 TONAL, 1 RADIO */
int synth_dice_param(patch_t *pt, int p, synth_dice_fn dice);
void synth_dice_matrix(patch_t *pt, synth_dice_fn dice);
int synth_dice_octave(int note, synth_dice_fn dice);   /* note: the root at octave 0 */        /* a new patch: the parameters' defaults and a matrix that moves */
void synth_init(void);
/* audio interrupt: n stereo frames (24-bit, as the platform's), gain the MASTER's (0..1). May be called for parts of
 * a block: the app renders up to a clock step, calls synth_step, renders on */
void synth_render(int32_t *lr, uint32_t n, float gain);
void synth_step(void);                   /* audio interrupt: a step of the clock, at the frame rendered next */
void synth_pulse(void);                  /* audio interrupt: a pulse of the clock (24 a quarter note): crackle's grid */

/* the app's side (main loop and tick): what the next blocks play */
extern const patch_t *volatile synth_patch;
extern volatile float synth_air[SRC_AIR];  /* the air's readings, 0..1 */
extern volatile float synth_root;        /* the root, a MIDI note: the scale's tonic and its lowest note */
extern volatile float synth_bpm;         /* the tempo the steps run at (ours, or a MIDI clock's): the delay's time */
extern volatile uint8_t synth_on;        /* PLAY: the voice sounds (it fades in and out) */
void synth_trigger(void);                /* a key or a note: the envelope from its start */

/* what the screen shows (written by the render) */
extern volatile float synth_src[SRC_N];    /* every source as the matrix takes it, 0..1 */
extern volatile float synth_mod[D_N];    /* each destination's modulation, the slots summed (-1..1 a full one) */
extern volatile float synth_slot_out[NSLOT];   /* each slot's share, amount and smoothing applied */
extern volatile float synth_env;         /* the envelope, 0..1 */
extern volatile float synth_gate;        /* the gap's gate: 0 while a step is silent, 1 open */
extern volatile float synth_peak;        /* the output's peak since the app last cleared it (0..1 full scale) */
extern volatile int16_t synth_note;      /* the note the voice is on (quantized), a MIDI note */
extern volatile float synth_pitch;       /* the pitch sounding now (a MIDI note, fractions while it slides) */
extern volatile uint32_t synth_steps, synth_fired;   /* the clock's steps, and those that played */
extern volatile uint32_t synth_gaps, synth_dthrows, synth_rthrows;   /* steps silenced; thrown to the delay, the reverb */
