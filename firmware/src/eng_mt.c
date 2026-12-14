/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Portions Copyright (C) 2026 Stephane Schmitz (Mini-Tone: https://github.com/eldontyrellcorp/Mini-Tone)
 * Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* FMTONE: Mini-Tone's engine (eng_fmtone.c at 6803c6c), Melodee Custom's since 1.2.6, engine 29 (DUALVCO and ANALOG4,
 * 30 and 31, are gone: their stored sounds play silent). Its sound is Mini-Tone's, with these changes:
 *  - its filter is the FILTER page (eng_uflt.c, TRIO's filter, MODE OFF by default) instead of Mini-Tone's resonant
 *    filter (dsp.c rsvf);
 *  - the track's ENV 2 / LFO -> FLT move the FILTER's cutoff when it is on; with it OFF they move what they moved in
 *    Mini-Tone without a filter (its modulation levels);
 *  - each part's state is in its engine memory (resources.c resource_get), as MONO2K's; pitch through tuned_pitch_inc
 *    (the A4 tuning);
 *  - the presets keep Mini-Tone's sounds (their FX sends and pattern hints, which Melodee has not, go).
 * FMTONE keeps its controls past EDIT 2 in the operator slots P_FM1_ATK .. P_FM4_DEC (PHASE's, retired; the four
 * P_FM3_SUS, P_FM3_LEVEL, P_FM4_SUS, P_FM4_REL are ENV 2's, core.h): engine_t has no tdesc here, so mt_tdesc names them
 * (params.c track_desc, param_desc_of) and their pages show for their engine only (params.c PAGES' own). */

/* ------------------------------------------------------------------------------------------------ part memory --- */
typedef struct { int32_t f[1][UFLT_ST], drift, nst; } mt_vflt_t;   /* a voice's FILTER: its states (M2K: all), the wander */
#define MT_M2K_FM 3u                  /* FILTER's M2K: FMTONE as MONO2K's FM+STAT (its DIST ceiling) */
#ifndef MT_M2K_GAIN
#define MT_M2K_GAIN 5900              /* a voice's level a machine sample (Q12: FMTONE's carrier against FM+'s, half scale) */
#endif
#define MT_VFLT_SEED(t, k) (0x9E3779B9u ^ (uint32_t)((t) - trk) * 7919u ^ (uint32_t)(k) * 104729u)
static void *mt_mem(const track_t *t, uint32_t bytes)
{
    return t >= &trk[0] && t < &trk[NPART] ? resource_get(RES_ENGINE0 + (uint32_t)(t - trk), bytes) : 0;
}

/* ===================================================================================================== FMTONE === */
/* Four-operator FM in the manner of the FM TONE machine of Elektron's Digitone II (Mini-Tone's own implementation, no
 * Elektron code or data). Operators C (the carrier), A, and B1 / B2 (the B group, whose ratios are linked); A and B
 * have an envelope each (delay, attack, decay to an end level) and a level, and a key tracking; the track's ENV is C's
 * amplitude. EDIT 1 (OPS): ALGO 1..8, RAT C, RAT A, RAT B (B1; B2 an octave above, at most 16). EDIT 2 (TONE): HARM
 * (+ A's and B1's waves, - C's), DTN (A up, B2 down), FB (B2's feedback), MIX (the other carriers, algorithms 5..8).
 * A ENV / B ENV: ATK DEC END LEV; DEL TRK: DEL A, DEL B, TRK A, TRK B; FINE: FT A, FT B1, FT B2.
 * Algorithms: 1 B2>B1>A>C  2 (B1+B2)>A>C  3 B1>A>C, B2>C  4 B2>B1, (A+B1)>C  5 B2>B1>out, A>C>out  6 B2>C,A,B1 out
 * 7 B2>B1 out, A out, C out  8 all four out. Each voice's sum passes a DC blocker (~15 Hz). */
#define FMT_POLY 6
#define FMT_NRATIO 23
static const uint16_t FMT_RATIO_Q8[FMT_NRATIO] = {64, 128, 192, 256, 320, 384, 512, 640, 768, 896, 1024, 1280,
                                                  1536, 1792, 2048, 2304, 2560, 2816, 3072, 3328, 3584, 3840, 4096};
static const char *const N_FMT_RATIO[] = {"0.25", "0.5", "0.75", "1", "1.25", "1.5", "2", "2.5", "3", "3.5", "4", "5",
                                          "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16"};
static const char *const N_FMT_ALGO[] = {"1", "2", "3", "4", "5", "6", "7", "8"};
typedef struct {
    uint32_t ph[4];              /* C, A, B1, B2 */
    int32_t fb1, fb2;            /* B2's last two samples */
    int32_t env[2];              /* the envelopes of A and B, Q24 */
    int32_t ia, ib;              /* the modulation index of A and B at the end of the last block, Q8 */
    uint16_t del[2];             /* the delay ticks left */
    uint8_t st[2];               /* 0 delay, 1 attack, 2 decay / end */
    int32_t dx1, dy1;            /* the DC blocker's last input, and its output as Q8 */
    uint8_t init;                /* 0 until the first block: ia, ib start at its values (no ramp from 0) */
    mt_vflt_t flt;               /* the FILTER page */
} fmt_slot_t;
#define FMT_BYTES (sizeof(fmt_slot_t) * FMT_POLY)

/* the operator slots as FMTONE names them (A, B: ATK DEC END DEL LEV; TRK A / TRK B; FTO A / B1 / B2). P_FM3_SUS,
 * P_FM3_LEVEL and P_FM4_SUS, P_FM4_REL (Mini-Tone's voice filter: the FILTER page here) are unused; P_FM4_LEVEL is OUT */
static const param_desc_t FMT_TD[P_FM4_LEVEL - P_FM1_ATK + 1] = {
    [P_FM1_ATK - P_FM1_ATK] = {"ATK", F_TIME, 0, 127, 0, 0, 0},
    [P_FM1_DEC - P_FM1_ATK] = {"DEC", F_TIME, 0, 127, 0, 0, 0},
    [P_FM1_SUS - P_FM1_ATK] = {"END", F_PCT, 0, 127, 127, 0, 0},
    [P_FM1_REL - P_FM1_ATK] = {"DEL A", F_TIME, 0, 127, 0, 0, 0},
    [P_FM1_LEVEL - P_FM1_ATK] = {"LEV A", F_PCT, 0, 127, 127, 0, 0},
    [P_FM2_ATK - P_FM1_ATK] = {"ATK", F_TIME, 0, 127, 0, 0, 0},
    [P_FM2_DEC - P_FM1_ATK] = {"DEC", F_TIME, 0, 127, 0, 0, 0},
    [P_FM2_SUS - P_FM1_ATK] = {"END", F_PCT, 0, 127, 127, 0, 0},
    [P_FM2_REL - P_FM1_ATK] = {"DEL B", F_TIME, 0, 127, 0, 0, 0},
    [P_FM2_LEVEL - P_FM1_ATK] = {"LEV B", F_PCT, 0, 127, 127, 0, 0},
    [P_FM3_ATK - P_FM1_ATK] = {"TRK A", F_PCT, 0, 127, 0, 0, 0},
    [P_FM3_DEC - P_FM1_ATK] = {"TRK B", F_PCT, 0, 127, 0, 0, 0},
    [P_FM3_REL - P_FM1_ATK] = {"FT A", F_INT, -64, 63, 0, 0, "ct"},
    [P_FM4_ATK - P_FM1_ATK] = {"FT B1", F_INT, -64, 63, 0, 0, "ct"},
    [P_FM4_DEC - P_FM1_ATK] = {"FT B2", F_INT, -64, 63, 0, 0, "ct"},
    [P_FM4_LEVEL - P_FM1_ATK] = {"OUT", F_PCT, 0, 127, 127, 0, 0},   /* the patch's output level (127: as it is): the headroom of a chord */
};

static fmt_slot_t *fmt_slot_of(track_t *t, voice_t *v)
{
    uint32_t i = (uint32_t)(v - t->v);
    fmt_slot_t *S = i < FMT_POLY ? mt_mem(t, FMT_BYTES) : 0;
    return S ? S + i : 0;
}

/* an envelope's delay in control ticks (32 samples): the DEL time (F_TIME: 1 ms .. 10 s), 0 = none */
static uint32_t fmt_del_ticks(int32_t del)
{
    uint32_t k;
    if (del <= 0)
        return 0;
    k = (TIME_MS_X10[del > 127 ? 127 : del] * 141u) >> 10;       /* ms x 10 x 44.1 / 32 / 10 */
    return k ? (k > 65535u ? 65535u : k) : 1u;
}

static void fmt_note_on(track_t *t, voice_t *v)
{
    fmt_slot_t *S = fmt_slot_of(t, v);
    uint32_t g;
    if (!S)
        return;
    if (!(v->env || v->env_out)) {                    /* from silence: phase 0, a clean feedback and filter */
        S->ph[0] = S->ph[1] = S->ph[2] = S->ph[3] = 0;
        S->fb1 = S->fb2 = 0;
        S->dx1 = S->dy1 = 0;
        memset(S->flt.f, 0, sizeof S->flt.f);
    }
    for (g = 0; g < 2u; g++) {                        /* the envelopes (re)start: after their delay */
        uint32_t d = fmt_del_ticks(t->p[P_FM1_REL + g * 5u]);
        S->env[g] = 0;
        S->del[g] = (uint16_t)d;
        S->st[g] = d ? 0 : 1;
    }
    S->init = 0;
}

/* one envelope for one control tick (32 samples): delay, attack to 1.0, decay to the end level, held. pr: ATK DEC END
 * DEL of the group (P_FMg_ATK ..); returns the envelope, Q24 */
static int32_t fmt_env_tick(const int16_t *pr, int32_t *e, uint16_t *del, uint8_t *st)
{
    if (*st == 0) {
        if (*del > 1u) {
            --*del;
            *e = 0;
            return 0;
        }
        *del = 0;
        *st = 1;
    }
    if (*st == 1) {
        if (!pr[0]) {
            *e = 1 << 24;
            *st = 2;
        } else {
            *e += (int32_t)ENV_LIN[pr[0] & 127];
            if (*e >= (1 << 24)) {
                *e = 1 << 24;
                *st = 2;
            }
        }
    } else {
        int32_t tg = pr[2] >= 127 ? 1 << 24 : (int32_t)pr[2] << 17;
        if (!pr[1])
            *e = tg;
        else
            *e += mulq16(tg - *e, ENV_EXP[pr[1] & 127]);
    }
    *e = clamp(*e, 0, 1 << 24);
    return *e;
}

/* an operator's phase increment: the voice's (base) x ratio r (Q8) x ct cents; kept below Nyquist */
static inline uint32_t fmt_inc(uint32_t base, uint32_t r, int32_t ct)
{
    uint32_t b = base >> 8, inc;
    if (b <= 0x73000u) {                               /* (r <= 4096: below 0x73000000, no divide) */
        inc = b * r;
    } else {
        uint32_t lim = 0x73000000u / r;
        inc = b > lim ? 0x73000000u : b * r;
    }
    return inc + (uint32_t)((int32_t)(inc >> 12) * (ct * 2367 / 1000));
}

#define FMT_PM(x, i) ((uint32_t)((x) * (i)) * 8u)         /* phase modulation: x Q15, index i Q8 */
#define FMT_WT(x, w) ((((x) >> 1) * (w)) >> 14)            /* the other carriers' sum x w (Q15), halved first */
/* an operator's wave: a sine, or at HARM h (1..63) a self-modulated one, towards a saw-like spectrum */
static inline int32_t fmt_w(uint32_t ph, int32_t h)
{
    return h ? sine_i(ph + ((uint32_t)(sine_i(ph) * h) << 9)) : sine_i(ph);
}

static void fmt_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p;
    fmt_slot_t *S = fmt_slot_of(t, v);
    static const uint8_t NOTH[8] = {0, 0, 0, 0, 1, 2, 2, 3};      /* carriers other than C, per algorithm */
    uint32_t alg = (uint32_t)p[P_E0] & 7u, i, rc, ra, rb1, rb2;
    int32_t harm = p[P_E4], hp = harm > 0 ? harm : 0, hn = harm < 0 ? (-harm > 63 ? 63 : -harm) : 0;
    int32_t dtn = p[P_E5], fbi = p[P_E6] << 8, w = p[P_E7] * 258, la, lb, sa, sb, ia1, ib1, ia, ib, dia, dib;
    int32_t pr, norm, fb1, fb2, adj, dx1, dy1, og;
    uint32_t pc, pa, p1, p2, ic, iaa, i1, i2, fon = p[P_FMODE] != 0;
    uflt_t rf;
    if (!S)
        return;
    if (n > CTL)
        n = CTL;
    rc = FMT_RATIO_Q8[clamp(p[P_E1], 0, FMT_NRATIO - 1)];
    ra = FMT_RATIO_Q8[clamp(p[P_E2], 0, FMT_NRATIO - 1)];
    rb1 = FMT_RATIO_Q8[clamp(p[P_E3], 0, FMT_NRATIO - 1)];
    rb2 = rb1 * 2u > 4096u ? 4096u : rb1 * 2u;                     /* B2 an octave above B1, at most 16 */
    ic = fmt_inc(m->inc, rc, 0);
    iaa = fmt_inc(m->inc, ra, p[P_FM3_REL] + dtn);                 /* FTO A and DTN: A up */
    i1 = fmt_inc(m->inc, rb1, p[P_FM4_ATK]);                       /* FTO B1 */
    i2 = fmt_inc(m->inc, rb2, p[P_FM4_DEC] - dtn);                 /* FTO B2 and DTN: B2 down */
    /* key tracking of the modulation: from C4 (pitch16 960) to C8 (1728) it falls linearly, to none at C8 for TRK 127 */
    pr = m->pitch16 > 960 ? m->pitch16 - 960 : 0;
    sa = 32767 - ((pr * p[P_FM3_ATK] * 344) >> 10);
    sb = 32767 - ((pr * p[P_FM3_DEC] * 344) >> 10);
    sa = sa < 0 ? 0 : sa;
    sb = sb < 0 ? 0 : sb;
    /* the track's SHP (and FLT with the FILTER OFF) move the levels; with it on, FLT moves its cutoff */
    adj = ((fon ? 0 : m->cutoff) + m->shape - (64 << 8)) >> 8;
    la = clamp(p[P_FM1_LEVEL] + adj, 0, 127);
    lb = clamp(p[P_FM2_LEVEL] + adj, 0, 127);
    {   /* the envelopes' tick, and the indices (Q8) at the end of this block */
        int32_t ea = fmt_env_tick(&p[P_FM1_ATK], &S->env[0], &S->del[0], &S->st[0]) >> 9;     /* Q15 */
        int32_t eb = fmt_env_tick(&p[P_FM2_ATK], &S->env[1], &S->del[1], &S->st[1]) >> 9;
        ia1 = ((((la << 8) * sa) >> 15) * ea) >> 15;
        ib1 = ((((lb << 8) * sb) >> 15) * eb) >> 15;
    }
    if (!S->init) {
        S->ia = ia1;
        S->ib = ib1;
        S->init = 1;
    }
    ia = S->ia;
    ib = S->ib;
    dia = (ia1 - ia) >> CTL_LOG2;
    dib = (ib1 - ib) >> CTL_LOG2;
    og = clamp(p[P_FM4_LEVEL], 0, 127) * 258;
    norm = NOTH[alg] ? (int32_t)((32767u << 15) / (uint32_t)(32768 + w * (int32_t)NOTH[alg])) : 32767;
    pc = S->ph[0];
    pa = S->ph[1];
    p1 = S->ph[2];
    p2 = S->ph[3];
    fb1 = S->fb1;
    fb2 = S->fb2;
    dx1 = S->dx1;
    dy1 = S->dy1;
    if (fon)
        uflt_set(&rf, p, (p[P_FCUT] << 8) + m->cutoff, m->pitch16, MT_M2K_FM, MT_M2K_GAIN, MT_M2K_GAIN, &S->flt.drift, &S->flt.nst,
                 MT_VFLT_SEED(t, v - t->v));
    for (i = 0; i < n; i++) {
        int32_t o1, o2, o3, o4, s, ga, gb;
        ia += dia;
        ib += dib;
        o4 = sine_i(p2 + FMT_PM((fb1 + fb2) >> 1, fbi));           /* B2, with feedback */
        fb2 = fb1;
        fb1 = o4;
        ga = ia + (ia >> 7);                                       /* a carrier's level, Q15 */
        gb = ib + (ib >> 7);
        switch (alg) {
        case 0:
            o3 = fmt_w(p1 + FMT_PM(o4, ib), hp);
            o2 = fmt_w(pa + FMT_PM(o3, ib), hp);
            s = fmt_w(pc + FMT_PM(o2, ia), hn);
            break;
        case 1:
            o3 = fmt_w(p1, hp);
            o2 = fmt_w(pa + FMT_PM((o3 + o4) >> 1, ib), hp);
            s = fmt_w(pc + FMT_PM(o2, ia), hn);
            break;
        case 2:
            o3 = fmt_w(p1, hp);
            o2 = fmt_w(pa + FMT_PM(o3, ib), hp);
            s = fmt_w(pc + FMT_PM(o2 >> 1, ia) + FMT_PM(o4 >> 1, ib), hn);
            break;
        case 3:
            o3 = fmt_w(p1 + FMT_PM(o4, ib), hp);
            o2 = fmt_w(pa, hp);
            s = fmt_w(pc + FMT_PM(o2 >> 1, ia) + FMT_PM(o3 >> 1, ib), hn);
            break;
        case 4:
            o3 = fmt_w(p1 + FMT_PM(o4, ib), hp);
            o2 = fmt_w(pa, hp);
            o1 = fmt_w(pc + FMT_PM(o2, ia), hn);
            s = mulq15(o1 + FMT_WT(mulq15(o3, gb), w), norm);
            break;
        case 5:
            o3 = fmt_w(p1 + FMT_PM(o4, ib), hp);
            o2 = fmt_w(pa + FMT_PM(o4, ib), hp);
            o1 = fmt_w(pc + FMT_PM(o4, ib), hn);
            s = mulq15(o1 + FMT_WT(mulq15(o2, ga) + mulq15(o3, gb), w), norm);
            break;
        case 6:
            o3 = fmt_w(p1 + FMT_PM(o4, ib), hp);
            o2 = fmt_w(pa, hp);
            o1 = fmt_w(pc, hn);
            s = mulq15(o1 + FMT_WT(mulq15(o2, ga) + mulq15(o3, gb), w), norm);
            break;
        default:
            o3 = fmt_w(p1, hp);
            o2 = fmt_w(pa, hp);
            o1 = fmt_w(pc, hn);
            s = mulq15(o1 + FMT_WT(mulq15(o2, ga) + mulq15(o3, gb) + mulq15(o4, gb), w), norm);
            break;
        }
        pc += ic;
        pa += iaa;
        p1 += i1;
        p2 += i2;
        {   /* DC blocker (~15 Hz): y = x - x1 + 0.9979 y1, the state with 8 fractional bits */
            dy1 = mulq16(dy1, 65396u) + ((s - dx1) << 8);
            dx1 = s;
            s = (dy1 + 128) >> 8;
        }
        if (fon)
            s = uflt_run(&rf, S->flt.f[0], s);
        out[i] += mulq15(voice_amp(s, m, i), og);                  /* full-scale sines: no << 1; og: OUT, after the DRIVE */
    }
    S->ia = ia1;
    S->ib = ib1;
    S->ph[0] = pc;
    S->ph[1] = pa;
    S->ph[2] = p1;
    S->ph[3] = p2;
    S->fb1 = fb1;
    S->fb2 = fb2;
    S->dx1 = dx1;
    S->dy1 = dy1;
}

/* name, {ALGO, RAT C, RAT A, RAT B, HARM, DTN, FB, MIX}, {A D S R}, fenv, mono: Mini-Tone's BRASS, PLUCK LEAD, RESO PLUCK and
 * FIFTH RING; MONO2K's FM sounds (its library's, FM+STAT / FM+PAR / FM+DYN, 1.3.6) fitted to its renders on FMTONE: EPIANO,
 * FMBELL, DXBASS and GLASPAD in TINE EP's, BELL's, FM BASS's and GLASS PAD's places (a project keeps its sound: it
 * stores the values), the six after them appended */
static const preset_t FMT_PRESETS[] = {
    {"EPIANO", {4, 3, 3, 3, -35, 3, 0, 124}, {0, 94, 0, 93}, 40, 0},
    {"FMBELL", {2, 3, 9, 6, 0, 4, 0, 114}, {0, 104, 1, 102}, 0, 0},
    {"DXBASS", {5, 1, 3, 0, 0, 0, 7, 0}, {47, 73, 0, 54}, 0, 0},
    {"BRASS", {1, 3, 3, 3, 10, 0, 20, 127}, {40, 70, 100, 55}, 0, 0},
    {"GLASPAD", {3, 3, 3, 6, 55, 0, 81, 59}, {77, 107, 0, 117}, 47, 0},
    {"PLUCK LEAD", {2, 3, 6, 4, 0, 4, 15, 127}, {0, 75, 60, 40}, 0, 1},
    {"RESO PLUCK", {2, 3, 6, 4, 0, 4, 15, 127}, {0, 75, 60, 40}, 40, 1},   /* (its FILTER: eng_uflt.c) */
    {"FIFTH RING", {1, 3, 4, 4, 0, 0, 0, 127}, {0, 90, 70, 60}, 0, 0},
    {"GROWL", {1, 2, 1, 15, -64, 16, 10, 101}, {0, 77, 47, 15}, -36, 1},
    {"GLASSKY", {0, 3, 6, 8, 45, 0, 2, 127}, {0, 82, 0, 81}, 13, 0},
    {"FMPAD", {2, 3, 3, 11, -29, 14, 11, 65}, {88, 123, 43, 97}, 63, 0},
    {"DRONE", {1, 3, 3, 3, 0, 3, 0, 127}, {112, 127, 127, 105}, 0, 1},
    {"BUBBLES", {0, 3, 3, 6, 0, 0, 0, 127}, {0, 90, 127, 30}, 0, 0},
    {"ZAP", {0, 3, 6, 8, 0, 0, 20, 127}, {0, 70, 0, 35}, 0, 0},
    /* Mini-Tone's original FMTONE presets (1.3.5), restored: */
    {"TINE EP", {1, 3, 3, 10, 0, 3, 0, 127}, {0, 104, 0, 70}, 0, 0},
    {"BELL", {0, 3, 9, 11, 0, 0, 0, 127}, {0, 112, 0, 100}, 0, 0},
    {"FM BASS", {0, 3, 3, 3, 0, 0, 20, 127}, {0, 70, 100, 25}, 0, 1},
    {"GLASS PAD", {4, 3, 6, 6, 0, 6, 0, 80}, {85, 90, 110, 95}, 0, 0},
};
typedef struct {
    int8_t a[5], b[5];           /* operator A / B: ATK DEC END DEL LEV */
    int8_t k[2], f[3];           /* TRK A, TRK B; FT A, FT B1, FT B2 */
    uint8_t more;                /* 1: the track's LFO, DRIVE and ENV -> PIT / SHP below (MONO2K's sounds), 0: as loaded */
    int8_t lfo[6];               /* RATE WAVE, -> PIT SHP AMP, TRIG */
    int8_t drv[2];               /* DRIVE, SHAPE */
    int8_t ed[2];                /* ENV -> PIT, -> SHP */
} fmt_x_t;
static const fmt_x_t FMT_X[NELEM(FMT_PRESETS)] = {
    {{0, 89, 13, 0, 36}, {52, 91, 29, 46, 22}, {127, 6}, {8, 11, 46}, 1, {60, 0, 0, 0, 0, 0}, {0, 0}, {0, 28}},   /* EPIANO (MONO2K's): warm tine e-piano */
    {{0, 94, 0, 21, 27}, {0, 14, 28, 0, 25}, {103, 0}, {6, 17, 4}, 1, {60, 0, 0, 0, 0, 0}, {0, 0}, {0, 5}},   /* FMBELL (MONO2K's): clear bell, long ring */
    {{0, 0, 0, 18, 0}, {0, 61, 0, 0, 20}, {5, 49}, {51, -46, 3}, 1, {60, 0, 0, 0, 0, 0}, {68, 0}, {0, 0}},   /* DXBASS (bank sound): punchy slap bass */
    {{70, 0, 100, 0, 46}, {62, 0, 100, 0, 16}, {10, 0}, {0, 0, 0}},    /* BRASS: the modulation swells in */
    {{23, 15, 41, 14, 50}, {10, 48, 11, 32, 21}, {97, 127}, {4, -59, 28}, 1, {60, 0, 0, 0, 0, 0}, {0, 0}, {0, -64}},   /* GLASPAD (MONO2K's): shimmering bell pad */
    {{0, 55, 30, 0, 32}, {0, 45, 0, 0, 40}, {25, 0}, {0, 0, 0}},       /* PLUCK LEAD */
    {{0, 55, 30, 0, 32}, {0, 45, 0, 0, 40}, {25, 0}, {0, 0, 0}},       /* RESO PLUCK */
    {{0, 90, 20, 0, 24}, {0, 80, 0, 0, 14}, {0, 0}, {14, 0, 0}},        /* FIFTH RING (bank sound) */
    {{5, 18, 86, 0, 76}, {57, 121, 123, 0, 28}, {0, 41}, {46, 14, -52}, 1, {86, 0, 0, 63, 0, 0}, {31, 0}, {0, -50}},   /* GROWL (bank sound): growling bass */
    {{0, 89, 1, 0, 39}, {0, 5, 3, 0, 25}, {4, 124}, {-33, -44, 11}, 1, {60, 0, 0, 0, 0, 0}, {0, 0}, {0, 34}},   /* GLASSKY (MONO2K's): glassy mallet keys */
    {{0, 77, 42, 8, 54}, {27, 56, 0, 24, 127}, {87, 52}, {-8, -24, -46}, 1, {60, 1, 0, -4, 0, 1}, {0, 0}, {0, 16}},   /* FMPAD (MONO2K's): slow-breathing pad */
    {{118, 0, 127, 0, 48}, {120, 0, 127, 0, 28}, {0, 0}, {0, 0, 0}, 1, {25, 0, 0, 12, 0, 0}, {40, 0}, {0, 0}},   /* DRONE (MONO2K's): dark swelling drone */
    {{0, 20, 40, 0, 60}, {0, 10, 20, 0, 40}, {0, 0}, {0, 0, 0}, 1, {102, 4, 40, 30, 127, 0}, {0, 0}, {0, 0}},   /* BUBBLES (MONO2K's): bubbling drops */
    {{0, 60, 0, 0, 50}, {0, 50, 0, 0, 30}, {0, 0}, {0, 0, 0}, 1, {60, 0, 0, 0, 0, 0}, {0, 0}, {60, 0}},   /* ZAP (MONO2K's): quick falling zap */
    /* Mini-Tone's original FMTONE presets (1.3.5), restored: */
    {{0, 85, 12, 0, 42}, {0, 55, 0, 0, 30}, {25, 0}, {0, 0, 0}},       /* TINE EP: a bright start that mellows */
    {{0, 108, 10, 0, 42}, {0, 100, 0, 0, 26}, {35, 35}, {0, 0, 0}},    /* BELL: inharmonic (A 3.5, B 5 and 10) */
    {{0, 58, 50, 0, 42}, {0, 50, 25, 0, 24}, {30, 0}, {0, 0, 0}},      /* FM BASS: a punch that settles */
    {{80, 85, 70, 20, 30}, {85, 90, 60, 0, 22}, {0, 0}, {0, 5, -5}},   /* GLASS PAD: slow, B1 / B2 a little apart */
};

static const engine_t ENG_FMTONE = {
    .name = "FMTONE",
    .page_title = {"OPS", "TONE"},
    .edit = {
        {"ALGO", F_ENUM, 0, 7, 0, N_FMT_ALGO, 0},
        {"RAT C", F_ENUM, 0, FMT_NRATIO - 1, 3, N_FMT_RATIO, 0},
        {"RAT A", F_ENUM, 0, FMT_NRATIO - 1, 3, N_FMT_RATIO, 0},
        {"RAT B", F_ENUM, 0, FMT_NRATIO - 1, 3, N_FMT_RATIO, 0},
        {"HARM", F_BIPCT, -64, 63, 0, 0, 0},
        {"DTN", F_INT, 0, 50, 0, 0, "ct"},
        {"FB", F_PCT, 0, 127, 0, 0, 0},
        {"MIX", F_PCT, 0, 127, 127, 0, 0},
    },
    .presets = FMT_PRESETS,
    .npresets = NELEM(FMT_PRESETS),
    .note_on = fmt_note_on,
    .render = fmt_render,
    .knob = {P_FM1_LEVEL, P_FM2_LEVEL, P_E6, P_E4},
    .poly = FMT_POLY,
};

/* ===================================================================================================== shared === */
/* the operator slots' descriptors of an engine here (params.c track_desc, param_desc_of), 0: TP's */
static const param_desc_t *mt_tdesc(uint32_t e, uint32_t id)
{
    const param_desc_t *d;
    if (id < P_FM1_ATK || id > P_FM4_LEVEL)
        return 0;
    d = e == ENGI_FMTONE ? &FMT_TD[id - P_FM1_ATK] : 0;
    return d && d->label ? d : 0;
}

/* the part memory an engine here keeps (engines.c eng_state_size), 0: none */
static uint32_t mt_state_size(uint32_t e)
{
    return e == ENGI_FMTONE ? FMT_BYTES : 0;
}

/* the preset a track just loaded (ui.c apply_preset_to, tests/hostsim.c): its operator slots (the common part of a
 * sound load has set them to TP's defaults) */
/* OUT's cut per sound (OUT = 127 - cut): a four-note chord at velocity 100 stays under the master limiter's -2 dBFS
 * (tests/poly_clip.c measures it: POLY_CLIP_WRITE=1 prints the table) */
static const uint8_t FMT_CUT[NELEM(FMT_PRESETS)] = {0, 65, 54, 71, 61, 63, 52, 32, 70, 64, 48, 0, 71, 60, 76, 76, 65, 37};
static void mt_track_loaded(track_t *t)
{
    uint32_t k;
    if (t->eng_req == ENGI_FMTONE) {
        const fmt_x_t *x = &FMT_X[(uint32_t)t->preset % NELEM(FMT_X)];
        t->p[P_FM4_LEVEL] = (int16_t)(127 - FMT_CUT[(uint32_t)t->preset % NELEM(FMT_X)]);
        for (k = 0; k < 5u; k++) {
            t->p[P_FM1_ATK + k] = x->a[k];
            t->p[P_FM2_ATK + k] = x->b[k];
        }
        t->p[P_FM3_ATK] = x->k[0];
        t->p[P_FM3_DEC] = x->k[1];
        t->p[P_FM3_REL] = x->f[0];
        t->p[P_FM4_ATK] = x->f[1];
        t->p[P_FM4_DEC] = x->f[2];
        if (x->more) {
            static const uint8_t LP[6] = {P_LRATE, P_LWAVE, P_LD_PIT, P_LD_SHP, P_LD_AMP, P_LTRIG};
            for (k = 0; k < 6u; k++)
                t->p[LP[k]] = x->lfo[k];
            t->p[P_DRIVE] = x->drv[0];
            t->p[P_DSHAPE] = x->drv[1];
            t->p[P_ED_PIT] = x->ed[0];
            t->p[P_ED_SHP] = x->ed[1];
        }
    }
}
