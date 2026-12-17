/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* The track's SHP (the matrix, ENV DEST, LFO DEST) on LOFI and WHEEL (shipping engines): LOFI's SHP moves its pulse width
 * (DUTY, in PLS and STEP), WHEEL's adds to its DRV. (With no SHP the sound is bit for bit what it was: the golden renders.)   build/host/shp_target_test */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"

static int bad;
static void schk(const char *what, int ok)
{
    printf("shp targets: %-76s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
}

/* SHP on LOFI (the pulse width) and WHEEL (the drive): a note's SHP moves them, SHP 0 leaves the sound as it was */
static uint64_t shp_hash(uint32_t eng, uint32_t pre, int amt, int set_e)
{
    int32_t o[CTL * 2];
    uint64_t h = 1469598103934665603ull;
    track_t *t;
    host_tracks_init();
    t = &trk[0];
    host_preset(t, eng, pre);
    for (uint32_t k = 0; k < NMSLOT; k++)
        t->p[P_M1SRC + 3u * k] = t->p[P_M1DST + 3u * k] = t->p[P_M1AMT + 3u * k] = 0;
    if (set_e == 1) { t->p[P_E1] = 0; t->p[P_E2] = 10; }          /* LOFI: PLS, a narrow duty */
    if (set_e == 2) { t->p[P_E6] = 0; }                           /* WHEEL: no drive of its own */
    t->p[P_M1SRC] = MS_VEL; t->p[P_M1DST] = MD_SHP; t->p[P_M1AMT] = (int16_t)amt;
    input_on(t, 60, 127);
    for (uint32_t b = 0; b < 40u; b++) {
        mix_block(o, CTL);
        for (uint32_t i = 0; i < CTL * 2u; i++) h = (h ^ (uint32_t)o[i]) * 1099511628211ull;
    }
    return h;
}

static void shp_targets(void)
{
    schk("LOFI: the SHP route moves the pulse width (the sound changes)", shp_hash(3, 0, 0, 1) != shp_hash(3, 0, 100, 1));
    schk("WHEEL: the SHP route adds drive (the sound changes)", shp_hash(7, 0, 0, 2) != shp_hash(7, 0, 100, 2));
}

int main(void)
{
    shp_targets();
    printf(bad ? "SHP TARGET TEST FAILED\n" : "SHP target test passed\n");
    return bad != 0;
}
