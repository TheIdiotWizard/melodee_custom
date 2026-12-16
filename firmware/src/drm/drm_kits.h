/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* DRM's factory kits (eng_drum.c drm_kit_put): for KICK SNARE CLAP HATCL HATOP TOM RIM BELL, a model and its seven
 * stored knobs in drm_knob's order (the model's own, the dropped one left out), then the lane's LEVEL (P_LN), set so
 * every lane sits where the 808 kit's did (tests/drm_test.c checks them). The presets' order is the kits' (stored:
 * append only). SUB and HOUSE take the 808's and 909's places, MD EFM the FM kit's, LO-FI the CR78's and SID's
 * (drm_upgrade). */
enum { DRMK_SUB, DRMK_HOUSE, DRMK_EFM, DRMK_TECHNO, DRMK_PIKIT, DRMK_MDMIX, DRMK_PIHAND, DRMK_LOFI, DRMK_GND, DRMK_PIMETAL };
#define L(m, a, b, c, d, e, f, g, lv) {DM_##m, {a, b, c, d, e, f, g}, lv}
static const drm_lane_def_t DRM_KITS[][DV_NLANE] = {
    [DRMK_SUB] = {          /* deep and round, after the 808: a long low kick, a bright snare, a cowbell */
        L(BDTRX, -7, 100, 30, 40, 8, 6, 10, 125),  L(SDTRX, 0, 20, 110, 20, 0, 64, 70, 127),
        L(CPTRX, 10, 100, 56, 7, 43, 56, 0, 127),  L(CHTRX, 0, 8, 0, 0, 127, 0, 0, 120),
        L(OHTRX, 0, 61, 57, 8, 127, 0, 0, 100),    L(TMTRX, 0, 60, 48, 102, 64, 0, 0, 115),
        L(RSTRX, -4, 10, 0, 0, 0, 0, 0, 100),      L(CBTRX, 0, 48, 127, 127, 0, 0, 105, 127),
    },
    [DRMK_HOUSE] = {        /* punchy, after the 909: a short clipped kick, a snappy snare, a ride */
        L(BDTRX, -3, 60, 50, 30, 40, 20, 40, 127), L(SDTRX, 2, 12, 127, 40, 20, 64, 92, 127),
        L(CPTRX, 10, 110, 56, 20, 43, 40, 0, 117), L(CHTRX, 0, 12, 0, 20, 127, 10, 0, 119),
        L(OHTRX, 0, 70, 57, 20, 127, 10, 0, 100),  L(TMTRX, 3, 50, 60, 90, 64, 0, 0, 120),
        L(RSTRX, 0, 10, 20, 0, 0, 0, 0, 96),      L(CYTRX, 0, 60, 127, 93, 107, 127, 0, 119),
    },
    [DRMK_EFM] = {          /* the FM machines as they come: glassy, metallic */
        L(BDEFM, -13, 68, 10, 29, 5, 4, 24, 127),  L(SDEFM, -9, 60, 14, 79, 0, 5, 29, 117),
        L(CPEFM, 24, 45, 91, 30, 75, 36, 61, 122), L(HHEFM, -2, 30, 0, 0, 3, 12, 26, 127),
        L(HHEFM, -2, 80, 0, 0, 3, 12, 26, 125),    L(TMEFM, 12, 85, 62, 36, 64, 4, 45, 119),
        L(RSEFM, 1, 10, 8, 15, 38, 21, 59, 112),   L(CBEFM, -2, 61, 92, 56, 17, 112, 42, 127),
    },
    [DRMK_TECHNO] = {       /* Plaits' kick and snare, metal hats, a roomy clap, a skin tom */
        L(BOOM, 0, 70, 50, 60, 0, 0, 0, 124),      L(SNAP, 0, 50, 64, 70, 0, 0, 0, 127),
        L(CPTRX, 10, 100, 56, 30, 43, 70, 40, 112), L(METAL, 0, 25, 90, 30, 0, 0, 0, 127),
        L(METAL, 0, 75, 80, 40, 0, 0, 0, 115),     L(SKIN, 0, 60, 64, 20, 40, 30, 24, 125),
        L(CLTRX, 0, 40, 0, 0, 64, 40, 0, 86),     L(CYTRX, 0, 70, 127, 93, 107, 127, 0, 118),
    },
    [DRMK_PIKIT] = {          /* Ravel's PI KIT: a struck head, a snare with wires, maracas, hats and a ride, a tom, a wood rim */
        L(BDPI, 0, 64, 64, 40, 40, 30, 0, 125), L(SDPI, 0, 50, 64, 20, 30, 80, 50, 127),
        L(MAPI, 0, 30, 80, 30, 64, 64, 0, 110), L(HHPI, 0, 25, 30, 64, 64, 30, 20, 88),
        L(HHPI, 0, 70, 30, 80, 64, 30, 127, 105), L(MTPI, 0, 64, 64, 40, 64, 20, 64, 120),
        L(RSPI, 0, 40, 80, 40, 40, 50, 0, 100), L(RCPI, 0, 100, 40, 80, 64, 30, 127, 100),
    },
    [DRMK_MDMIX] = {          /* Ravel's MD MIX: a TRX kick and clap, a P-I snare, an EFM hat, a TRX open hat, a P-I tom and metal bar */
        L(BDTRX, -7, 100, 30, 40, 8, 6, 10, 125), L(SDPI, 0, 50, 64, 30, 30, 80, 50, 127),
        L(CPTRX, 10, 100, 56, 7, 43, 56, 0, 127), L(HHEFM, -2, 30, 0, 0, 3, 12, 26, 127),
        L(OHTRX, 0, 61, 57, 8, 127, 0, 0, 100), L(MTPI, -5, 70, 64, 40, 64, 20, 64, 120),
        L(RSTRX, -4, 10, 0, 0, 0, 0, 0, 100), L(MLPI, 0, 80, 64, 20, 0, 0, 0, 110),
    },
    [DRMK_PIHAND] = {         /* hand percussion from physical models: a big skin, a wood block, maracas, a tom, a bar */
        L(MTPI, -12, 90, 70, 30, 64, 30, 90, 125), L(RSPI, 5, 30, 100, 40, 40, 50, 0, 110),
        L(MAPI, 0, 25, 90, 20, 64, 90, 0, 110), L(MAPI, 5, 15, 70, 15, 40, 64, 0, 110),
        L(MAPI, 2, 60, 50, 50, 64, 40, 0, 105), L(MTPI, 3, 50, 64, 40, 64, 20, 64, 120),
        L(RSPI, -5, 20, 90, 60, 0, 0, 0, 80), L(MLPI, 7, 100, 64, 20, 0, 0, 0, 100),
    },
    [DRMK_LOFI] = {         /* dusty: a dirty short kick, a clipped low snare, dark hats */
        L(B2TRX, -2, 60, 30, 10, 10, 60, 30, 127),  L(SDTRX, -3, 25, 80, 0, 20, 40, 110, 127),
        L(CPTRX, 5, 90, 56, 10, 30, 30, 0, 127),    L(CHTRX, 0, 10, 0, 0, 70, 0, 0, 116),
        L(OHTRX, 0, 55, 57, 0, 70, 0, 0, 98),      L(CGTRX, 0, 30, 30, 29, 105, 60, 107, 127),
        L(RSTRX, -4, 10, 60, 0, 0, 0, 0, 98),      L(CLTRX, 0, 50, 0, 0, 64, 0, 0, 114),
    },
    [DRMK_GND] = {           /* the plainest voices: a falling sine, bursts of noise, clicks (Ravel's GND machines) */
        L(SNGND, -17, 60, 60, 40, 0, 0, 0, 125), L(NSGND, 0, 45, 0, 0, 0, 0, 0, 110),
        L(NSGND, 0, 28, 0, 0, 0, 0, 0, 100), L(NSGND, 0, 8, 0, 0, 0, 0, 0, 90),
        L(NSGND, 0, 40, 0, 0, 0, 0, 0, 85), L(SNGND, -8, 50, 30, 40, 0, 0, 0, 125),
        L(IMGND, 0, 0, 4, 127, 6, 90, 0, 100), L(SNGND, 12, 90, 0, 40, 0, 0, 0, 110),
    },
    [DRMK_PIMETAL] = {        /* metal and wood: a bar for a kick, a ringing snare, a crash for the open hat, a ride */
        L(MLPI, -19, 70, 64, 60, 0, 0, 0, 125), L(SDPI, 0, 40, 100, 100, 30, 60, 60, 125),
        L(RSPI, 7, 20, 100, 70, 70, 40, 0, 110), L(HHPI, 3, 30, 60, 90, 90, 40, 20, 88),
        L(CCPI, 0, 60, 80, 60, 70, 20, 127, 100), L(MLPI, -7, 60, 64, 30, 0, 0, 0, 120),
        L(RSPI, 5, 15, 110, 80, 0, 0, 0, 100), L(RCPI, 2, 120, 60, 100, 80, 30, 127, 100),
    },
};
#undef L
/* {TUNE, DECY, ACC, DRV}: the track's knobs; the sound's envelope (held: the lanes are their own) */
static const preset_t DRUM_PRESETS[] = {
    {"SUB", {0, 64, 100, 0, 0, 0, 0, 0}, {0, 100, 127, 100}, 0, 0},
    {"HOUSE", {0, 64, 100, 0, 0, 0, 0, 0}, {0, 100, 127, 100}, 0, 0},
    {"MD EFM", {0, 64, 100, 0, 0, 0, 0, 0}, {0, 100, 127, 100}, 0, 0},
    {"TECHNO", {0, 64, 100, 0, 0, 0, 0, 0}, {0, 100, 127, 100}, 0, 0},
    {"PI KIT", {0, 64, 100, 0, 0, 0, 0, 0}, {0, 100, 127, 100}, 0, 0},
    {"MD MIX", {0, 64, 100, 0, 0, 0, 0, 0}, {0, 100, 127, 100}, 0, 0},
    {"PI HAND", {0, 64, 100, 0, 0, 0, 0, 0}, {0, 100, 127, 100}, 0, 0},
    {"LO-FI", {0, 64, 80, 10, 0, 0, 0, 0}, {0, 100, 127, 100}, 0, 0},
    {"GND", {0, 64, 100, 0, 0, 0, 0, 0}, {0, 100, 127, 100}, 0, 0},
    {"PI METAL", {0, 64, 100, 0, 0, 0, 0, 0}, {0, 100, 127, 100}, 0, 0},
};
_Static_assert(sizeof DRM_KITS / sizeof DRM_KITS[0] == sizeof DRUM_PRESETS / sizeof DRUM_PRESETS[0], "a kit a preset");
