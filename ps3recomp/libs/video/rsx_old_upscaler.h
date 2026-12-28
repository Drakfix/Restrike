/* rsx_old_upscaler.h -- UPSCALER, the one setting versions before 1.2.2 had, as the three rows that replaced it.
 * UPSCALER=off|dlaa|dlss_<quality>|fsr_native|fsr_<quality>|fsr1_<quality>|smaa  ->  AA_MODE, DLSS_UP, FSR_UP.
 * The launcher does the same (migrate_upscaler in installer/src/launch.rs). FSR 1.0 is no longer in the menu: it becomes FSR 3
 * with the same render size (its "ultra" has none, that is quality). A value nobody knows is off. */
#ifndef RSX_OLD_UPSCALER_H
#define RSX_OLD_UPSCALER_H
#include <string.h>
static const char* old_upscaler_quality(const char* q)
{
    return !strcmp(q, "balanced") ? "balanced" : !strcmp(q, "performance") ? "performance" : "quality";
}
static void old_upscaler_split(const char* old, const char** aa, const char** dlss, const char** fsr)
{
    *aa = *dlss = *fsr = "off";
    if (!strcmp(old, "smaa")) *aa = "smaa_high";
    else if (!strcmp(old, "dlaa")) *dlss = "dlaa";
    else if (!strncmp(old, "dlss_", 5)) *dlss = old_upscaler_quality(old + 5);
    else if (!strcmp(old, "fsr_native")) *fsr = "native";
    else if (!strncmp(old, "fsr_", 4)) *fsr = old_upscaler_quality(old + 4);
    else if (!strncmp(old, "fsr1_", 5)) *fsr = old_upscaler_quality(old + 5);
}
#endif
