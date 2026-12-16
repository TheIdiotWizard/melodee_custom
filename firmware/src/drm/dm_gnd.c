/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Portions: the design of Ravel_FM1 (De-Pattern), GPL-3.0: the GND machines' design (firmware/app/rv_perc.c, GPL-3.0) */
/* GND: the three plainest machines, ported from Ravel's perc machines: a sine with a pitch ramp (SNGND), a noise
 * burst (NSGND) and a pulse of two levels (IMGND: up for UP at UVAL, then down for DOWN at DVAL; a click, a blip,
 * or a DC step for a filter to ring on). */

static void gnsn_trigger(drm_lane_t *t, dvoice_t *v)
{
    gnd_t *c = (gnd_t *)&v->ms;
    const int16_t *p = t->k;
    memset(c, 0, sizeof *c);
    c->kind = 0;
    c->inc = inc_tune(HZ(345.957), clamp(dm_tune(t), -48, 48));
    c->aenv = QONE;
    c->penv = QONE;
    c->ca = pi_f24(pi_dec(p[1], PI_MS(10), 1660));
    c->cp = pi_f24(pi_dec(p[3], PI_MS(3), 1417));
    c->ramp = p[2] * 4 * (QONE / 127);
    v->t = 0;
}
static void gnsn_render(drm_lane_t *t, dvoice_t *v, int32_t *out, uint32_t n)
{
    gnd_t *c = (gnd_t *)&v->ms;
    uint32_t i;
    (void)t;
    if (n > CTL)
        n = CTL;
    for (i = 0; i < n; i++) {
        uint32_t inc = (uint32_t)((uint64_t)c->inc * (uint32_t)(QONE + qm(c->ramp, c->penv)) >> 24);
        c->ph += inc;
        pi_out(v, out, i, qm(sine_i(c->ph) * 512, c->aenv));
        c->aenv = qm(c->aenv, c->ca);
        c->penv = qm(c->penv, c->cp);
    }
    v->t += n;
    if ((v->t > 882u && c->aenv < 8389) || v->t >= LIFE_B)
        dm_end(v);
}
static void gnns_trigger(drm_lane_t *t, dvoice_t *v)
{
    gnd_t *c = (gnd_t *)&v->ms;
    memset(c, 0, sizeof *c);
    c->kind = 1;
    c->aenv = QONE;
    c->ca = pi_f24(pi_dec(t->k[1], PI_MS(5), 1852));
    v->t = 0;
}
static void gnns_render(drm_lane_t *t, dvoice_t *v, int32_t *out, uint32_t n)
{
    gnd_t *c = (gnd_t *)&v->ms;
    uint32_t i;
    (void)t;
    if (n > CTL)
        n = CTL;
    for (i = 0; i < n; i++) {
        pi_out(v, out, i, qm(qm(pi_noise(v), c->aenv), Q24(0.8)));
        c->aenv = qm(c->aenv, c->ca);
    }
    v->t += n;
    if ((v->t > 882u && c->aenv < 8389) || v->t >= LIFE_B)
        dm_end(v);
}
static void gnim_trigger(drm_lane_t *t, dvoice_t *v)
{
    gnd_t *c = (gnd_t *)&v->ms;
    const int16_t *p = t->k;
    memset(c, 0, sizeof *c);
    c->kind = 2;
    c->up = (uint32_t)(p[2] * p[2] * 882 / 16129) + 2u;       /* (x^2 0.02 + 0.00005) s */
    c->dn = (uint32_t)(p[4] * p[4] * 882 / 16129) + 2u;
    c->uval = p[3] * (QONE / 127);
    c->dval = p[5] * (QONE / 127);
    v->t = 0;
}
static void gnim_render(drm_lane_t *t, dvoice_t *v, int32_t *out, uint32_t n)
{
    gnd_t *c = (gnd_t *)&v->ms;
    uint32_t i;
    (void)t;
    if (n > CTL)
        n = CTL;
    for (i = 0; i < n; i++) {
        uint32_t tt = v->t + i;
        pi_out(v, out, i, tt < c->up ? c->uval : tt < c->up + c->dn ? -c->dval : 0);
    }
    v->t += n;
    if (v->t >= c->up + c->dn)
        dm_end(v);
}
#define DM_GNSN_DEF {"SNGND", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 64), \
    PD("RAMP", F_INT, 0, 127, 0), PD("RDEC", F_INT, 0, 127, 40), PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0), \
    PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0)}, gnsn_trigger, gnsn_render, 2}
#define DM_GNNS_DEF {"NSGND", 1, 0, {PD("-", F_INT, 0, 0, 0), PD("DECAY", F_INT, 0, 127, 50), PD("-", F_INT, 0, 0, 0), \
    PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0), \
    PD("-", F_INT, 0, 0, 0)}, gnns_trigger, gnns_render, 2}
#define DM_GNIM_DEF {"IMGND", 1, 0, {PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0), PD("UP", F_INT, 0, 127, 20), \
    PD("UVAL", F_INT, 0, 127, 127), PD("DOWN", F_INT, 0, 127, 20), PD("DVAL", F_INT, 0, 127, 127), \
    PD("-", F_INT, 0, 0, 0), PD("-", F_INT, 0, 0, 0)}, gnim_trigger, gnim_render, 2}
