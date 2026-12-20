#include "iw/sound.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail;

static void expect(int ok, const char* text) {
    if (ok) return;
    fprintf(stderr, "fail: %s\n", text);
    g_fail++;
}

static const IwSoundRules* cod_rules(void) {
    static const char* steps[] = {"step_"};
    static const char* voices[] = {"american_", "british_", "russian_", "german_"};
    static const IwSoundRules rules = {steps, 1, voices, 4, 900.f};
    return &rules;
}

int main(void) {
    unsigned char* out = NULL;
    unsigned int size = 0;
    const char* steps =
        "name,sequence,file,vol_min,vol_max,pitch_min,pitch_max,dist_min,dist_max,channel\n"
        "step_run_wood,1,footsteps/wood1.wav,.2,.5,.9,1.1,50,1000,body\n"
        "step_run_wood,2,footsteps/wood2.wav,.2,.5,.9,1.1,50,1000,body\n";
    const char* voice =
        "name,sequence,file,vol_min,vol_max,pitch_min,pitch_max,dist_min,dist_max,channel\n"
        "german_follow_me,1,voice/follow.wav,.8,1,1,1,80,5000,voice\n";
    expect(iw_sound_csv_to_helix(steps, strlen(steps), cod_rules(), &out, &size), "step CSV translates");
    expect(out && strstr((char*)out, "step_run_wood__variant_1") && strstr((char*)out, "step_run_wood__variant_2"),
           "all step samples addressable");
    expect(out && strstr((char*)out, "spatial 1") && strstr((char*)out, "max_dist 1000"), "step distance retained");
    free(out);
    out = NULL;
    expect(iw_sound_csv_to_helix(voice, strlen(voice), cod_rules(), &out, &size), "spoken voice CSV translates");
    expect(out && strstr((char*)out, "spatial 1") && strstr((char*)out, "max_dist 900"),
           "spoken radio uses bounded world attenuation");
    free(out);
    out = NULL;
    expect(iw_sound_csv_to_helix(voice, strlen(voice), NULL, &out, &size), "voice without rules translates");
    expect(out && strstr((char*)out, "spatial 0") && strstr((char*)out, "max_dist 5000"),
           "no rules keeps the authored range");
    free(out);
    if (g_fail) {
        fprintf(stderr, "%d failed\n", g_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
