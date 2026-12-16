/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Portions: the design of Ravel_FM1 (De-Pattern), GPL-3.0: the P-I machines' design (firmware/app/rv_perc.c, GPL-3.0) */
/* P-I: physically informed drums, ported from Ravel's perc machines (rv_perc.c) to Melodee's integer lane models.
 * A mallet (a short low-passed noise burst, softer or harder) strikes a bank of modal resonators (two-pole sections,
 * each a mode of the body: a membrane, a bar, a wooden block, a cymbal), optionally with snare wires or a ring of
 * metal. Ravel's PTCH knob is TUNE (semitones from the machine's default pitch); its other knobs keep their order.
 *   PIBD  a bass drum head: PTCH DEC HARD HAMR TENS DAMP
 *   PISD  a snare: PTCH DEC HARD RING TENS RVOL RDEC
 *   PIMT  a tom: PTCH DEC HARD HAMR TUNE DAMP SIZE (POS fixed)
 *   PIRS  a rim / wood block: PTCH DEC HARD RING RVOL RDEC
 *   PIML  a metal bar: PTCH DEC HARD TENS
 *   PIMA  maracas (grains through a band pass): DEC GRNS GLEN SIZE HARD
 *   PIHH PIRC PICC  a hat, a ride and a crash: PTCH DEC (CLSN | HARD) RING AG AU (BR fixed) (CLOS | GRAB) */
/* the modes' ratios, Q16 (a membrane, a bar, a wood block, a cymbal) */
static const uint32_t PI_RAT[3][6] = {{65536, 104464, 139985, 150487, 173879, 191234},
                                      {65536, 180616, 354148, 585418, 874275, 1221591},
                                      {65536, 87163, 123208, 165150, 205127, 275251}};
static const uint32_t PI_CYM[8] = {65536, 92870, 122945, 148824, 179889, 216527, 251125, 300620};
enum { PIK_BD, PIK_SD, PIK_MT, PIK_RS, PIK_ML, PIK_HH, PIK_RC, PIK_CC, PIK_MA };

/* exp(-1 / smp), Q24 and Q30 (smp samples: the per-sample factor of a decay of that length) */
static int32_t pi_f24(uint32_t smp)
{
    int32_t x = (int32_t)(QONE / (smp < 16u ? 16u : smp));
    return QONE - x + (int32_t)(((int64_t)x * x) >> 25) - (int32_t)(((int64_t)x * x >> 24) * x >> 26) / 3;
}
static uint32_t pi_f30(uint32_t smp)
{
    int64_t x = (1LL << 30) / (int64_t)(smp < 16u ? 16u : smp);
    return (uint32_t)((1LL << 30) - x + ((x * x) >> 31));
}
/* lo samples x 2 ^ (k / 127 x span / 192): a decay from lo to lo x 2 ^ (span / 192) over a 0..127 knob */
static uint32_t pi_dec(int32_t k, uint32_t lo, int32_t span)
{
    return (uint32_t)(((uint64_t)lo * pow2_q16(clamp(k, 0, 127) * span / 127)) >> 16);
}
#define PI_MS(x) ((uint32_t)((x) * 44.1 + 0.5))     /* milliseconds to samples (constants) */


