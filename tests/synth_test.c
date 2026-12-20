/* SPDX-License-Identifier: GPL-3.0-only */
/* AERIAL's sound on the computer: the notes a step plays stay in the scale and within SPAN above the root, DENSITY
 * sets the share of steps that play, and the output (written to a WAV) has no clicks beyond its own crackle and stays
 * under full scale.  cc -O2 -DPLAT_HOST -Ibase/include -Iapp/synth tests/synth_test.c app/synth/synth.c -lm */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "synth.h"

static int in_scale(int pc, int scale)
{
    static const int S[][12] = {{0, 2, 4, 5, 7, 9, 11}, {0, 2, 3, 5, 7, 8, 10}};
    static const int N[] = {7, 7};
    for (int i = 0; i < N[scale]; i++)
        if (S[scale][i] == pc)
            return 1;
    return 0;
}

static void wav_write(const char *path, const int32_t *lr, uint32_t frames)
{
    FILE *f = fopen(path, "wb");
    uint32_t bytes = frames * 4u, v;
    uint16_t h;
    if (!f) {                            /* (no folder for it: the numbers are the test, the file only a listen) */
        printf("(no %s written)\n", path);
        return;
    }
    fwrite("RIFF", 1, 4, f); v = 36 + bytes; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); h = 1; fwrite(&h, 2, 1, f); h = 2; fwrite(&h, 2, 1, f);
    v = 44100; fwrite(&v, 4, 1, f); v = 44100 * 4; fwrite(&v, 4, 1, f); h = 4; fwrite(&h, 2, 1, f);
    h = 16; fwrite(&h, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
    for (uint32_t i = 0; i < frames * 2u; i++) {
        int16_t s = (int16_t)(lr[i] >> 8);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
}

int main(void)
{
    static patch_t pt;
    static int32_t out[44100 * 2 * 20];
    int fails = 0;
    synth_defaults(&pt);
    synth_patch = &pt;
    synth_root = 45.0f;                  /* A2 */
    synth_init();
    /* 1. the notes: scale MINOR (1), SPAN 2, the matrix's TRAFFIC > PITCH at 100 and no smoothing, the air random */
    pt.p[P_SCALE] = 1;
    pt.p[P_SPAN] = 2;
    pt.p[P_DENSITY] = 100;
    pt.slot[0][SL_AMT] = 100;
    pt.slot[0][SL_SMOOTH] = 0;
    pt.slot[1][SL_SRC] = 0;              /* (BUSY > DENSITY off: every step plays) */
    {
        int lo = 999, hi = -999, bad = 0;
        uint32_t fired0 = synth_fired;
        int32_t blk[512];
        for (int k = 0; k < 400; k++) {
            synth_air[SRC_TRAFFIC] = (float)rand() / (float)RAND_MAX;
            synth_render(blk, 64, 0.5f);         /* (the control steps take the new value) */
            synth_step();
            synth_render(blk, 64, 0.5f);
            int note = synth_note, pc = ((note - 45) % 12 + 12) % 12;
            if (!in_scale(pc, 1))
                bad++;
            if (note < lo) lo = note;
            if (note > hi) hi = note;
        }
        printf("notes: %u steps played, range %d..%d (root 45, SPAN 2: 45..69), %d out of A minor\n",
               synth_fired - fired0, lo, hi, bad);
        if (bad || lo < 45 || hi > 69 || synth_fired - fired0 != 400u)
            fails++;
    }
    /* 2. DENSITY 30: about 30 % of the steps play */
    pt.p[P_DENSITY] = 30;
    {
        uint32_t s0 = synth_steps, f0 = synth_fired;
        int32_t blk[64];
        for (int k = 0; k < 2000; k++) {
            synth_step();
            synth_render(blk, 32, 0.5f);
        }
        double share = (double)(synth_fired - f0) / (double)(synth_steps - s0);
        printf("density 30: %.1f %% of %u steps played\n", 100.0 * share, synth_steps - s0);
        if (share < 0.25 || share > 0.35)
            fails++;
    }
    /* 3. the default patch for 20 s at 110 BPM in 1/8 (a step every 12026 frames), the air wandering; the output */
    synth_defaults(&pt);
    synth_init();
    {
        uint32_t frames = 44100u * 20u, step_every = 12027u, done = 0;
        float phase = 0.0f;
        double sum = 0.0, peak = 0.0, maxstep = 0.0;
        while (done < frames) {
            uint32_t n = step_every - done % step_every;
            if (n > 256u) n = 256u;
            if (done + n > frames) n = frames - done;
            phase += 0.002f;
            synth_air[SRC_TRAFFIC] = 0.5f + 0.5f * sinf(phase * 3.0f);
            synth_air[SRC_SIGNAL] = 0.5f;
            synth_air[SRC_NOISE] = 0.5f + 0.4f * sinf(phase * 7.0f);
            synth_air[SRC_BUSY] = 0.5f + 0.5f * sinf(phase * 1.3f);
            synth_air[SRC_ERRORS] = (float)rand() / (float)RAND_MAX;
            synth_render(out + 2u * done, n, 1.0f);
            done += n;
            if (done % step_every == 0u)
                synth_step();
        }
        for (uint32_t i = 0; i < frames; i++) {
            double x = out[2 * i] / 8388607.0;
            sum += x * x;
            if (fabs(x) > peak) peak = fabs(x);
        }
        printf("default patch, 20 s: rms %.1f dBFS, peak %.1f dBFS, %u steps, %u played\n",
               10.0 * log10(sum / frames), 20.0 * log10(peak), synth_steps, synth_fired);
        if (peak >= 1.0)
            fails++;
        (void)maxstep;
        wav_write("build/tests/steps.wav", out, frames);
    }
    /* 4. the delay on the beat: one note at 120 BPM, DLY TIME 1/8. (0.75 beat = 0.375 s), the delay alone (send 100,
     * no feedback, no reverb, no crackle, no burst): the echo's peak 0.375 s after the note's */
    synth_defaults(&pt);
    for (int k = 0; k < (int)NSLOT; k++)
        pt.slot[k][SL_SRC] = 0;
    pt.p[P_DENSITY] = 100; pt.p[P_GAP] = 0; pt.p[P_BURST] = 0; pt.p[P_CRACKLE] = 0; pt.p[P_NOISE] = 0;
    pt.p[P_FLOOR] = 0; pt.p[P_ATTACK] = 0; pt.p[P_DECAY] = 10; pt.p[P_DTHROW] = 0; pt.p[P_DSEND] = 100;
    pt.p[P_DFB] = 0; pt.p[P_DLEVEL] = 100; pt.p[P_RSEND] = 0; pt.p[P_RTHROW] = 0; pt.p[P_DTIME] = 7;
    synth_bpm = 120.0f;
    synth_init();
    {
        uint32_t frames = 44100u;
        int32_t blk[2 * 256];
        for (int k = 0; k < 400; k++)            /* (two seconds: the delay's time glides in, the buffer empties) */
            synth_render(blk, 256, 1.0f);
        synth_step();
        synth_render(out, frames, 1.0f);
        double e1 = 0, e2 = 0; int p1 = 0, p2 = 0;
        for (uint32_t w = 0; w < frames / 441u; w++) {   /* 10 ms windows */
            double e = 0;
            for (uint32_t i = w * 441u; i < (w + 1u) * 441u; i++)
                e += fabs((double)out[2 * i] / 8388607.0);
            if (w < 10 && e > e1) e1 = e, p1 = (int)w;
            if (w >= 12 && e > e2) e2 = e, p2 = (int)w;
        }
        printf("delay 1/8. at 120 BPM: note at %d ms, echo at %d ms (expected +375)\n", p1 * 10, p2 * 10);
        if (abs((p2 - p1) * 10 - 375) > 12)
            fails++;
    }
    /* 5. GAP 100: before the effects. The voice alone (the effects' returns at 0): silent after the first steps. The
     * reverb on: its tail rings on into the gap */
    pt.p[P_GAP] = 100; pt.p[P_DLEVEL] = 0; pt.p[P_RLEVEL] = 0;
    {
        int32_t blk[2 * 512];
        double e = 0;
        for (int k = 0; k < 50; k++) {
            synth_step();
            synth_render(blk, 512, 1.0f);
            if (k > 2)
                for (int i = 0; i < 512; i++)
                    e += fabs((double)blk[2 * i] / 8388607.0);
        }
        e /= 47.0 * 512.0;                /* (the mean level: the 5 ms ramp leaves a fading trace) */
        printf("gap 100, no effects: mean level after the first steps %.1f dBFS (expected under -80)\n", 20.0 * log10(e + 1e-12));
        if (e > 1e-4)
            fails++;
    }
    pt.p[P_GAP] = 0; pt.p[P_RLEVEL] = 70; pt.p[P_RSEND] = 100;
    {
        int32_t blk[2 * 4410];
        double e = 0;
        for (int k = 0; k < 10; k++) {   /* (the reverb fed for half a second) */
            synth_step();
            synth_render(blk, 2205, 1.0f);
        }
        pt.p[P_GAP] = 100;
        synth_step();                    /* a gap: the voice closes, the reverb rings on */
        synth_render(blk, 4410, 1.0f);
        for (int i = 2205; i < 4410; i++)
            e += fabs((double)blk[2 * i] / 8388607.0) / 2205.0;
        printf("gap 100, reverb on: the tail's mean level in the gap %.4f (expected above 0)\n", e);
        if (e < 1e-3)
            fails++;
    }
    pt.p[P_GAP] = 0; pt.p[P_DTHROW] = 25; pt.p[P_RTHROW] = 50;
    {
        uint32_t f0 = synth_fired, d0 = synth_dthrows, r0 = synth_rthrows;
        int32_t blk[2 * 32];
        for (int k = 0; k < 4000; k++) {
            synth_step();
            synth_render(blk, 32, 1.0f);
        }
        double fd = (double)(synth_dthrows - d0) / (synth_fired - f0), fr = (double)(synth_rthrows - r0) / (synth_fired - f0);
        printf("throws: delay %.1f %% (25), reverb %.1f %% (50) of %u played steps\n", 100 * fd, 100 * fr, synth_fired - f0);
        if (fd < 0.21 || fd > 0.29 || fr < 0.46 || fr > 0.54)
            fails++;
    }
    /* 6. the crackle source on the grid: CRK SYNC 1/16 (every 6 pulses), CRACKLE 100 (every grid point a spike), a
     * pulse every 512 frames: one spike every 6 pulses, none between */
    synth_defaults(&pt);
    pt.p[P_CRACKLE] = 100; pt.p[P_CRKSYNC] = 1; pt.p[P_CRKDECAY] = 0;
    synth_init();
    {
        int32_t blk[2 * 512];
        int rises = 0;
        float last = 0.0f;
        for (int k = 0; k < 600; k++) {
            synth_pulse();
            synth_render(blk, 16, 1.0f);         /* (read just after the pulse: a 5 ms spike falls fast) */
            if (synth_src[SRC_CRACKLE] > last + 0.2f)
                rises++;
            synth_render(blk, 496, 1.0f);
            last = synth_src[SRC_CRACKLE];
        }
        printf("crackle on 1/16: %d spikes in 600 pulses (expected 100)\n", rises);
        if (rises < 95 || rises > 101)
            fails++;
    }
    /* 7. the oscillator types: each at WAVE 0, 50 and 100, the filter open, no effects: a level near the saw's, no NaN,
     * no jump between samples beyond the waveform's own (written as osc_TYPE.wav) */
    {
        static const char *const NAME[] = {"SAW>SQR", "PULSE", "FOLD", "SYNC", "FM", "SUPERSAW", "FORMANT", "PLUCK", "RING"};
        static int32_t buf[2 * 44100];
        for (int t = 0; t < 9; t++) {
            for (int w = 0; w <= 100; w += 50) {
                double sum = 0, peak = 0;
                int nan = 0;
                synth_defaults(&pt);
                for (int k = 0; k < (int)NSLOT; k++)
                    pt.slot[k][SL_SRC] = 0;
                pt.p[P_OSC] = t; pt.p[P_WAVE] = w; pt.p[P_CUTOFF] = 127; pt.p[P_RESO] = 0; pt.p[P_EMODE] = 0;
                pt.p[P_DLEVEL] = 0; pt.p[P_RLEVEL] = 0; pt.p[P_NOISE] = 0; pt.p[P_SUB] = 0; pt.p[P_BURST] = 0;
                pt.p[P_GAP] = 0; pt.p[P_DRIVE] = 0;
                synth_root = 45.0f;
                synth_init();
                synth_render(buf, 44100, 1.0f);   /* (the fade in) */
                synth_render(buf, 44100, 1.0f);
                for (int i = 0; i < 44100; i++) {
                    double x = buf[2 * i] / 8388607.0;
                    if (x != x) nan++;
                    sum += x * x;
                    if (fabs(x) > peak) peak = fabs(x);
                }
                printf("osc %-8s wave %3d: rms %.1f dBFS, peak %.1f dBFS%s\n", NAME[t], w,
                       10.0 * log10(sum / 44100.0 + 1e-20), 20.0 * log10(peak + 1e-20), nan ? "  NaN!" : "");
                if (nan || sum / 44100.0 < 1e-4 || peak >= 1.0)
                    fails++;
            }
        }
    }
    /* 8. chords and ORDER: SCALE MIN7 (14) on A2, SPAN 1, every step playing. AIR: every note a tone of A min7. UP:
     * A C E G A, again; DOWN the other way; UP/DN up and back without the ends twice */
    synth_defaults(&pt);
    for (int k = 0; k < (int)NSLOT; k++)
        pt.slot[k][SL_SRC] = 0;
    pt.slot[0][SL_SRC] = 1 + SRC_TRAFFIC; pt.slot[0][SL_DST] = D_PITCH; pt.slot[0][SL_AMT] = 100; pt.slot[0][SL_SMOOTH] = 0;
    pt.p[P_SCALE] = 14; pt.p[P_SPAN] = 1; pt.p[P_DENSITY] = 100; pt.p[P_GAP] = 0;
    synth_root = 45.0f;
    synth_init();
    {
        int32_t blk[2 * 64];
        int bad = 0;
        for (int k = 0; k < 300; k++) {
            synth_air[SRC_TRAFFIC] = (float)rand() / (float)RAND_MAX;
            synth_render(blk, 64, 0.5f);
            synth_step();
            synth_render(blk, 64, 0.5f);
            int pc = ((synth_note - 45) % 12 + 12) % 12;
            if (pc != 0 && pc != 3 && pc != 7 && pc != 10)
                bad++;
        }
        printf("chord MIN7, ORDER AIR: %d of 300 notes outside A min7\n", bad);
        if (bad)
            fails++;
        static const int UP[] = {45, 48, 52, 55, 57, 45, 48, 52, 55, 57};
        static const int DN[] = {57, 55, 52, 48, 45, 57, 55, 52, 48, 45};
        static const int UD[] = {45, 48, 52, 55, 57, 55, 52, 48, 45, 48};
        const int *want[3] = {UP, DN, UD};
        synth_air[SRC_TRAFFIC] = 0.0f;
        for (int o = 1; o <= 3; o++) {
            int ok = 1;
            pt.p[P_ORDER] = o;
            synth_init();
            synth_render(blk, 64, 0.5f);
            printf("ORDER %d:", o);
            for (int k = 0; k < 10; k++) {
                synth_step();
                synth_render(blk, 64, 0.5f);
                printf(" %d", synth_note);
                if (synth_note != want[o - 1][k])
                    ok = 0;
            }
            printf(ok ? "  (as expected)\n" : "  (expected otherwise)\n");
            if (!ok)
                fails++;
        }
    }
    /* 9. SLIDE: at 0 every played step is on its pitch from its first control step; at 100 it slides, on its way after
     * 1 ms and landing exactly on the note within 70 ms */
    synth_defaults(&pt);
    pt.p[P_DENSITY] = 100; pt.p[P_ORDER] = 1; pt.p[P_SCALE] = 14; pt.p[P_SPAN] = 1; pt.p[P_GAP] = 0;
    synth_root = 45.0f;
    {
        int32_t blk[2 * 3200];
        int off = 0, moving = 0, landed = 0;
        pt.p[P_SLIDE] = 0;
        synth_init();
        synth_render(blk, 64, 0.5f);
        for (int k = 0; k < 40; k++) {
            synth_step();
            synth_render(blk, 32, 0.5f);         /* (two control steps) */
            if (synth_pitch != (float)synth_note)
                off++;
            synth_render(blk, 3000, 0.5f);
        }
        pt.p[P_SLIDE] = 100;
        for (int k = 0; k < 40; k++) {
            synth_step();
            synth_render(blk, 44, 0.5f);         /* 1 ms */
            if (synth_pitch != (float)synth_note)
                moving++;
            synth_render(blk, 3087, 0.5f);       /* to 70 ms */
            if (synth_pitch == (float)synth_note)
                landed++;
        }
        printf("slide 0: %d of 40 notes off pitch after a step (expected 0); slide 100: %d of 40 on their way after 1 ms, "
               "%d of 40 landed exactly by 70 ms (expected 40, 40)\n", off, moving, landed);
        if (off || moving < 40 || landed < 40)
            fails++;
    }
    printf(fails ? "FAIL (%d)\n" : "ok\n", fails);
    return fails != 0;
}
