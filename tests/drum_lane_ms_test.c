/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* DRM lane mute / solo (eng_drum.c drum_lane_audible; drum_lane_mute / drum_lane_solo set by the GLO layer keys G4..G5), on the host:
 * a muted lane makes no sound, a soloed lane silences the others, ON restores, the state is per track and the
 * a soloed lane sounds even if muted.   build/host/drum_lane_ms_test */
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <stdio.h>

static int bad;
static void check(const char *what, int ok) { printf("lanes: %-90s %s\n", what, ok ? "ok" : "FAIL"); bad += !ok; }

static int32_t hit_peak(uint32_t lane)
{
    static int32_t b[CTL];
    int32_t pk = 0;
    memset(trk, 0, sizeof trk); trk_voices_bind(); eng_state_reset(); host_tracks_init();
    host_preset(&trk[0], ENGI_DRUM, 0);
    trk[0].p[P_VOICE] = V_POLY;
    trk_note_on(&trk[0], DRUM_LANE_NOTE[lane], 110);
    for (uint32_t i = 0; i < FS / 4u; i += CTL) {
        track_render_audio(&trk[0], b, CTL, 0);
        for (uint32_t k = 0; k < CTL; k++) { int32_t a = b[k] < 0 ? -b[k] : b[k]; if (a > pk) pk = a; }
    }
    return pk;
}

int main(void)
{
    memset((void *)drum_lane_mute, 0, sizeof drum_lane_mute); memset((void *)drum_lane_solo, 0, sizeof drum_lane_solo);
    int32_t kick = hit_peak(0), snare = hit_peak(1);
    check("both lanes sound with nothing muted", kick > 500 && snare > 500);
    drum_lane_mute[0] = 1;
    check("KICK muted: silent; SNARE untouched", hit_peak(0) == 0 && hit_peak(1) > 500);
    drum_lane_mute[0] = 0; drum_lane_solo[0] = 2;
    check("SNARE soloed: KICK silent, SNARE sounds", hit_peak(0) == 0 && hit_peak(1) > 500);
    drum_lane_solo[0] = 3;
    check("KICK and SNARE soloed: both sound, CLAP does not", hit_peak(0) > 500 && hit_peak(1) > 500 && hit_peak(2) == 0);
    drum_lane_mute[0] = 1; drum_lane_solo[0] = 2;
    check("a muted lane stays silent while another is soloed", hit_peak(0) == 0);
    memset((void *)drum_lane_mute, 0, sizeof drum_lane_mute); memset((void *)drum_lane_solo, 0, sizeof drum_lane_solo);
    check("ON again: the lane sounds as before", hit_peak(0) == kick);
    drum_lane_mute[1] = 1;
    check("another track's mute does not touch this one", hit_peak(0) == kick);
    printf(bad ? "lanes: FAILED\n" : "lanes: DRM lane mute / solo: OK\n");
    return bad != 0;
}