static void pi_mode(pimod_t *c, uint32_t k, uint32_t inc, uint32_t dec_smp, int32_t amp)
{
    c->inc[k] = inc;
    c->r[k] = pi_f30(dec_smp);
    c->amp[k] = amp;
}
/* a block's coefficients of mode k at its increment (Q29 / Q30 / Q24), and one sample of the mode at input x */
static inline int32_t pi_run(pimod_t *c, uint32_t k, int32_t b1, int32_t b2, int32_t g, int32_t x)
{
    int32_t y = (int32_t)(((int64_t)b1 * c->y1[k] >> 29) + ((int64_t)b2 * c->y2[k] >> 30) + ((int64_t)g * x >> 24));
    c->y2[k] = c->y1[k];
    c->y1[k] = y;
    return y;
}
static inline void pi_coef(const pimod_t *c, uint32_t k, uint32_t inc, int32_t *b1, int32_t *b2, int32_t *g)
{
    int64_t r = c->r[k];
    inc = inc > 0x7600u << 16 ? 0x7600u << 16 : inc < HZ(20) ? HZ(20) : inc;
    *b1 = (int32_t)(r * sine_i(inc + 0x40000000u) >> 15);
    *b2 = -(int32_t)(r * r >> 30);
    *g = (int32_t)((int64_t)c->amp[k] * sine_i(inc) >> 15);
}
static inline int32_t pi_noise(dvoice_t *v) { return dnoise(v) * 512; }   /* Q24 +-1 */
static inline void pi_out(dvoice_t *v, int32_t *out, uint32_t i, int32_t y)    /* y: Q24, 1.0 = a reference sample */
{
    uint32_t tt = v->t + i;
    int32_t x = clamp((int32_t)(((int64_t)y * DM_FLOAT1) >> 24), -4 * 32768, 4 * 32768);
    if (tt >= LIFE_A)                                                         /* the 6 s limit fades out, as the M1-C's */
        x = tt >= LIFE_B ? 0 : (int32_t)((int64_t)x * (int32_t)(LIFE_B - tt) / (int32_t)(LIFE_B - LIFE_A));
    dm_put(v, out, i, x);
}
/* a cutoff in dsvf units (3588 an octave from 30 Hz), kept in range */
static int32_t pi_cut_hz(int32_t units, int32_t add) { return clamp(units + add, 0, 127 * 256); }

