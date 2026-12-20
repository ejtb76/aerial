/* SPDX-License-Identifier: GPL-3.0-only */
/* What AERIAL's dice sound like, over many throws: each throw as ARP on the landing page makes it (every parameter
 * that is thrown, the matrix, the octave), played for 4 s at a tempo with an air that wanders, measured:
 *   bright  the share of the output's energy above 3 kHz (a 2-pole high-pass): shrill when it is high
 *   notes   the notes played a second (the steps that played)
 *   pitch   the mean note sounding (MIDI)
 *   rms     the level
 *   cc -O2 -DPLAT_HOST -Ibase/include -Iapp/synth tests/dice_test.c app/synth/synth.c app/synth/dice.c -lm
 *   build/dice_test [THROWS] [BPM ...]                     (defaults: 200 throws at 110 and 150)
 * It fails (exit 1) when over 10 % of the throws at a tempo are shrill or over 5 % busy (more than 6 notes a second):
 * the bounds dice.c keeps, guarded (tests/run_tests.sh). */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "synth.h"

static uint32_t rs = 0x2468ACE1u;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static uint32_t dice(uint32_t n) { return n ? rnd() % n : 0u; }
static float frand(void) { return (float)(rnd() >> 8) / 16777216.0f; }

/* the app's clock (app.c on_pulse): DIV moved by the matrix along the divisions by speed */
static const uint8_t DIV_BY_SPEED[8] = {0, 1, 2, 3, 6, 4, 7, 5};
static const uint8_t DIV_SPEED[8] = {0, 1, 2, 3, 5, 7, 4, 6};

static int cmpf(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return x < y ? -1 : x > y; }

