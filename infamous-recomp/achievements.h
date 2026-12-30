#pragma once
/* The game's trophies in RecompLauncher (Recomp Achievements), and the rule that cheats turn trophies off. */
#ifdef __cplusplus
extern "C" {
#endif

void infamous_ach_install(void);   /* stubs.cpp ps3_load_prx_modules(), before the trainer */
void infamous_ach_cheat(void);     /* trainer.cpp: a cheat was used, no trophies until the next start */
int  infamous_ach_blocked(void);   /* 1 = no trophies until the next start */

#ifdef __cplusplus
}
#endif