/* ---- the modal machines: a struck body */
static void pim_trigger(drm_lane_t *t, dvoice_t *v, uint32_t kind)
{
    pimod_t *c = (pimod_t *)&v->ms;
    const int16_t *p = t->k;
    static const uint32_t F0[5] = {HZ(51.779), HZ(249.425), HZ(108.806), HZ(909.984), HZ(526.833)};
    int32_t size = kind == PIK_MT ? qknob(p[6]) : QONE / 2, hard = qknob(p[2]);
    int32_t hamr = kind == PIK_BD || kind == PIK_MT ? qknob(p[3]) : Q24(0.3);
    int32_t tens = kind == PIK_BD || kind == PIK_SD ? qknob(p[4]) : kind == PIK_ML ? qknob(p[3]) : Q24(0.2);
    int32_t damp = kind == PIK_BD || kind == PIK_MT ? qknob(p[5]) : Q24(0.2);
    int32_t tune = kind == PIK_MT ? qknob(p[4]) : QONE / 2, pos = kind == PIK_MT ? qknob(p[7]) : Q24(0.2);
    int32_t ring = kind == PIK_SD || kind == PIK_RS ? qknob(p[3]) : 0;
    int32_t rvol = kind == PIK_SD ? qknob(p[5]) : kind == PIK_RS ? qknob(p[4]) : 0;
    int32_t rdec = kind == PIK_SD ? p[6] : kind == PIK_RS ? p[5] : 0;
    uint32_t dec = pi_dec(p[1], PI_MS(60), kind == PIK_ML ? 1225 : 971), inc0 = inc_tune(F0[kind], clamp(dm_tune(t), -48, 48));
    const uint32_t *rat = kind == PIK_ML ? PI_RAT[1] : kind == PIK_RS ? PI_RAT[2] : PI_RAT[0];
    uint32_t k;
    memset(c, 0, sizeof *c);
    c->kind = (uint8_t)kind;
    dec = (uint32_t)((uint64_t)dec * (Q24(0.6) + qm(size, Q24(0.8))) >> 24);
    if (kind == PIK_MT)                                   /* SIZE: a bigger drum is lower */
        inc0 = (uint32_t)(((uint64_t)inc0 * pow2_q16(-(p[6] * 2 - 127) * 115 / 127)) >> 16);   /* 2 ^ (-1.2 (size - 0.5)) */
    c->inc0 = inc0;
    c->nm = 6;
    for (k = 0; k < 6u; k++) {
        int32_t r = (int32_t)rat[k], w;
        if (kind != PIK_ML && kind != PIK_RS)             /* TUNE: from the ideal membrane toward a harmonic one */
            r += (int32_t)((int64_t)(((int32_t)(k + 1u) << 16) - r) * (tune - QONE / 2) / QONE * 6 / 10);
        w = k == 0 ? QONE - qm(pos, Q24(0.6)) : (k & 1u ? Q24(0.5) + pos : Q24(0.6) - qm(pos, Q24(0.3)));
        pi_mode(c, k, (uint32_t)(((uint64_t)inc0 * (uint32_t)r) >> 16), 1u, 0);
        /* the mode's decay in samples: dec (1 - 0.8 DAMP) / (1 + k (0.35 + DAMP)), as Ravel's seconds */
        c->r[k] = pi_f30((uint32_t)(((uint64_t)dec * (uint32_t)(QONE - qm(damp, Q24(0.8))) >> 24) * (uint32_t)QONE /
                                    (uint32_t)(QONE + (int32_t)k * (Q24(0.35) + damp))));
        c->amp[k] = qm(w, k == 0 ? QONE : (int32_t)((int64_t)Q24(0.6) * QONE / (QONE + (int32_t)k * Q24(0.3))));
    }
    if (ring) {                                           /* RING: metal that rings on (the snare's shell, the rim) */
        pi_mode(c, 6, (uint32_t)((uint64_t)inc0 * 355860u >> 16), dec * 3u / 2u, qm(ring, Q24(0.3)));
        pi_mode(c, 7, (uint32_t)((uint64_t)inc0 * 518390u >> 16), dec * 6u / 5u, qm(ring, Q24(0.2)));
        c->nm = 8;
    }
    c->hard = hard;
    c->rvol = rvol;
    c->tens = tens;
    c->exc = QONE;
    c->cx = pi_f24(PI_MS(0.4) + (uint32_t)((uint64_t)hamr * PI_MS(4.0) >> 24));
    c->nenv = QONE;
    c->penv = QONE;
    c->cpn = pi_f24(PI_MS(40));
    c->cr = pi_f24(pi_dec(rdec, PI_MS(30), 779));
    dsvf_coef(&c->f1, pi_cut_hz(11919 + (int32_t)((int64_t)17940 * (QONE - hamr) >> 24), (int32_t)((int64_t)7176 * hard >> 24)), 23);
    dsvf_coef(&c->f2, 22895 + 4079 * rdec / 127, 51);
    v->t = 0;
}
static void pim_render(drm_lane_t *t, dvoice_t *v, int32_t *out, uint32_t n)
{
    pimod_t *c = (pimod_t *)&v->ms;
    int32_t b1[PI_NM], b2[PI_NM], g[PI_NM];
    uint32_t i, k;
    int32_t aenv;
    (void)t;
    if (n > CTL)
        n = CTL;
    for (k = 0; k < c->nm; k++) {
        uint32_t inc = c->inc[k];
        if (k < 6u && c->kind != PIK_ML && c->kind != PIK_RS && c->tens)     /* TENS: the pitch glide */
            inc = (uint32_t)((uint64_t)inc * (uint32_t)(QONE + qm(qm(c->tens, Q24(0.25)), c->penv)) >> 24);
        pi_coef(c, k, inc, &b1[k], &b2[k], &g[k]);
    }
    for (i = 0; i < n; i++) {
        int32_t x = 0, y = 0;
        if (c->exc > 8389) {                                           /* the mallet: a soft or hard burst */
            int32_t bp, hp;
            x = qm(qm(qm(c->hard, pi_noise(v)), Q24(0.6)) + QONE, c->exc);
            x = qm(x, Q24(0.6) + qm(c->hard, Q24(1.2)));
            x = dsvf_tick(&c->f1, x, &c->ic[0], &c->ic[1], &bp, &hp);
            c->exc = qm(c->exc, c->cx);
        } else {
            c->exc = 0;
        }
        for (k = 0; k < c->nm; k++)
            y += pi_run(c, k, b1[k], b2[k], g[k], x);
        if (c->rvol) {                                                 /* the snare wires: noise that follows the drum */
            int32_t bp, hp;
            dsvf_tick(&c->f2, pi_noise(v), &c->ic[2], &c->ic[3], &bp, &hp);
            y += qm(qm(bp, c->rvol), qm(c->nenv, Q24(0.4) + 2 * qabs(c->y1[0])));
            c->nenv = qm(c->nenv, c->cr);
        }
        c->penv = qm(c->penv, c->cpn);
        pi_out(v, out, i, qm(qsat(qm(y, Q24(0.9))), Q24(0.7)));
    }
    aenv = qabs(c->y1[0]) + qabs(c->y1[1]) + c->exc + (c->rvol ? qm(qm(c->nenv, c->rvol), Q24(0.2)) : 0);
    v->t += n;
    if ((v->t > 882u && aenv < 8389) || v->t >= LIFE_B)
        dm_end(v);
}