int main(int argc, char **argv)
{
    static patch_t pt;
    static int32_t buf[2 * 256];
    int throws = argc > 1 ? atoi(argv[1]) : 200, nb = argc > 2 ? argc - 2 : 2;
    int want_ch = getenv("DICE_CHAR") ? atoi(getenv("DICE_CHAR")) : -1;   /* 0 TONAL, 1 RADIO, unset: as thrown */
    float bpms[8] = {110.0f, 150.0f};
    for (int i = 0; i < nb && argc > 2; i++)
        bpms[i] = (float)atof(argv[2 + i]);
    int fails = 0;
    for (int b = 0; b < nb; b++) {
        float *bright = malloc(sizeof(float) * throws), *notes = malloc(sizeof(float) * throws);
        float *pitch = malloc(sizeof(float) * throws), *lvl = malloc(sizeof(float) * throws);
        float *ticks = malloc(sizeof(float) * throws), *pk = malloc(sizeof(float) * throws);
        float bpm = bpms[b], frames_per_pulse = 44100.0f * 60.0f / bpm / 24.0f;
        int shrill = 0, busy = 0;
        for (int t = 0; t < throws; t++) {
            int oct;
            uint32_t pulse_n = 0, f0;
            float acc = 0.0f, air[SRC_AIR], hx1 = 0, hx2 = 0, hy1 = 0, hy2 = 0;
            double e_all = 0, e_hi = 0, psum = 0, w_e = 0, avg = 0;
            int w_n = 0, onsets = 0, armed = 1;
            double peak = 0;
            long pn = 0;
            synth_defaults(&pt);
            synth_dice_begin(dice);
            if (want_ch >= 0)                    /* (DICE_CHAR: only throws of that character are measured) */
                while (synth_dice_character() != want_ch)
                    synth_dice_begin(dice);
            for (int p = 0; p < P_N; p++)
                (void)synth_dice_param(&pt, p, dice);
            synth_dice_matrix(&pt, dice);
            oct = synth_dice_octave(45, dice);   /* (key A: A2 at octave 0, as the default) */
            synth_patch = &pt;
            synth_bpm = bpm;
            synth_root = 45.0f + 12.0f * (float)oct;   /* (key A, as the default, at the octave thrown) */
            synth_on = 1;
            synth_init();
            for (int k = 0; k < (int)SRC_AIR; k++)
                air[k] = frand();
            f0 = 0;
            /* the 2-pole high-pass at 3 kHz (RBJ), for "bright" */
            const double w0 = 2.0 * 3.14159265 * 3000.0 / 44100.0, al = sin(w0) / (2.0 * 0.7071), cw = cos(w0);
            const double b0 = (1 + cw) / 2 / (1 + al), b1 = -(1 + cw) / (1 + al), b2 = b0, a1 = -2 * cw / (1 + al),
                         a2 = (1 - al) / (1 + al);
            for (int blk = 0; blk < 5 * 44100 / 256; blk++) {
                for (int k = 0; k < (int)SRC_AIR; k++) {   /* the air: wandering, now and then a jump */
                    air[k] += (frand() - 0.5f) * 0.06f;
                    if (frand() < 0.004f)
                        air[k] = frand();
                    air[k] = air[k] < 0.0f ? 0.0f : air[k] > 1.0f ? 1.0f : air[k];
                    synth_air[k] = air[k];
                }
                for (int i = 0; i < 256; i++) {           /* the clock: pulses, a step every DIV (moved) */
                    acc += 1.0f;
                    if (acc >= frames_per_pulse) {
                        int r = (int)DIV_SPEED[pt.p[P_DIV] % 8] + (int)lroundf(synth_mod[D_DIV] * 4.0f);
                        uint32_t per = DIV_PULSES[DIV_BY_SPEED[r < 0 ? 0 : r > 7 ? 7 : r]];
                        acc -= frames_per_pulse;
                        synth_pulse();
                        if (pulse_n % per == 0u)
                            synth_step();
                        pulse_n = (pulse_n + 1u) % 288u;
                    }
                    synth_render(buf, 1, 1.0f);
                    if (blk >= 44100 / 256) {           /* (the first second: settling, not measured) */
                        double x = buf[0] / 8388607.0, y = b0 * x + b1 * hx1 + b2 * hx2 - a1 * hy1 - a2 * hy2;
                        hx2 = hx1, hx1 = x, hy2 = hy1, hy1 = y;
                        e_all += x * x;
                        e_hi += y * y;
                        w_e += x * x;
                        if (fabs(x) > peak)
                            peak = fabs(x);
                        if (++w_n == 220) {      /* a 5 ms window: a tick when it stands out of the last ~50 ms */
                            if (w_e > 4.0 * avg + 1e-7 && armed)
                                onsets++, armed = 0;
                            else if (w_e < 2.0 * avg)
                                armed = 1;
                            avg += (w_e - avg) * 0.1;
                            w_e = 0, w_n = 0;
                        }
                    }
                }
                if (blk == 44100 / 256)
                    f0 = synth_fired;
                if (blk >= 44100 / 256) {
                    psum += synth_pitch;
                    pn++;
                }
            }
            bright[t] = (float)(e_all > 0 ? 100.0 * e_hi / e_all : 0.0);
            notes[t] = (float)(synth_fired - f0) / 4.0f;
            ticks[t] = (float)onsets / 4.0f;
            pk[t] = (float)(20.0 * log10(peak + 1e-9));
            pitch[t] = (float)(psum / (pn ? pn : 1));
            lvl[t] = (float)(10.0 * log10(e_all / (4.0 * 44100.0) + 1e-12));
            if (getenv("DICE_CSV")) {            /* each throw: its parameters, its matrix's main pulls, what it measured */
                float mcut = 0, mreso = 0, mwave = 0, mdrive = 0, mcrush = 0, mpitch = 0;
                for (int k = 0; k < (int)NSLOT; k++) {
                    float a = pt.slot[k][SL_SRC] ? pt.slot[k][SL_AMT] / 100.0f : 0.0f;
                    switch (pt.slot[k][SL_DST]) {
                    case D_CUTOFF: mcut += a; break;
                    case D_RESO: mreso += a; break;
                    case D_WAVE: mwave += a; break;
                    case D_DRIVE: mdrive += a; break;
                    case D_CRUSH: mcrush += a; break;
                    case D_PITCH: mpitch += a; break;
                    }
                }
                printf("CSV,%.0f,%.2f,%.2f,%.1f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f\n", bpm, bright[t],
                       notes[t], pitch[t], oct, pt.p[P_OSC], pt.p[P_WAVE], pt.p[P_CUTOFF], pt.p[P_RESO], pt.p[P_FTYPE],
                       pt.p[P_DRIVE], pt.p[P_CRUSH], pt.p[P_NOISE], pt.p[P_ENVCUT], pt.p[P_SPAN], pt.p[P_DIV], mcut, mreso,
                       mwave, mdrive, mcrush, mpitch);
            }
            shrill += bright[t] > 15.0f;
            busy += notes[t] > 6.0f;
        }
        qsort(bright, throws, sizeof(float), cmpf);
        qsort(notes, throws, sizeof(float), cmpf);
        qsort(pitch, throws, sizeof(float), cmpf);
        qsort(lvl, throws, sizeof(float), cmpf);
        qsort(ticks, throws, sizeof(float), cmpf);
        qsort(pk, throws, sizeof(float), cmpf);
        printf("%3.0f BPM, %d throws: bright median %4.1f %% (90th %4.1f), shrill (>15 %%) %3d %%; notes/s median %4.1f "
               "(90th %4.1f), busy (>6/s) %3d %%; pitch median %4.1f (10th %4.1f, 90th %4.1f); rms median %5.1f dBFS\n",
               bpm, throws, bright[throws / 2], bright[throws * 9 / 10], 100 * shrill / throws, notes[throws / 2],
               notes[throws * 9 / 10], 100 * busy / throws, pitch[throws / 2], pitch[throws / 10], pitch[throws * 9 / 10],
               lvl[throws / 2]);
        printf("         peak median %5.1f dBFS; ticks/s median %4.1f (10th %4.1f, 90th %4.1f)\n", pk[throws / 2], ticks[throws / 2], ticks[throws / 10],
               ticks[throws * 9 / 10]);
        if (want_ch != 1 && (100 * shrill > 10 * throws || 100 * busy > 5 * throws))
            fails++;                             /* (TONAL's bounds; RADIO is busy and bright on purpose) */
    }
    printf(fails ? "FAIL: too shrill or too busy\n" : "ok\n");
    return fails != 0;
}
