/* SPDX-License-Identifier: GPL-3.0-only */
/* AERIAL's dice (ARP): a parameter, the matrix, the octave thrown, within bounds that keep the result musical, and
 * ambient by and large. In the sound's unit (not the app's) so the computer's tests can throw them too
 * (tests/dice_test.c: what the throws sound like, over hundreds of them). The random numbers are the caller's: dice(n)
 * is 0 .. n-1.
 *
 * The bounds come from measuring (tests/dice_test.c, 400 throws, 2026-12-20): what made a throw shrill (over 15 % of
 * its energy above 3 kHz: 43 % of the throws) was the filter's type above all (low-pass 7 %, band 47 %, high 73 %),
 * then ENV>CUT high, the cutoff high, the matrix opening the filter, high notes, and RING, FM and SYNC; resonance,
 * drive and the crusher barely. So: low-pass mostly, never high-pass; the cutoff, ENV>CUT and the matrix's pulls on the
 * filter kept moderate; lower octaves likelier; the harsh oscillators rarer; longer envelopes, a drone beneath, more
 * and darker space. And the steps' division by the tempo: 1.5 .. 5 steps a second likeliest, so a fast tempo gets a
 * slower division rather than a flurry. Measured after (400 throws): shrill 3 to 4 %, none over 6 notes a second.
 *
 * That took the rhythmic noise ticks away too, which suited what AERIAL does (the radio's crackle). So a throw has a
 * character: TONAL (two in three), the bounds above; or RADIO: many short noise bursts, a ticking envelope, noise in
 * the voice, a band-pass likelier, some resonance and crush, the crackle on its grid, and the matrix on the bursts,
 * the crackle, the crusher, the noise, the gaps and the filter. Its VOLUME is thrown high (85 .. 100) and a soft
 * floor kept beneath the ticks: short ticks with silence between are far quieter than a held tone (measured 18 dB),
 * and a throw from one character to the other should not fall away. */
#include "synth.h"

static int32_t dice_in(synth_dice_fn dice, int32_t lo, int32_t hi) { return lo + (int32_t)dice((uint32_t)(hi - lo + 1)); }

/* each parameter's throw: lo .. hi; {0, 0}: never thrown (the tempo, the scale, the levels, the channel, ...) */
enum { CH_TONAL, CH_RADIO };
static uint8_t ch;                       /* the throw's character (synth_dice_begin) */
static const int16_t DICE[P_N][2] = {    /* TONAL */
    [P_DIV] = {0, 7}, [P_DENSITY] = {35, 95}, [P_SPAN] = {1, 3}, [P_ORDER] = {0, 3}, [P_BURST] = {0, 50}, [P_GAP] = {0, 25},
    [P_SLIDE] = {0, 30},
    [P_OSC] = {0, 8}, [P_WAVE] = {0, 100}, [P_DETUNE] = {0, 35}, [P_INTERVAL] = {0, 4}, [P_SUB] = {20, 80},
    [P_NOISE] = {0, 25}, [P_CRUSH] = {0, 30},
    [P_CUTOFF] = {35, 90}, [P_RESO] = {0, 70}, [P_FTYPE] = {0, 1}, [P_DRIVE] = {0, 45}, [P_ENVCUT] = {-20, 40},
    [P_EMODE] = {0, 1}, [P_ATTACK] = {10, 80}, [P_DECAY] = {40, 95}, [P_FLOOR] = {10, 60},
    [P_DTIME] = {0, 11}, [P_DFB] = {20, 75}, [P_DTHROW] = {0, 50}, [P_DSEND] = {0, 30},
    [P_RSIZE] = {50, 100}, [P_RDAMP] = {30, 90}, [P_RTHROW] = {0, 60}, [P_RSEND] = {10, 50},
    [P_LFORATE] = {0, 100}, [P_CRACKLE] = {0, 70}, [P_CRKDECAY] = {0, 100}, [P_CRKSYNC] = {0, 2},
};
static const int16_t DICE_RADIO[P_N][2] = {
    [P_DIV] = {0, 7}, [P_DENSITY] = {40, 95}, [P_SPAN] = {1, 2}, [P_ORDER] = {0, 3}, [P_BURST] = {55, 100},
    [P_GAP] = {0, 35}, [P_SLIDE] = {0, 15},
    [P_OSC] = {0, 8}, [P_WAVE] = {0, 100}, [P_DETUNE] = {0, 35}, [P_INTERVAL] = {0, 4}, [P_SUB] = {0, 40},
    [P_NOISE] = {25, 70}, [P_CRUSH] = {10, 60}, [P_VOLUME] = {85, 100},
    [P_CUTOFF] = {50, 95}, [P_RESO] = {15, 70}, [P_FTYPE] = {0, 1}, [P_DRIVE] = {10, 60}, [P_ENVCUT] = {0, 50},
    [P_EMODE] = {1, 1}, [P_ATTACK] = {0, 10}, [P_DECAY] = {10, 55}, [P_FLOOR] = {5, 25},
    [P_DTIME] = {0, 11}, [P_DFB] = {10, 60}, [P_DTHROW] = {0, 60}, [P_DSEND] = {0, 30},
    [P_RSIZE] = {30, 90}, [P_RDAMP] = {20, 80}, [P_RTHROW] = {0, 60}, [P_RSEND] = {0, 40},
    [P_LFORATE] = {20, 100}, [P_CRACKLE] = {30, 90}, [P_CRKDECAY] = {0, 50}, [P_CRKSYNC] = {1, 2},
};