/* ---- the cymbals: eight inharmonic modes, a noise wash, two filters */
static void pic_trigger(drm_lane_t *t, dvoice_t *v, uint32_t kind)
{
    pimod_t *c = (pimod_t *)&v->ms;
    const int16_t *p = t->k;
    uint32_t inc0 = inc_tune(kind == PIK_HH ? HZ(3400) : kind == PIK_RC ? HZ(1400) : HZ(900), clamp(dm_tune(t), -48, 48)), k;
    uint32_t dec = pi_dec(p[1], PI_MS(30), kind == PIK_HH ? 1084 : 1468);
    int32_t ringq = qknob(p[3]), hard = kind == PIK_HH ? QONE / 2 : qknob(p[2]), ag = qknob(p[4]), br = qknob(p[6]);
    memset(c, 0, sizeof *c);
    c->kind = (uint8_t)kind;
    c->nm = 8;
    c->inc0 = inc0;
    c->dec_smp = dec;
    c->grab = kind == PIK_HH ? pi_dec(p[7], PI_MS(20), 1388) : p[7] >= 126 ? 0xFFFFFFFFu : pi_dec(p[7], PI_MS(20), 1388);
    for (k = 0; k < 8u; k++) {
        uint32_t d = (uint32_t)(((uint64_t)dec * (uint32_t)(Q24(0.3) + qm(ringq, Q24(0.7))) >> 24) * 100u / (100u + k * 12u));
        pi_mode(c, k, (uint32_t)((uint64_t)inc0 * PI_CYM[k] >> 16) + (uint32_t)((uint64_t)inc0 * k * 3u / 1000u), d,
                qm(Q24(0.25), k < 3u ? Q24(0.6) + qm(br, Q24(0.8)) : QONE));
    }
    c->hard = hard;
    c->clsn = kind == PIK_HH ? qknob(p[2]) : 0;
    c->ag = ag;
    c->exc = QONE;
    c->cx = pi_f24(PI_MS(0.8) + (uint32_t)((uint64_t)(QONE - hard) * PI_MS(4.0) >> 24));
    c->nenv = QONE;
    c->cr = pi_f24(dec / 2u);
    dsvf_coef(&c->f1, 25330 + 4770 * p[4] / 127, 36);
    dsvf_coef(&c->f2, clamp(32500 - 8970 * p[5] / 127, 0, 127 * 256), 36);
    c->held = 0;
    v->t = 0;
}
static void pic_render(drm_lane_t *t, dvoice_t *v, int32_t *out, uint32_t n)
{
    pimod_t *c = (pimod_t *)&v->ms;
    int32_t b1[PI_NM], b2[PI_NM], g[PI_NM], aenv;
    uint32_t i, k;
    (void)t;
    if (n > CTL)
        n = CTL;
    if (!c->held && v->t > c->grab) {                                  /* CLOS / GRAB: the hand stops it */
        c->held = 1;
        for (k = 0; k < 8u; k++)
            c->r[k] = pi_f30(PI_MS(20));
    }
    for (k = 0; k < 8u; k++)
        pi_coef(c, k, c->inc[k], &b1[k], &b2[k], &g[k]);
    for (i = 0; i < n; i++) {
        int32_t x = 0, y = 0, ns = pi_noise(v), bp, hp;
        if (c->exc > 8389) {
            x = qm(qm(ns, c->exc), Q24(0.8) + c->hard);
            c->exc = qm(c->exc, c->cx);
        } else {
            c->exc = 0;
        }
        for (k = 0; k < 8u; k++)
            y += pi_run(c, k, b1[k], b2[k], g[k], x);
        y += qm(qm(ns, c->nenv), Q24(0.15) + qm(c->clsn, Q24(0.4)));            /* the wash */
        if (c->clsn)                                                     /* CLSN: the two cymbals touching */
            y = qm(y, QONE - qm(qm(c->clsn, Q24(0.5)), (ns >> 1) + QONE / 2));
        dsvf_tick(&c->f1, y, &c->ic[0], &c->ic[1], &bp, &hp);
        y += qm(hp, c->ag - Q24(0.3));                                    /* AG: the highs up */
        y = dsvf_tick(&c->f2, y, &c->ic[2], &c->ic[3], &bp, &hp);       /* AU: the highs down */
        c->nenv = qm(c->nenv, c->cr);
        pi_out(v, out, i, qsat(qm(y, Q24(1.2))));
    }
    aenv = c->nenv + c->exc + qabs(c->y1[0]) + qabs(c->y1[3]);
    v->t += n;
    if ((v->t > 882u && aenv < 8389) || v->t >= LIFE_B)
        dm_end(v);
}

