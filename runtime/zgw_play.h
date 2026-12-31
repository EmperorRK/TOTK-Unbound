// ZGW patches that change how the mod plays (zgw_play.c): poses and expressions in normal play, the favorite poses' key,
// idle poses, gear that hides by itself, a hood that follows the weather.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

void zgw_play_step(int buttons);           // once per pad read, outside the input lock; buttons: any is down
void zgw_pose_next(void);                  // the key: the next favorite pose, after the last none
int zgw_poses_available(void);             // 1 when ZGW runs with a pose list and this build can show a pose
// For the menu. id: a pose as "001"
const char *zgw_pose_shown(void);          // the pose held now, "" for none
int zgw_pose_favorites(void);              // how many
int zgw_pose_is_favorite(const char *id);
void zgw_pose_favorite(const char *id, int on);   // writes TOTK_ZGW_POSES

enum { ZGW_POSES_MAX = 256 };
int zgw_pose_catalog_count(void);
int zgw_inventory_favorites_active(void);
const char *zgw_pose_catalog_id(int i);
int zgw_pose_is_selected(int inventory, const char *id);
void zgw_pose_select(int inventory, const char *id, int on);
int zgw_pose_ordered(int inventory, int favorites_only, uint8_t out[ZGW_POSES_MAX]);
void zgw_pose_move(int inventory, int from, int to);
void zgw_pose_reset_order(int inventory);
void zgw_pose_clear(int inventory);

#ifdef __cplusplus
}
#endif