void synth_dice_begin(synth_dice_fn dice) { ch = dice(3) == 0u ? CH_RADIO : CH_TONAL; }   /* (one in three RADIO) */
int synth_dice_character(void) { return ch; }

/* a choice among n by weight (w: n weights, not all 0) */
static uint32_t pick(synth_dice_fn dice, const uint8_t *w, uint32_t n)
{
    uint32_t sum = 0, i, r;
    for (i = 0; i < n; i++)
        sum += w[i];
    r = dice(sum);
    for (i = 0; i < n; i++) {
        if (r < w[i])
            return i;
        r -= w[i];
    }
    return n - 1u;
}

/* the oscillator's type: SAW>SQR PULSE FOLD SYNC FM SUPERSAW FORMANT PLUCK RING, the warm ones likelier */
static const uint8_t OSC_W[9] = {15, 10, 15, 5, 7, 15, 12, 15, 4};
static const uint8_t SPAN_W[3] = {4, 4, 1};    /* 1, 2, 3 octaves */
static const uint8_t FTYPE_W[2] = {4, 1};      /* low-pass four times in five, band-pass the rest; never high-pass */
static const uint8_t FTYPE_W_RADIO[2] = {2, 3};   /* RADIO: band-pass likelier (the radio's thin ticks) */

/* the division by the tempo the steps run at (synth_bpm): each division's steps a second, weighted 3 from 1.5 to 5 a
 * second, 1 from 0.7 to 1.5 and from 5 to 7, 0 beyond (unless none is left) */
static int dice_div(synth_dice_fn dice)
{
    uint8_t w[8];
    uint32_t i, any = 0;
    float beat = 60.0f / (synth_bpm > 20.0f ? synth_bpm : 20.0f);
    for (i = 0; i < 8u; i++) {
        float rate = 24.0f / (float)DIV_PULSES[i] / beat;
        if (ch == CH_RADIO)              /* (ticks: faster, 2 .. 8 steps a second likeliest) */
            w[i] = (uint8_t)(rate >= 2.0f && rate <= 8.0f ? 3 : rate >= 1.0f && rate <= 12.0f ? 1 : 0);
        else
            w[i] = (uint8_t)(rate >= 1.5f && rate <= 5.0f ? 3 : rate >= 0.7f && rate <= 7.0f ? 1 : 0);
        any += w[i];
    }
    if (!any)
        w[0] = 1;
    return (int)pick(dice, w, 8u);
}