/* ---- the maracas: grains of noise through a resonant band pass */
static void pima_trigger(drm_lane_t *t, dvoice_t *v)
{
    pimod_t *c = (pimod_t *)&v->ms;
    const int16_t *p = t->k;
    memset(c, 0, sizeof *c);
    c->kind = PIK_MA;
    c->hard = qknob(p[5]);
    c->ce = pi_f24(pi_dec(p[1], PI_MS(50), 830));                       /* the shake's own decay */
    c->e = QONE;
    c->grns = (200 + p[2] * 3000 / 127) * 16;                           /* grains a second (x 16: Q4) */
    c->glen = pi_f24(pi_dec(p[3], 22u, 830) / 1u);
    dsvf_coef(&c->f1, clamp(22895 + 7176 * (64 - p[4]) / 127 + 299 * clamp(dm_tune(t), -48, 48), 0, 127 * 256),
              102 + 24 * p[5] / 127);
    c->xenv = 0;
    v->t = 0;
}
static void pima_render(drm_lane_t *t, dvoice_t *v, int32_t *out, uint32_t n)
{
    pimod_t *c = (pimod_t *)&v->ms;
    uint32_t i;
    (void)t;
    if (n > CTL)
        n = CTL;
    for (i = 0; i < n; i++) {
        int32_t ns = pi_noise(v), bp, hp, y;
        int32_t u = (pi_noise(v) >> 1) + QONE / 2;                       /* 0..1 */
        if (u < (int32_t)(((int64_t)c->grns * c->e) >> 4) / 44100)         /* a grain hits */
            c->xenv = Q24(0.5) + ((((pi_noise(v) >> 1) + QONE / 2)) >> 1);
        dsvf_tick(&c->f1, qm(ns, c->xenv), &c->ic[0], &c->ic[1], &bp, &hp);
        y = qm(qm(bp, QONE - qm(c->hard, Q24(0.4))) + qm(qm(ns, c->xenv), qm(c->hard, Q24(0.4))), Q24(1.6));
        c->xenv = qm(c->xenv, c->glen);
        c->e = qm(c->e, c->ce);
        pi_out(v, out, i, y);
    }
    v->t += n;
    if ((v->t > 882u && c->e < 8389) || v->t >= LIFE_B)
        dm_end(v);
}

