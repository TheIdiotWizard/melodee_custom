/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Polyphonic clipping survey: every engine x factory preset through the real mixer and master limiter.
 *   build/host/poly_clip [OUT.csv]        (env: JOBS=n children at once, default 2; ONLY=ENGINE; FAIL_DB=n)
 *
 * Each preset plays two chords on one POLY track (ARP off, the preset's own level and FILTER):
 *   CHORD  four notes (C3 E3 G3 C4) at velocity 100: what a player holds
 *   FULL   eight notes over three octaves at velocity 127: the worst case the voice budget allows
 * and is measured before the master limiter (mix.c's MIX_PROBE: the level the limiter sees) and after it:
 *   pre     peak before the limiter, dBFS (0 dB = 32767); the limiter starts at -2 dB (LIM_T 26000)
 *   gr      the most the limiter ducked, dB (20 log10 lim_env / LIM_T)
 *   over    share of samples before the limiter above full scale, %
 *   rail    share of output samples at or above 30000 (the soft clip's knee), %
 *   voices  the most voices sounding
 * A preset is flagged when FULL needs more than 3 dB of limiting (gr), or more than 1 % of its output sits on the
 * rail: the sound clips (the limiter and the soft clip squash and distort it) and wants a lower level or a lower
 * mix of its operators. Without FAIL_DB it only reports; with it, a flagged CHORD above that many dB fails. */
#define MIX_PROBE 1
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <math.h>
#include <sys/wait.h>
#include <unistd.h>

#define SC_CHORD 0
#define SC_FULL 1
typedef struct {
    float pre, gr, over, rail;
    uint32_t voices;
    int32_t out_peak, out_level;     /* OUT (P_FM4_LEVEL) as the preset loaded it: GOLANA, FMTONE; else 127 */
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
    M.out_level = e == ENGI_GOLANA || e == ENGI_FMTONE ? t->p[P_FM4_LEVEL] : 127;
    probe_peak = 0; probe_over = 0; probe_samples = 0; fpos_ = 0;
    uint32_t n = sc == SC_CHORD ? 4u : 8u;
    for (uint32_t i = 0; i < n; i++)
        input_on(t, sc == SC_CHORD ? CH[i] : FU[i], sc == SC_CHORD ? 100u : 127u);
    run_(FS * 3u / 2u);                                   /* the attack, the decay and the sustain */
    for (uint32_t i = 0; i < n; i++)
        input_off(t, sc == SC_CHORD ? CH[i] : FU[i]);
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
    double fail_db = getenv("FAIL_DB") ? atof(getenv("FAIL_DB")) : 1e9;
    static case_t cs[4096];
    uint32_t n = 0, e, pi, sc;
    for (e = 0; e < NENGINES; e++) {
        if (e == ENGI_MIDI || !ENGINES[e]->npresets || (only && strcmp(only, ENGINES[e]->name))) continue;
        for (pi = 0; pi < ENGINES[e]->npresets; pi++)
            for (sc = 0; sc < 2u && n < 4096u; sc++)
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
    if (f) fprintf(f, "engine,preset,name,scenario,pre_dBFS,limiter_gr_dB,over_pct,rail_pct,voices\n");
    uint32_t flagged = 0, crashed = 0, bad_chord = 0;
    printf("%-8s %-3s %-18s | CHORD pre   gr  rail | FULL  pre   gr  over  rail vox\n", "ENGINE", "#", "PRESET");
    for (uint32_t i = 0; i + 1u < n + 1u && i < n; i += 2u) {
        const case_t *a = &cs[i], *b = &cs[i + 1];
        const char *nm = eng_preset(ENGINES[a->e], a->pi)->name;
        if (!a->ok || !b->ok) { printf("%-8s %02u %-18s | CRASHED\n", ENGINES[a->e]->name, a->pi, nm); crashed++; continue; }
        int flag = b->m.gr > 3.f || b->m.rail > 1.f, flag_c = a->m.gr > 3.f || a->m.rail > 1.f;
        if (flag) flagged++;
        if (flag_c && a->m.gr > fail_db) bad_chord++;
        if (f) {
            fprintf(f, "%s,%u,%s,CHORD,%.1f,%.1f,%.2f,%.2f,%u\n", ENGINES[a->e]->name, a->pi, nm, a->m.pre, a->m.gr, a->m.over, a->m.rail, a->m.voices);
            fprintf(f, "%s,%u,%s,FULL,%.1f,%.1f,%.2f,%.2f,%u\n", ENGINES[a->e]->name, a->pi, nm, b->m.pre, b->m.gr, b->m.over, b->m.rail, b->m.voices);
        }
        printf("%-8s %02u %-18s | %+5.1f %4.1f %4.1f%% | %+5.1f %4.1f %4.1f%% %4.1f%% %u %s\n", ENGINES[a->e]->name, a->pi, nm,
               a->m.pre, a->m.gr, a->m.rail, b->m.pre, b->m.gr, b->m.over, b->m.rail, b->m.voices, flag ? "<< CLIPS" : "");
    }
    if (f) fclose(f);
    /* POLY_CLIP_WRITE=1: the OUT cut tables of GOLANA and FMTONE that bring a CHORD down to POLY_TARGET dBFS (default -2.5:
     * under the limiter's -2 dBFS) and FULL to POLY_TARGET_FULL (+0.5: the limiter ducks 2.5 dB at most), for eng_golana.c GOL_CUT and eng_mt.c FMT_CUT. Only ever lowers (OUT 127 = as it is) */
    if (getenv("POLY_CLIP_WRITE")) {
        double target = getenv("POLY_TARGET") ? atof(getenv("POLY_TARGET")) : -2.5,
               target_full = getenv("POLY_TARGET_FULL") ? atof(getenv("POLY_TARGET_FULL")) : 0.5;
        for (uint32_t k = 0; k < 2u; k++) {
            uint32_t eid = k ? ENGI_FMTONE : ENGI_GOLANA, col = 0;
            printf("%s_CUT[] = {", k ? "FMT" : "GOL");
            for (uint32_t i = 0; i < n; i += 2u) {
                if (cs[i].e != eid) continue;
                double out = cs[i].m.out_level * pow(10.0, (target - cs[i].m.pre) / 20.0),
                       outf = cs[i + 1u].m.out_level * pow(10.0, (target_full - cs[i + 1u].m.pre) / 20.0);   /* FULL too */
                out = outf < out ? outf : out;
                int cut = 127 - (int)(out > cs[i].m.out_level ? cs[i].m.out_level : out);
                printf("%s%d", col++ ? ", " : "", cut < 0 ? 0 : cut);
            }
            printf("};\n");
        }
    }
    uint32_t gate = 0;                                   /* GOLANA and FMTONE: a four-note chord does not reach the limiter, eight notes at full velocity need 3 dB of it at most */
    for (uint32_t i = 0; i < n; i += 2u)
        if ((cs[i].e == ENGI_GOLANA || cs[i].e == ENGI_FMTONE) && cs[i].ok && cs[i + 1u].ok) {
            if (cs[i].m.pre > -2.0f) {
                printf("GATE: %s %02u %s: a 4-note chord peaks %+.1f dBFS before the limiter (limit -2.0)\n", ENGINES[cs[i].e]->name, cs[i].pi,
                       eng_preset(ENGINES[cs[i].e], cs[i].pi)->name, cs[i].m.pre);
                gate++;
            }
            if (cs[i + 1u].m.gr > 3.0f) {
                printf("GATE: %s %02u %s: eight notes at full velocity need %.1f dB of limiting (limit 3.0)\n", ENGINES[cs[i].e]->name, cs[i].pi,
                       eng_preset(ENGINES[cs[i].e], cs[i].pi)->name, cs[i + 1u].m.gr);
                gate++;
            }
        }
    printf("poly_clip: %u cases, %u presets flagged in FULL (limiter > 3 dB or > 1 %% on the rail), %u crashed\n", n, flagged, crashed);
    return crashed || bad_chord || (gate && !getenv("POLY_CLIP_WRITE")) ? 1 : 0;
}
