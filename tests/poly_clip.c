/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Polyphonic clipping survey and gate: every engine x factory preset through the real mixer and master limiter.
 *   build/host/poly_clip [OUT.csv]        (env: JOBS=n children at once, default 2; ONLY=ENGINE)
 *
 * Each preset plays three cases on one POLY track (ARP off, the preset's own level and FILTER):
 *   ONE    a single note (C4) at velocity 127
 *   CHORD  four notes (C3 E3 G3 C4) at velocity 100: what a player holds
 *   FULL   eight keys over three octaves at velocity 127: the voice cap (TRK_VOICES) sounds of them
 * measured before the master limiter (mix.c's MIX_PROBE: the level the limiter sees) and after it:
 *   pre     peak before the limiter, dBFS (0 dB = 32767); the limiter starts at -2 dB (LIM_T 26000)
 *   gr      the most the limiter ducked, dB (20 log10 lim_env / LIM_T)
 *   over    share of samples before the limiter above full scale, %
 *   rail    share of output samples at or above 30000 (the soft clip's knee), %
 *   voices  the most voices sounding
 * Each engine sets its own output level (engine_t.trim) so its presets pass the gate (every engine but the drum, whose
 * lanes keep their own levels): CHORD under CHORD_MAX before the limiter, FULL needing at most FULL_GR dB of limiting, no
 * more voices than the cap. Exit 1 on a gate failure or a crash. A preset is also listed (CLIPS) when FULL needs more
 * than 3 dB of limiting or more than 1 % of its output sits on the rail. */
#define MIX_PROBE 1
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <math.h>
#include <sys/wait.h>
#include <unistd.h>

#define SC_ONE 0
#define SC_CHORD 1
#define SC_FULL 2
#define NSC 3u
#define CHORD_MAX -2.0f               /* dBFS before the limiter: a held chord is not ducked */
#define FULL_GR 3.0f                  /* dB of limiting the most the voice cap allows may need */
typedef struct {
    float pre, gr, over, rail;
    uint32_t voices;
    int32_t out_peak, out_level;
} meas_t;
typedef struct {
    uint8_t e, pi, sc, ok;
    meas_t m;
} case_t;

static uint32_t fpos_;
static meas_t M;
static void blk_(void)
{
    int32_t o[2 * CTL];
    uint32_t i;
    mix_block(o, CTL);
    for (i = 0; i < 2u * CTL; i++) {
        int32_t a = o[i] < 0 ? -o[i] : o[i];
        if (a > M.out_peak) M.out_peak = a;
        M.rail += a >= 30000;
    }
    double gr = lim_env > LIM_T ? 20.0 * log10((double)lim_env / LIM_T) : 0.0;
    if (gr > M.gr) M.gr = (float)gr;
    uint32_t v = busy_now();
    if (v > M.voices) M.voices = v;
    fpos_ += CTL;
}
static void run_(uint32_t frames) { uint32_t end = fpos_ + frames / CTL * CTL; while (fpos_ < end) blk_(); }

static void measure(uint32_t e, uint32_t pi, uint32_t sc, meas_t *out)
{
    static const uint8_t CH[4] = {48, 52, 55, 60};
    static const uint8_t FU[8] = {36, 43, 48, 52, 55, 60, 64, 72};
    track_t *t = &trk[0];
    host_tracks_init();
    host_preset(t, e, pi);
    t->p[P_VOICE] = V_POLY;
    t->p[P_AMODE] = 0;
    t->p[P_GLIDE] = 0;
    memset(&M, 0, sizeof M);
    probe_peak = 0; probe_over = 0; probe_samples = 0; fpos_ = 0;
    uint32_t n = sc == SC_ONE ? 1u : sc == SC_CHORD ? 4u : 8u;
    const uint8_t *K = sc == SC_ONE ? &CH[3] : sc == SC_CHORD ? CH : FU;
    for (uint32_t i = 0; i < n; i++)
        input_on(t, K[i], sc == SC_CHORD ? 100u : 127u);
    run_(FS * 3u / 2u);                                   /* the attack, the decay and the sustain */
    for (uint32_t i = 0; i < n; i++)
        input_off(t, K[i]);
    run_(FS / 2u);
    uint32_t total = fpos_ * 2u;
    M.pre = probe_peak > 0 ? (float)(20.0 * log10((double)probe_peak / 32767.0)) : -99.f;
    M.over = 100.f * (float)probe_over / (float)(probe_samples ? probe_samples : 1u);
    M.rail = 100.f * M.rail / (float)total;
    *out = M;
}

int main(int argc, char **argv)
{
    const char *csv = argc > 1 ? argv[1] : 0, *only = getenv("ONLY");
    uint32_t jobs = getenv("JOBS") ? (uint32_t)atoi(getenv("JOBS")) : 2u;
    static case_t cs[4096];
    uint32_t n = 0, e, pi, sc;
    for (e = 0; e < NENGINES; e++) {
        if (e == ENGI_MIDI || !ENGINES[e]->npresets || (only && strcmp(only, ENGINES[e]->name))) continue;
        for (pi = 0; pi < ENGINES[e]->npresets; pi++)
            for (sc = 0; sc < NSC && n < 4096u; sc++)
                cs[n++] = (case_t){(uint8_t)e, (uint8_t)pi, (uint8_t)sc, 0, {0}};
    }
    uint32_t next = 0, running = 0, done = 0;
    int fd[64][2]; pid_t pid[64]; uint32_t slot_case[64];
    if (jobs < 1u || jobs > 64u) jobs = 2;
    for (uint32_t s = 0; s < jobs; s++) pid[s] = 0;
    while (done < n) {
        for (uint32_t s = 0; s < jobs && next < n; s++) {
            if (pid[s]) continue;
            if (pipe(fd[s])) return 1;
            fflush(stdout);
            pid_t c = fork();
            if (!c) {                                       /* a child: DSP state as at boot */
                close(fd[s][0]);
                meas_t m; measure(cs[next].e, cs[next].pi, cs[next].sc, &m);
                if (write(fd[s][1], &m, sizeof m) != (ssize_t)sizeof m) _exit(1);
                _exit(0);
            }
            close(fd[s][1]); pid[s] = c; slot_case[s] = next++; running++;
        }
        for (uint32_t s = 0; s < jobs; s++) {
            if (!pid[s]) continue;
            meas_t m; ssize_t r = read(fd[s][0], &m, sizeof m);
            int st; waitpid(pid[s], &st, 0);
            close(fd[s][0]); pid[s] = 0; running--; done++;
            cs[slot_case[s]].ok = r == (ssize_t)sizeof m && WIFEXITED(st) && !WEXITSTATUS(st);
            if (cs[slot_case[s]].ok) cs[slot_case[s]].m = m;
        }
    }
    FILE *f = csv ? fopen(csv, "w") : 0;
    static const char *const SCN[NSC] = {"ONE", "CHORD", "FULL"};
    if (f) fprintf(f, "engine,preset,name,scenario,pre_dBFS,limiter_gr_dB,over_pct,rail_pct,voices\n");
    uint32_t flagged = 0, crashed = 0, gate = 0;
    float lo = 99.f, hi = -99.f;
    printf("%-8s %-3s %-18s | ONE pre | CHORD pre  gr | FULL  pre   gr  over  rail vox\n", "ENGINE", "#", "PRESET");
    for (uint32_t i = 0; i < n; i += NSC) {
        const case_t *a = &cs[i], *b = &cs[i + 1], *c = &cs[i + 2];
        const char *nm = eng_preset(ENGINES[a->e], a->pi)->name;
        if (!a->ok || !b->ok || !c->ok) { printf("%-8s %02u %-18s | CRASHED\n", ENGINES[a->e]->name, a->pi, nm); crashed++; continue; }
        int flag = c->m.gr > FULL_GR || c->m.rail > 1.f;
        if (flag) flagged++;
        if (f)
            for (uint32_t k = 0; k < NSC; k++)
                fprintf(f, "%s,%u,%s,%s,%.1f,%.1f,%.2f,%.2f,%u\n", ENGINES[a->e]->name, a->pi, nm, SCN[k], cs[i + k].m.pre, cs[i + k].m.gr,
                        cs[i + k].m.over, cs[i + k].m.rail, cs[i + k].m.voices);
        if (a->m.pre < lo) lo = a->m.pre;
        if (a->m.pre > hi) hi = a->m.pre;
        printf("%-8s %02u %-18s | %+5.1f | %+5.1f %4.1f | %+5.1f %4.1f %4.1f%% %4.1f%% %u %s\n", ENGINES[a->e]->name, a->pi, nm, a->m.pre, b->m.pre,
               b->m.gr, c->m.pre, c->m.gr, c->m.over, c->m.rail, c->m.voices, flag ? "<< CLIPS" : "");
        /* the gate (every engine but the drum, whose lanes are its own): a four-note chord stays under the limiter, the
         * most the voice cap allows needs FULL_GR dB of it at most, and no voice count above the cap sounds */
        if (ENGINES[a->e]->oneshot) continue;
        if (b->m.pre > CHORD_MAX) { printf("GATE: %s %02u %s: a 4-note chord peaks %+.1f dBFS before the limiter (limit %.1f)\n", ENGINES[a->e]->name, a->pi, nm, b->m.pre, CHORD_MAX); gate++; }
        if (c->m.gr > FULL_GR) { printf("GATE: %s %02u %s: the full voice count at full velocity needs %.1f dB of limiting (limit %.1f)\n", ENGINES[a->e]->name, a->pi, nm, c->m.gr, FULL_GR); gate++; }
        if (c->m.voices > TRK_VOICES) { printf("GATE: %s %02u %s: %u voices sound on one track (cap %u)\n", ENGINES[a->e]->name, a->pi, nm, c->m.voices, (unsigned)TRK_VOICES); gate++; }
    }
    if (f) fclose(f);
    printf("single voice peaks %+.1f .. %+.1f dBFS across the presets listed\n", lo, hi);
    printf("poly_clip: %u cases, %u presets flagged in FULL (limiter > %.1f dB or > 1 %% on the rail), %u gate failures, %u crashed\n", n, flagged, FULL_GR, gate, crashed);
    return crashed || gate ? 1 : 0;
}