static void pibd_trigger(drm_lane_t *t, dvoice_t *v) { pim_trigger(t, v, PIK_BD); }
static void pisd_trigger(drm_lane_t *t, dvoice_t *v) { pim_trigger(t, v, PIK_SD); }
static void pimt_trigger(drm_lane_t *t, dvoice_t *v) { pim_trigger(t, v, PIK_MT); }
static void pirs_trigger(drm_lane_t *t, dvoice_t *v) { pim_trigger(t, v, PIK_RS); }
static void piml_trigger(drm_lane_t *t, dvoice_t *v) { pim_trigger(t, v, PIK_ML); }
static void pihh_trigger(drm_lane_t *t, dvoice_t *v) { pic_trigger(t, v, PIK_HH); }
static void pirc_trigger(drm_lane_t *t, dvoice_t *v) { pic_trigger(t, v, PIK_RC); }
static void picc_trigger(drm_lane_t *t, dvoice_t *v) { pic_trigger(t, v, PIK_CC); }

/* TUNE DECAY + the machine's own (Ravel's defaults); "-" where it has none */
#define DM_PIBD_DEF {"BDPI", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 64), \
    PD("HARD", F_INT, 0, 127, 64), PD("HAMR", F_INT, 0, 127, 40), PD("TENS", F_INT, 0, 127, 40), \
    PD("DAMP", F_INT, 0, 127, 30), PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0)}, pibd_trigger, pim_render, 2}
#define DM_PISD_DEF {"SDPI", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 50), \
    PD("HARD", F_INT, 0, 127, 64), PD("RING", F_INT, 0, 127, 20), PD("TENS", F_INT, 0, 127, 30), \
    PD("RVOL", F_INT, 0, 127, 80), PD("RDEC", F_INT, 0, 127, 50), PD("-", F_INT, 0, 0, 0)}, pisd_trigger, pim_render, 2}
#define DM_PIMT_DEF {"MTPI", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 64), \
    PD("HARD", F_INT, 0, 127, 64), PD("HAMR", F_INT, 0, 127, 40), PD("TUNE2", F_INT, 0, 127, 64), \
    PD("DAMP", F_INT, 0, 127, 20), PD("SIZE", F_INT, 0, 127, 64), PD("POS", F_INT, 0, 127, 30)}, pimt_trigger, pim_render, 2}
#define DM_PIRS_DEF {"RSPI", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 40), \
    PD("HARD", F_INT, 0, 127, 80), PD("RING", F_INT, 0, 127, 40), PD("RVOL", F_INT, 0, 127, 40), \
    PD("RDEC", F_INT, 0, 127, 50), PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0)}, pirs_trigger, pim_render, 2}
#define DM_PIML_DEF {"MLPI", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 80), \
    PD("HARD", F_INT, 0, 127, 64), PD("TENS", F_INT, 0, 127, 20), PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0), \
    PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0)}, piml_trigger, pim_render, 2}
#define DM_PIMA_DEF {"MAPI", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 50), \
    PD("GRNS", F_INT, 0, 127, 64), PD("GLEN", F_INT, 0, 127, 40), PD("SIZE", F_INT, 0, 127, 64), \
    PD("HARD", F_INT, 0, 127, 64), PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0)}, pima_trigger, pima_render, 2}
#define DM_PIHH_DEF {"HHPI", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 40), \
    PD("CLSN", F_INT, 0, 127, 30), PD("RING", F_INT, 0, 127, 64), PD("AG", F_INT, 0, 127, 64), \
    PD("AU", F_INT, 0, 127, 30), PD("BR", F_INT, 0, 127, 30), PD("CLOS", F_INT, 0, 127, 20)}, pihh_trigger, pic_render, 2}
#define DM_PIRC_DEF {"RCPI", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 100), \
    PD("HARD", F_INT, 0, 127, 40), PD("RING", F_INT, 0, 127, 80), PD("AG", F_INT, 0, 127, 64), \
    PD("AU", F_INT, 0, 127, 30), PD("BR", F_INT, 0, 127, 30), PD("GRAB", F_INT, 0, 127, 127)}, pirc_trigger, pic_render, 2}
#define DM_PICC_DEF {"CCPI", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 100), \
    PD("HARD", F_INT, 0, 127, 80), PD("RING", F_INT, 0, 127, 60), PD("AG", F_INT, 0, 127, 70), \
    PD("AU", F_INT, 0, 127, 20), PD("BR", F_INT, 0, 127, 40), PD("GRAB", F_INT, 0, 127, 127)}, picc_trigger, pic_render, 2}
