/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* LFO B and SLEW (core.h P_LSLEW, P_L2RATE, P_L2WAVE; voice.c track_lfo2_tick, lfo_slew; mod.c MS_LFO2), same sources as
 * the firmware (hostsim.c):   build/host/lfob_test   (run_tests.sh)
 *  1. the layout: three ids just before P_E0, P_COUNT 127; the stored layouts of the bank record stay as before LFO B
 *     (a MIDI-only track's block, a song sound) and a store of the old count reads the new ids as their defaults
 *  2. SLEW 0 leaves LFO A exactly as it was; SLEW glides it (a square wave's step becomes a ramp), more SLEW glides more
 *  3. LFO B: a matrix source of its own (RATE, WAVE, free running, bipolar), computed only while a slot uses it; it
 *     takes the same SLEW; its S&H does not touch the shared generator; it restarts with a fresh phrase (TRIG NOTE)
 *  4. an older project (np 124) and template load with the three ids at their defaults, every other value in place */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"

static int bad;
static void lchk(const char *what, int ok)
{
    printf("LFO B: %-80s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
}

static void layout(void)
{
    lchk("P_LSLEW, P_L2RATE, P_L2WAVE sit just before P_E0; P_COUNT 127",
          P_STROKE + 1 == P_LSLEW && P_LSLEW + 1 == P_L2RATE && P_L2RATE + 1 == P_L2WAVE && P_L2WAVE + 1 == P_E0 &&
          P_E0 == 119 && P_COUNT == 127 && P_COUNT_PRE_LFOB == 124);
    lchk("bank record: the MIDI-only block and the song sound keep their pre-LFO-B width",
          BANKL_TRK_BYTES == 125u && SOUND_WIRE == 124u + 22u + FP_SIZE + 1u);
    lchk("defaults: SLEW 0, B RATE 60, B WAVE SIN; the matrix source list ends LFOB",
          TP[P_LSLEW].def == 0 && TP[P_L2RATE].def == 60 && TP[P_L2WAVE].def == 0 && !strcmp(N_MSRC[MS_LFO2], "LFOB") &&
          !strcmp(N_MSRC[MS_ENV2], "ENV2") && !strcmp(N_MSRC[MS_LFO], "LFOA") && !strcmp(N_MSRC[MS_ENV], "ENV1") && MS_N == 13);
    {   /* a store of the old count: the first 116 in place, the three new ids default, the engine values after */
        int16_t in[124], def[P_COUNT], out[P_COUNT];
        uint32_t i, ok = 1;
        for (i = 0; i < P_COUNT; i++) def[i] = (int16_t)(1000 + i);
        for (i = 0; i < 124u; i++) in[i] = (int16_t)i;
        params_by_count(out, in, 124u, def);
        for (i = 0; i < P_LSLEW; i++) ok &= out[i] == (int16_t)i;
        for (i = P_LSLEW; i < P_E0; i++) ok &= out[i] == def[i];
        for (i = 0; i < 8u; i++) ok &= out[P_E0 + i] == (int16_t)(116u + i);
        lchk("params_by_count(124): old ids kept, the LFO B ids default, E0..E7 follow", ok);
    }
    {   /* a song sound in a bank: written at the old width, read back with the new ids at their defaults */
        static song_sound_t a, b;
        uint8_t w[sizeof(song_sound_t)];
        uint32_t i, ok = 1;
        memset(&a, 0, sizeof a);
        for (i = 0; i < P_COUNT; i++) a.p[i] = (uint8_t)(64 + i % 50u);
        a.engine = 3; a.preset = 9; strcpy(a.name, "SOUND");
        song_sound_to_wire(w, &a);
        song_sound_from_wire(&b, w);
        for (i = 0; i < P_LSLEW; i++) ok &= b.p[i] == a.p[i];
        for (i = P_LSLEW; i < P_E0; i++) ok &= b.p[i] == (uint8_t)(TP[i].def + 64);
        for (i = 0; i < 8u; i++) ok &= b.p[P_E0 + i] == a.p[P_E0 + i];
        ok &= b.engine == 3 && b.preset == 9 && !strcmp(b.name, "SOUND") && !memcmp(&b.patch, &a.patch, sizeof a.patch);
        lchk("song sound: wire round trip keeps everything but the three LFO B ids", ok);
    }
}

static track_t *fresh(void)
{
    host_tracks_init();
    track_t *t = &trk[0];
    host_preset(t, 2, 0);
    for (uint32_t k = 0; k < NMSLOT; k++)
        t->p[P_M1SRC + 3u * k] = t->p[P_M1DST + 3u * k] = t->p[P_M1AMT + 3u * k] = 0;
    t->lfo_ph = t->lfo2_ph = 0; t->lfo_rnd = t->lfo2_rnd = 0; t->lfo_sl = t->lfo2_sl = 0;
    t->lfo_fade = 32767;
    return t;
}

static void slew(void)
{
    track_t *t = fresh();
    int32_t hold[600];
    uint32_t i, exact = 1, steps0 = 0, steps40 = 0, steps100 = 0;
    int32_t big0 = 0, big40 = 0, big100 = 0;
    t->p[P_LWAVE] = 3;                                  /* SQR */
    t->p[P_LRATE] = 110; t->p[P_LSYNC] = 0; t->p[P_LPOL] = 0;   /* a few cycles in 600 blocks */
    for (uint32_t pass = 0; pass < 3u; pass++) {
        int32_t prev = 0, big = 0;
        uint32_t steps = 0;
        t->p[P_LSLEW] = (int16_t)(pass == 0 ? 0 : pass == 1 ? 40 : 100);
        t->lfo_ph = 0; t->lfo_sl = 0;
        for (i = 0; i < 600u; i++) {
            track_lfo_tick(t);
            hold[i] = t->lfo_val;
            if (pass == 0) exact &= t->lfo_val == (t->lfo_ph < 0x80000000u ? 32767 : -32767);
            if (i) { int32_t d = hold[i] > prev ? hold[i] - prev : prev - hold[i]; if (d > big) big = d; steps += d > 20000; }
            prev = hold[i];
        }
        if (pass == 0) { big0 = big; steps0 = steps; }
        else if (pass == 1) { big40 = big; steps40 = steps; }
        else { big100 = big; steps100 = steps; }
    }
    lchk("SLEW 0: the LFO is the bare wave, bit for bit (a square is +-32767)", exact && big0 >= 65000);
    lchk("SLEW glides: no block jumps the whole square's step, more SLEW glides more",
          steps0 > 0 && steps40 == 0 && big40 < big0 && big100 < big40 && steps100 == 0);
    {   /* the glide settles on the wave's value, it does not stay short of it */
        t->p[P_LSLEW] = 20; t->p[P_LRATE] = 0; t->lfo_ph = 0; t->lfo_sl = 0;
        for (i = 0; i < 4000u; i++) track_lfo_tick(t);
        lchk("SLEW settles near the value it glides to", t->lfo_val > 30000 || t->lfo_val < -30000);
    }
}

static void lfob(void)
{
    track_t *t = fresh();
    uint32_t i, nz = 0, same = 1;
    int32_t mn = 99999, mx = -99999;
    /* unused: no value is computed (it stays 0), the phase still runs */
    t->p[P_L2RATE] = 100;
    for (i = 0; i < 200u; i++) track_lfo_tick(t);
    lchk("no slot uses LFO B: nothing computed, its phase runs", t->lfo2_val == 0 && t->lfo2_ph != 0);
    /* used: a bipolar sine at its own rate, independent of LFO A */
    t->p[P_M1SRC] = MS_LFO2; t->p[P_M1DST] = MD_PAN; t->p[P_M1AMT] = 40;
    t->p[P_LRATE] = 20;
    for (i = 0; i < 4000u; i++) {
        uint32_t a = t->lfo_ph;
        track_lfo_tick(t);
        if (t->lfo2_val < mn) mn = t->lfo2_val;
        if (t->lfo2_val > mx) mx = t->lfo2_val;
        nz += t->lfo2_val != 0;
        same &= (a != t->lfo2_ph);
    }
    lchk("a slot on LFO B: it swings both ways over most of the range", mn < -30000 && mx > 30000 && nz > 3000);
    lchk("LFO B runs at its own RATE, not LFO A's", t->lfo2_ph != t->lfo_ph);
    /* the source reaches the matrix */
    t->lfo2_val = 12345;
    lchk("mod_tsrc(MS_LFO2) reads LFO B (bipolar, no FADE or DEPTH)", mod_tsrc(t, MS_LFO2, 777) == 12345 && MS_BIPOLAR(MS_LFO2));
    /* S&H: its own generator, the shared one untouched */
    {
        uint32_t before = rng_state;
        t->p[P_L2WAVE] = 4; t->p[P_L2RATE] = 120; t->lfo2_rnd = 0;
        for (i = 0; i < 3000u; i++) track_lfo2_tick(t);
        lchk("LFO B S&H draws from its own xorshift, the shared generator is not advanced",
              t->lfo2_rnd != 0 && rng_state == before);
    }
    /* SLEW is shared */
    t->p[P_L2WAVE] = 3; t->p[P_L2RATE] = 100; t->p[P_LSLEW] = 80;
    {
        int32_t big = 0, prev = 0;
        for (i = 0; i < 400u; i++) {
            track_lfo2_tick(t);
            int32_t d = t->lfo2_val > prev ? t->lfo2_val - prev : prev - t->lfo2_val;
            if (i > 2 && d > big) big = d;
            prev = t->lfo2_val;
        }
        lchk("SLEW glides LFO B too (a square never steps the whole way in one block)", big < 40000);
    }
    /* a fresh phrase restarts B with A (TRIG NOTE) */
    t->p[P_LTRIG] = 0; t->lfo2_ph = 0x55555555u;
    for (i = 0; i < NVOICE; i++) t->v[i].gate = 0;
    trk_note_on(t, 60, 100);
    lchk("a fresh phrase restarts LFO B's phase (TRIG NOTE)", t->lfo2_ph == 0 || t->lfo2_ph < 0x55555555u);
    (void)same;
}

static void blank(project_t *a)
{
    memset(a, 0, sizeof *a);
    for (uint32_t k = 0; k < NPART; k++) {
        p5_patch_init(&a->p5[k]);
        cz_patch_init(a->cz[k].raw);
        memcpy(a->fm6[k], FM6_INIT, FM6_PACKED);
    }
    a->magic = PROJ_MAGIC; a->size = sizeof *a; a->parts = NPART; a->phys = PROJ_PHYS;
    chain_legacy_defaults(&a->chain);
    a->sum = proj_sum(a);
}
static project_store_t st_old;
static void legacy_project(void)
{
    static project_t q, r;
    uint32_t src = 68, dst = 68, k;
    host_tracks_init();
    blank(&q);
    q.t[0].p[P_E3] = 23; q.t[1].p[P_LRATE] = 77; q.t[1].p[P_FXTONE] = -20;
    q.motion.count = 1; q.motion.on = 1; q.motion.event[0] = (motion_event_t){0, P_E3, 23};
    q.sum = proj_sum(&q);
    lchk("a project with LFO B serializes", proj_pack(&st_old, &q));
    lchk("  it stores np 127", st_old.raw[66] == P_COUNT);
    /* rewrite it as the project of before LFO B: 124 parameters a track (the three ids cut out) */
    for (k = 0; k < NPART; k++) {
        memmove(st_old.raw + dst, st_old.raw + src, P_LSLEW); dst += P_LSLEW; src += P_LSLEW + 3u;
        uint32_t tail = 8u + 2u + NSTEP * 8u;
        memmove(st_old.raw + dst, st_old.raw + src, tail); dst += tail; src += tail;
    }
    uint32_t motion_at = dst + sizeof(chain_legacy_t);
    memmove(st_old.raw + dst, st_old.raw + src, PROJ_TONE_WIRE - src);
    memset(st_old.raw + PROJ_TONE_WIRE - (src - dst), 0, src - dst);
    st_old.raw[motion_at + __builtin_offsetof(motion_store_t, event) + __builtin_offsetof(motion_event_t, param)] = 116u + 3u;
    st_old.raw[66] = P_COUNT_PRE_LFOB;
    uint32_t hash = proj_hash(st_old.raw, sizeof st_old - 4);
    memcpy(st_old.raw + sizeof st_old - 4, &hash, 4);
    int ok = proj_import(&r, &st_old, sizeof st_old);
    lchk("a project of before LFO B (np 124) imports", ok);
    lchk("  its LFO B ids are their defaults, everything else in place, motion mapped to the shifted engine id",
          ok && r.t[0].p[P_LSLEW] == 0 && r.t[0].p[P_L2RATE] == 60 && r.t[0].p[P_L2WAVE] == 0 && r.t[0].p[P_E3] == 23 &&
          r.t[1].p[P_LRATE] == 77 && r.t[1].p[P_FXTONE] == -20 && r.motion.event[0].param == P_E3);
}

int main(void)
{
    layout();
    slew();
    lfob();
    legacy_project();
    printf(bad ? "LFO B TEST FAILED\n" : "LFO B test passed\n");
    return bad != 0;
}
