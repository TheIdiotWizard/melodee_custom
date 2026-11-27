/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Portions Copyright (C) 2026 Gadlele (Golana: https://github.com/Gadlele/Golana)
 * Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* GOLANA: the oscillator section of Gadlele's Golana (its eng_golana.c, GPL-3.0-only, itself after Felucca's ANALOG),
 * an analog-style two-oscillator voice, edited on Melodee's own pages. Golana's 15 EDIT settings are the engine's:
 *
 *   EDIT 1  OSC 1   WAVE  SAW (CTRL 1: a second saw an octave up blended in), PULSE (CTRL 1: the width, 50 % .. ~5 %),
 *                         TRI (CTRL 1: folds the wave), SINE (CTRL 1: cross modulation, OSC 2 moves its phase),
 *                         MORPH (CTRL 1: from the saw to the square)
 *                   CTRL 1, CTRL 2 (how far LFO 1 moves CTRL 1: PWM, a moving fold, ..), LFO 1 (its rate: a triangle,
 *                         started from 0 when the first key goes down)
 *   EDIT 2  OSC 2   WAVE 2 (SAW SQR TRI MIX), MOD (OFF RING SYNC R+S), SEMI, TUNE
 *   MIXER           OSC 1, OSC 2, NOISE, FOLD (a wavefolder on the mix, Buchla / Serge style; with the FILTER page off,
 *                         ENV 2 > FLT and the LFO's FLT move FOLD instead)
 *   SUB / DRIFT     SUB TYPE (a square, sine, saw or a mix, one or two octaves below OSC 1), SUB LEVEL, DRIFT (analog
 *                         age: every note a little out of tune, its own way, the cutoff a little off too)
 *
 * What is Melodee's, not Golana's (the rest of Golana's panel is not ported): the filter is the FILTER page (eng_uflt.c,
 * MODE OFF by default; the factory sounds set it), the amplitude is ENV, the filter's and the shape's envelope is ENV 2
 * (ENV > ENV 2, ENV DEST's FLT and SHP: SHP moves CTRL 1), the LFO and the matrix are the track's. At most 4 voices.
 *
 * Parameters: EDIT 1 and 2 are P_E0..P_E7; the other seven live in operator slots that FMTONE also uses for its own
 * (eng_mt.c: P_FM1_ATK .. P_FM2_SUS; an engine never reads another's), named by gol_tdesc (params.c track_desc,
 * param_desc_of) and shown on their own pages for GOLANA only (params.c PAGES' own). */
#define GOL_POLY 4u
#define GOL_MIX1 P_FM1_ATK
#define GOL_MIX2 P_FM1_DEC
#define GOL_NOISE P_FM1_SUS
#define GOL_FOLD P_FM1_REL
#define GOL_SUBTYPE P_FM2_ATK
#define GOL_SUB P_FM2_DEC
#define GOL_DRIFT P_FM2_SUS
#define GOL_MACH 5u                   /* FILTER's M2K chain: the machine of SAW's ceilings (a saw-based voice) */

static const char *const N_GOL_W1[] = {"SAW", "PULSE", "TRI", "SINE", "MORPH"};
static const char *const N_GOL_W2[] = {"SAW", "SQR", "TRI", "MIX"};
static const char *const N_GOL_MOD[] = {"OFF", "RING", "SYNC", "R+S"};
static const char *const N_GOL_SUB[] = {"-1 SQR", "-2 SQR", "-1 SINE", "-2 SINE", "-1 SAW", "-2 SAW", "-1 MIX", "-2 MIX"};
enum { GOL_SAW, GOL_PULSE, GOL_TRI, GOL_SINE, GOL_MORPH };
enum { GOL_M_OFF, GOL_M_RING, GOL_M_SYNC, GOL_M_RSYNC };

/* the seven controls that are not EDIT's, by operator slot (GOL_MIX1 .. GOL_DRIFT; the others: 0, TP's) */
static const param_desc_t GOL_TD[P_FM4_LEVEL - P_FM1_ATK + 1] = {
    [GOL_MIX1 - P_FM1_ATK] = {"OSC1", F_PCT, 0, 127, 127, 0, 0},
    [GOL_MIX2 - P_FM1_ATK] = {"OSC2", F_PCT, 0, 127, 0, 0, 0},
    [GOL_NOISE - P_FM1_ATK] = {"NOISE", F_PCT, 0, 127, 0, 0, 0},
    [GOL_FOLD - P_FM1_ATK] = {"FOLD", F_PCT, 0, 127, 0, 0, 0},
    [GOL_SUBTYPE - P_FM1_ATK] = {"SUBTYP", F_ENUM, 0, 7, 0, N_GOL_SUB, 0},
    [GOL_SUB - P_FM1_ATK] = {"SUB", F_PCT, 0, 127, 0, 0, 0},
    [GOL_DRIFT - P_FM1_ATK] = {"DRIFT", F_PCT, 0, 127, 0, 0, 0},
};
static const param_desc_t *gol_tdesc(uint32_t e, uint32_t id)
{
    const param_desc_t *d;
    if (e != ENGI_GOLANA || id < P_FM1_ATK || id > P_FM4_LEVEL)
        return 0;
    d = &GOL_TD[id - P_FM1_ATK];
    return d->label ? d : 0;
}

/* a voice's state beyond voice_t (the part's engine memory, resources.c) */
typedef struct {
    int32_t f[UFLT_ST];          /* the FILTER page's states (eng_uflt.c) */
    int32_t fdrift, fnoise;      /* its wander and noise */
    int32_t nst;                 /* the mixer's noise */
    int32_t jl;                  /* OSC 2 sync: 1 + the step of a restart a sample ago (16 bits), 0 none */
    int32_t fx, fg, tx, tg;      /* the folds' ADAA: FOLD's and TRI's last input and its antiderivative */
    uint8_t sc;                  /* SUB: OSC 1's cycles (its low 2 bits: the sub's phase above OSC 1's) */
    uint16_t dn;                 /* DRIFT: blocks until the wander's next target */
    int16_t d1, d2, dc;          /* DRIFT: this note's offsets, OSC 1, OSC 2 and the cutoff (Q15, -1..1) */
    int16_t dw, dt;              /* DRIFT: the slow wander and its target (Q15) */
} gol_voice_t;
typedef struct {
    gol_voice_t v[GOL_POLY];
    uint32_t l1;                 /* LFO 1's phase: from 0 when the first key goes down */
    int32_t lfo1;                /* its value this block, Q15 */
    int32_t seed;
} gol_part_t;
#define GOL_PART_BYTES sizeof(gol_part_t)
static gol_part_t *gol_part(const track_t *t)
{
    return t >= &trk[0] && t < &trk[NPART] ? resource_get(RES_ENGINE0 + (uint32_t)(t - trk), GOL_PART_BYTES) : 0;
}
static gol_voice_t *gol_voice(const track_t *t, gol_part_t *g, const voice_t *v)
{
    uint32_t i = (uint32_t)(v - t->v);
    return g && i < GOL_POLY ? &g->v[i] : 0;
}

/* Golana's saw and pulse (dsp.c's polyBLEP: saw +-32768, the pulse half of that) */
static inline int32_t gol_saw(uint32_t ph, uint32_t inc) { return ((int32_t)(ph >> 16) - 32768) - blep(ph, inc); }
static inline int32_t gol_pulse(uint32_t ph, uint32_t inc, uint32_t pw) { return (gol_saw(ph, inc) - gol_saw(ph + pw, inc)) >> 1; }
/* a saw and a square at once, half each (OSC 2's MIX, the SUB's) */
static inline int32_t gol_mix(uint32_t ph, uint32_t inc) { return (gol_saw(ph, inc) >> 1) + gol_pulse(ph, inc, 0x80000000u); }
static inline int32_t gol_osc2(uint32_t w, uint32_t ph, uint32_t inc)
{
    return w == 1u ? gol_pulse(ph, inc, 0x80000000u) : w == 2u ? osc_tri(ph) : w == 3u ? gol_mix(ph, inc) : gol_saw(ph, inc);
}

/* the folders without their aliasing, ADAA (antiderivative anti-aliasing, first order). The fold is the triangle
 * T(x) = a - |w|, w = x - a wrapped into [-2a, 2a) (period 4a, a = 1 << lg: T(0) = 0, rising); the output is T's mean
 * between the last input and this one, (G(x) - G(x')) / (x - x'), G its antiderivative a w - w |w| / 2 (periodic: T's
 * mean is 0); inputs closer than 4 apart take T at their middle */
static inline int32_t gol_tri_w(int32_t x, uint32_t lg)
{
    return (int32_t)(((uint32_t)x + (1u << lg)) & ((4u << lg) - 1u)) - (int32_t)(2u << lg);
}
static inline int32_t gol_tri_int(int32_t x, uint32_t lg)   /* (w (2a - |w|) <= a * a = 2^30: 32 bits, exact) */
{
    int32_t w = gol_tri_w(x, lg);
    return (w * ((2 << lg) - (w < 0 ? -w : w))) >> 1;
}
static inline int32_t gol_fold_aa(int32_t x, int32_t *xp, int32_t *gp, uint32_t lg)
{
    int32_t g = gol_tri_int(x, lg), d = x - *xp, y;
    if (d > 3 || d < -3) {
        y = (g - *gp) / d;
    } else {
        int32_t w = gol_tri_w((x + *xp) >> 1, lg);
        y = (1 << lg) - (w < 0 ? -w : w);
    }
    *xp = x;
    *gp = g;
    return y;
}

/* DRIFT: the note's offsets and the wander (a new target every ~0.37 s, followed over about as long), in 1/4096 of the
 * pitch (2.37 a cent: up to +-12 ct each oscillator, +-5 ct the wander) -> *df1, *df2, and in cutoff units (the return).
 * Out of line: gol_render's loop as it was */
static __attribute__((noinline)) int32_t gol_drift(gol_part_t *g, gol_voice_t *s, int32_t drift, int32_t *df1, int32_t *df2)
{
    int32_t dw;
    if (!s->dn--) {
        s->dn = 511;
        s->dt = (int16_t)(noise32(&g->seed) >> 16);
    }
    s->dw = (int16_t)(s->dw + ((s->dt - s->dw) >> 9));
    dw = (s->dw * drift) >> 15;
    *df1 = (((s->d1 * drift) >> 15) * 28 >> 7) + (dw * 12 >> 7);
    *df2 = (((s->d2 * drift) >> 15) * 28 >> 7) + (dw * 12 >> 7);
    return ((s->dc * drift) >> 15) * 5 + dw;
}

/* once per block and part, before its voices: LFO 1 */
static void gol_block(track_t *t)
{
    gol_part_t *g = gol_part(t);
    if (!g)
        return;
    g->l1 += LFO_INC[clamp(t->p[P_E3], 0, 127)];
    g->lfo1 = osc_tri(g->l1);
    if (!g->seed)
        g->seed = 0x5EED1234;
}

static void gol_note_on(track_t *t, voice_t *v)
{
    gol_part_t *g = gol_part(t);
    gol_voice_t *s = gol_voice(t, g, v);
    uint32_t i, others = 0, fresh = v->env == 0 && v->env_out == 0;
    if (!s)
        return;
    for (i = 0; i < NVOICE; i++)
        others |= t->v[i].gate && &t->v[i] != v;
    if (!others)                                        /* the first key down starts LFO 1 from 0 */
        g->l1 = 0;
    if (!g->seed)
        g->seed = 0x5EED1234;
    if (fresh) {
        memset(s->f, 0, sizeof s->f);
        s->jl = 0;
        v->ph[0] = noise32(&g->seed);                   /* free-running oscillators: each note from its own point of the */
        v->ph[1] = noise32(&g->seed);                   /* waves, as an analog synth's */
        s->sc = (uint8_t)(v->ph[1] >> 30);
        s->fx = s->tx = 0;
        s->fg = gol_tri_int(0, 14);
        s->tg = gol_tri_int(0, 15);
        if (t->p[GOL_DRIFT] > 0) {                      /* DRIFT: each note its own offsets */
            s->d1 = (int16_t)(noise32(&g->seed) >> 16);
            s->d2 = (int16_t)(noise32(&g->seed) >> 16);
            s->dc = (int16_t)(noise32(&g->seed) >> 16);
        }
    }
    if (!s->nst)
        s->nst = 0x2468ACE1 + (int32_t)v->age;
}

static void gol_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    gol_part_t *g = gol_part(t);
    gol_voice_t *s = gol_voice(t, g, v);
    const int16_t *p = t->p;
    uint32_t w1, w2, md, i, st, so, inc1, inc2;
    int32_t lfo1, ctrl1, x1, x2, xn, xs, fold, drift, df1 = 0, df2 = 0, dcut = 0, pitch2, ring, sync, fon;
    uflt_t flt;
    if (!s)
        return;
    w1 = (uint32_t)clamp(p[P_E0], 0, 4);
    w2 = (uint32_t)clamp(p[P_E4], 0, 3);
    md = (uint32_t)clamp(p[P_E5], 0, 3);
    ring = md == GOL_M_RING || md == GOL_M_RSYNC;
    sync = md == GOL_M_SYNC || md == GOL_M_RSYNC;
    drift = clamp(p[GOL_DRIFT], 0, 127);
    st = (uint32_t)clamp(p[GOL_SUBTYPE], 0, 7);
    so = 1u + (st & 1u);                                /* SUB: its type, its octaves down */
    fon = p[P_FMODE] != 0;
    lfo1 = g->lfo1;
    if (drift)
        dcut = gol_drift(g, s, drift, &df1, &df2);
    /* pitches (1/16 semitone): the voice's (glide, unison, tune, bend, ENV and LFO in m) */
    pitch2 = m->pitch16 + clamp(p[P_E6], -24, 24) * 16;
    inc1 = df1 ? cents_inc(clamp(m->pitch16, 0, 2047), 0, m->fine + df1) : m->inc;
    /* UNISON: OSC 2 detuned the other way from OSC 1 (each voice two detuned oscillators) */
    inc2 = cents_inc(clamp(pitch2, 0, 2047), clamp(p[P_E7], -63, 63),
                     (p[P_VOICE] == V_UNISON ? m->fine - 2 * v->fine : m->fine) + df2);
    if (inc1 > 0x40000000u)
        inc1 = 0x40000000u;
    if (inc2 > 0x40000000u)
        inc2 = 0x40000000u;
    /* OSC 1's CTRL 1, moved by CTRL 2 (LFO 1) and ENV DEST's SHP (ENV 2) */
    ctrl1 = clamp((clamp(p[P_E1], 0, 127) * 256 + ((lfo1 * clamp(p[P_E2], 0, 127)) >> 7) + (m->shape - (64 << 8))) >> 8, 0, 127);
    /* the mixer: levels Q15 (a full oscillator into the filter at about a quarter of the voice's scale) */
    x1 = clamp(p[GOL_MIX1], 0, 127) * 258;
    x2 = clamp(p[GOL_MIX2], 0, 127) * 258;
    xn = clamp(p[GOL_NOISE], 0, 127) * 258;
    xs = clamp(p[GOL_SUB], 0, 127) * 258;
    {   /* FOLD: the gain into the folds, Q12 (the FILTER page off: ENV 2 / LFO > FLT open it) */
        int32_t fq = clamp(p[GOL_FOLD] * 256 + (fon ? 0 : m->cutoff), 0, 127 * 256) >> 8;
        fold = fq ? 4096 + fq * 230 : 0;
    }
    if (fon)
        uflt_set(&flt, p, ((int32_t)p[P_FCUT] << 8) + m->cutoff + dcut, m->pitch16, GOL_MACH, 4096, 10240, &s->fdrift, &s->fnoise,
                 0x2545F491u ^ (uint32_t)(t - trk) * 7919u ^ (uint32_t)(v - t->v) * 104729u);
    {
        uint32_t ph0 = v->ph[0], ph1 = v->ph[1], pw, sc = s->sc;
        int32_t nst = s->nst, jl = s->jl;
        int32_t fx = s->fx, fg = s->fg, tx = s->tx, tg = s->tg;
        int32_t xm = ctrl1 * 380;                       /* SINE: the cross modulation's depth (phase, Q16 of a cycle) */
        if (m->pitch16 > 60 * 16)                       /* halved an octave above C4, a third two above: in tune high up, */
            xm = xm * 192 / (192 + m->pitch16 - 60 * 16);   /* without its aliasing */
        int32_t tfold = 32768 + ctrl1 * 768;            /* TRI: the fold's gain, Q15 (1 .. 4) */
        int32_t oct = ctrl1 * 129;                      /* SAW: the octave-up saw's share */
        int32_t mrph = ctrl1 * 258;                     /* MORPH: the square's share, Q15 */
        pw = 0x80000000u + (uint32_t)ctrl1 * 0xF00000u; /* PULSE: 50 % .. ~6 % */
        for (i = 0; i < n; i++) {
            int32_t o1, o2, sx, y;
            /* OSC 2 first (SINE's cross modulation reads it); its sync restart rounded as in ANALOG's */
            if (sync && w2 == 0u) {
                int32_t bl = blep(ph1, inc2);
                if (jl) {
                    bl = (bl * ((jl - 1) >> 1)) >> 15;
                    jl = 0;
                }
                o2 = (int32_t)(ph1 >> 16) - 32768 - bl;
                if (ph0 > 0xFFFFFFFFu - inc1)
                    o2 -= (blep(ph0, inc1) * (int32_t)(ph1 >> 17)) >> 15;
            } else {
                o2 = gol_osc2(w2, ph1, inc2);
            }
            switch (w1) {
            case GOL_PULSE:
                o1 = gol_pulse(ph0, inc1, pw);
                break;
            case GOL_TRI:                               /* reflected at the edges: a triangle of period 131072 */
                o1 = gol_fold_aa((osc_tri(ph0) * (tfold >> 4)) >> 11, &tx, &tg, 15u);
                break;
            case GOL_SINE:
                o1 = osc_sine(ph0 + (((uint32_t)o2 * (uint32_t)xm) << 1));   /* (wraps: a phase) */
                break;
            case GOL_MORPH: {                           /* CTRL 1 from the saw to the square */
                int32_t sw = gol_saw(ph0, inc1);
                o1 = sw + mulq15((gol_pulse(ph0, inc1, 0x80000000u) << 1) - sw, mrph);
                break;
            }
            default:
                o1 = gol_saw(ph0, inc1);
                if (oct)
                    o1 = mulq15(o1, 32767 - (oct >> 1)) + mulq15(gol_saw(ph0 << 1, inc1 << 1), oct >> 1);
                break;
            }
            if (ring)
                o2 = mulq15(o1, o2);
            sx = mulq15(o1, x1) + mulq15(o2, x2);
            if (xs) {                                   /* SUB: OSC 1's phase an octave or two down, OSC 1's cycles above it */
                uint32_t sp = sc << (32u - so) | ph0 >> so, si = inc1 >> so;
                int32_t u = st < 2u ? gol_pulse(sp, si, 0x80000000u) : st < 4u ? osc_sine(sp)
                          : st < 6u ? gol_saw(sp, si) : gol_mix(sp, si);   /* SQR, SINE, SAW, MIX */
                sx += mulq15(u, xs);
            }
            ph0 += inc1;
            ph1 += inc2;
            sc += ph0 < inc1;
            if (sync && ph0 < inc1) {                   /* OSC 1 wrapped: OSC 2 restarts with it */
                uint32_t f = ph0 / ((inc1 >> 16) | 1u);
                uint32_t at = ph1 - f * (inc2 >> 16);
                jl = (int32_t)(at >> 16) + 1;
                ph1 = f * (inc2 >> 16);
            }
            if (xn)
                sx += mulq15((int32_t)(noise32(&nst) >> 17) - 16384, xn);
            sx = (sx * 3) >> 3;                         /* one oscillator ~12 k, all three ~32 k */
            if (fold) {                                 /* FOLD: the wave reflected at +-16384, more folds the harder */
                int32_t u = gol_fold_aa((clamp(sx, -65535, 65535) * (fold >> 2)) >> 10, &fx, &fg, 14u);
                sx = u + (u >> 2);                      /* (x 1.25: about the level it came in at) */
            }
            y = clamp(soft_knee((sx * 9) >> 2, 24000), -32767, 32767);   /* a voice's level (a full oscillator ~0.85 of full scale) */
            out[i] += voice_amp(fon ? uflt_run(&flt, s->f, y) : y, m, i);
        }
        v->ph[0] = ph0;
        v->ph[1] = ph1;
        s->sc = (uint8_t)sc;
        s->nst = nst;
        s->fx = fx;
        s->fg = fg;
        s->tx = tx;
        s->tg = tg;
        s->jl = jl;
    }
}

/* the sounds: EDIT 1 (WAVE CTRL1 CTRL2 LFO1), EDIT 2 (WAVE2 MOD SEMI TUNE), ADSR (ENV), ENV > FLT, mono; their other
 * controls in GOL_X (gol_track_loaded), their FILTER in eng_uflt.c's table. Golana's own factory sounds' oscillator
 * settings (golana_factory.c), the filter and its EG as the FILTER page and ENV 2 here */
static const preset_t GOLANA_PRESETS[] = {
    {"INIT", {0, 0, 0, 60, 0, 0, 0, 0}, {0, 64, 127, 40}, 0, 0},
    {"FAT BASS", {0, 0, 0, 60, 1, 0, -12, 0}, {0, 80, 115, 45}, 34, 1},
    {"ACID LINE", {0, 0, 0, 60, 0, 0, 0, 0}, {0, 90, 127, 40}, 46, 1},
    {"PWM LEAD", {1, 35, 40, 45, 0, 0, 7, 6}, {10, 64, 120, 55}, 18, 1},
    {"SYNC PAD", {0, 0, 0, 60, 0, 2, 5, 0}, {45, 90, 105, 85}, 30, 0},
    {"SUB BASS", {2, 20, 0, 60, 0, 0, 0, 0}, {0, 70, 120, 40}, 24, 1},
};
typedef struct {
    uint8_t mix1, mix2, noise, fold, subtype, sub, drift;   /* OSC1 OSC2 NOISE FOLD, SUB TYPE SUB DRIFT */
    uint8_t env2[4];                                        /* ENV 2: ATK DEC SUS REL (all 0: it follows ENV) */
    int8_t shp;                                             /* ENV DEST's SHP */
} gol_x_t;
static const gol_x_t GOL_X[NELEM(GOLANA_PRESETS)] = {
    {127, 0, 0, 0, 0, 0, 0, {0, 0, 0, 0}, 0},
    {127, 100, 0, 0, 0, 0, 0, {0, 75, 25, 50}, 0},
    {127, 0, 0, 0, 0, 0, 0, {0, 68, 1, 55}, 0},
    {127, 70, 0, 0, 0, 0, 0, {0, 80, 60, 50}, 0},
    {30, 127, 0, 0, 0, 0, 12, {85, 100, 40, 95}, 0},
    {127, 0, 0, 0, 2, 100, 20, {0, 60, 50, 40}, 0},
};
/* the sound a track just loaded (ui.c apply_preset_to, tests/hostsim.c): its other controls (the common part of a sound
 * load has set them to TP's defaults) */
static void gol_track_loaded(track_t *t)
{
    if (t->eng_req == ENGI_GOLANA) {
        const gol_x_t *x = &GOL_X[(uint32_t)t->preset % NELEM(GOL_X)];
        t->p[GOL_MIX1] = x->mix1;
        t->p[GOL_MIX2] = x->mix2;
        t->p[GOL_NOISE] = x->noise;
        t->p[GOL_FOLD] = x->fold;
        t->p[GOL_SUBTYPE] = x->subtype;
        t->p[GOL_SUB] = x->sub;
        t->p[GOL_DRIFT] = x->drift;
        t->p[P_ATK2] = x->env2[0];
        t->p[P_DEC2] = x->env2[1];
        t->p[P_SUS2] = x->env2[2];
        t->p[P_REL2] = x->env2[3];
        t->p[P_ED_SHP] = x->shp;
    }
}

static const engine_t ENG_GOLANA = {
    .name = "GOLANA",
    .page_title = {"OSC 1", "OSC 2"},
    .edit = {
        {"WAVE", F_ENUM, 0, 4, 0, N_GOL_W1, 0},
        {"CTRL1", F_INT, 0, 127, 0, 0, 0},
        {"CTRL2", F_INT, 0, 127, 0, 0, 0},
        {"LFO1", F_LFOHZ, 0, 127, 60, 0, 0},
        {"WAVE2", F_ENUM, 0, 3, 0, N_GOL_W2, 0},
        {"MOD", F_ENUM, 0, 3, 0, N_GOL_MOD, 0},
        {"SEMI", F_SEMI, -24, 24, 0, 0, 0},
        {"TUNE", F_INT, -63, 63, 0, 0, "ct"},
    },
    .presets = GOLANA_PRESETS,
    .npresets = NELEM(GOLANA_PRESETS),
    .knob = {P_FCUT, P_FRES, P_ED_FLT, P_E3},   /* (Golana's PERFORM page: CUTOFF RESO EG INT LFO 1) */
    .poly = GOL_POLY,
    .note_on = gol_note_on,
    .render = gol_render,
    .block = gol_block,
};
