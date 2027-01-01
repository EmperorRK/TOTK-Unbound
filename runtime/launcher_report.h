// Tells RecompLauncher which achievements are unlocked (launcher_report.c). Off by default (TOTK_ACH_REPORT).
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
void launcher_report_frame(void);     // every present: starts the thread once it is wanted
void launcher_report_noticed(void);   // the player has seen the notice for its whole time
#ifdef __cplusplus
}
#endif