int synth_dice_param(patch_t *pt, int p, synth_dice_fn dice)
{
    const int16_t(*B)[2] = ch == CH_RADIO ? DICE_RADIO : DICE;
    if (p < 0 || p >= P_N || (!B[p][0] && !B[p][1]))
        return 0;
    if (p == P_DIV)
        pt->p[p] = (int16_t)dice_div(dice);
    else if (p == P_OSC)
        pt->p[p] = (int16_t)pick(dice, OSC_W, 9u);
    else if (p == P_SPAN)
        pt->p[p] = (int16_t)(1u + pick(dice, SPAN_W, 3u));
    else if (p == P_FTYPE)
        pt->p[p] = (int16_t)pick(dice, ch == CH_RADIO ? FTYPE_W_RADIO : FTYPE_W, 2u);
    else
        pt->p[p] = (int16_t)dice_in(dice, B[p][0], B[p][1]);
    return 1;
}

/* the matrix: every slot again. Slot 1 always to PITCH (a melody stays), the others on, four in five, each to a
 * destination none of the others has; amounts 25 .. 90, one in four negative (VOLUME always: it dips; PITCH, DENSITY
 * and GAP never), but GAP 15 .. 40, CUTOFF 15 .. 50 (the filter opened a little), RESO 10 .. 40, DIV 15 .. 40 up or
 * down (a step's division moved a place or so); smoothing 0 .. 80 (PITCH's 0 .. 30, so the notes follow) */
void synth_dice_matrix(patch_t *pt, synth_dice_fn dice)
{
    uint8_t free[D_N];
    uint32_t nfree = 0, i;
    for (i = 0; i < D_N; i++)
        if (i != D_PITCH)
            free[nfree++] = (uint8_t)i;
    for (i = 0; i < NSLOT; i++) {
        int16_t *sl = pt->slot[i];
        int32_t d, amt;
        if (i > 0 && dice(5) == 0u) {
            sl[SL_SRC] = 0;
            continue;
        }
        sl[SL_SRC] = (int16_t)(1 + dice(SRC_N));
        if (i == 0) {
            d = D_PITCH;
        } else {
            uint32_t k = dice(nfree);
            if (ch == CH_RADIO && i <= 3u) {   /* RADIO: the first slots on the texture (bursts, crackle, crusher ...) */
                static const uint8_t TEX[] = {D_BURST, D_CRACKLE, D_CRUSH, D_NOISE, D_GAP, D_CUTOFF, D_RESO};
                uint32_t j, t = TEX[dice(sizeof TEX)];
                for (j = 0; j < nfree; j++)
                    if (free[j] == t)
                        k = j;
            }
            d = free[k];
            free[k] = free[--nfree];
        }
        amt = d == D_GAP ? dice_in(dice, 15, 40)   /* (gaps: a few, never a silence) */
              : d == D_CUTOFF ? dice_in(dice, 15, 50) : d == D_RESO ? dice_in(dice, 10, 40)
              : d == D_DIV ? dice_in(dice, 15, 40) : dice_in(dice, 25, 90);
        if (d == D_VOLUME || (d == D_DIV && dice(2) == 0u) ||
            (d != D_PITCH && d != D_DENSITY && d != D_GAP && d != D_DIV && dice(4) == 0u))
            amt = -amt;                  /* (DENSITY and GAP only up: the melody never falls quiet) */
        sl[SL_DST] = (int16_t)d;
        sl[SL_AMT] = (int16_t)amt;
        sl[SL_SMOOTH] = (int16_t)(d == D_PITCH ? dice_in(dice, 0, 30) : dice_in(dice, 0, 80));
    }
}

/* the keys' octave (-2 .. +2) for a root of note at octave 0: the root's low register likeliest (fewer shrill notes,
 * none lost in the deep): weighted 3 where the root lands on C2 .. D3 (36 .. 50), 1 on E1 .. B1 (28 .. 35) and
 * D#3 .. A3 (51 .. 57), 0 elsewhere */
int synth_dice_octave(int note, synth_dice_fn dice)
{
    uint8_t w[5];
    uint32_t i, any = 0;
    for (i = 0; i < 5u; i++) {
        int r = note + 12 * ((int)i - 2);
        w[i] = (uint8_t)(r >= 36 && r <= 50 ? 3 : r >= 28 && r <= 57 ? 1 : 0);
        any += w[i];
    }
    if (!any)
        return 0;
    return (int)pick(dice, w, 5u) - 2;
}
