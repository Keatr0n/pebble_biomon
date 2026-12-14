#include "common.h"

void settings_core_load(Settings *settings) {
  *settings = (Settings) {
    .theme = THEME_SUBNAUTICA,
    .track_water = true,
    .track_food = true,
    .vibrate = true,
    .quiet_start = 22,
    .quiet_end = 7,
    .hrv_interval_min = 15,
    .nag_min = 20,
    .sex = SEX_OTHER,
    .age = 35,
    .weight_kg = 75,
    .height_cm = 172
  };

  // Fields are only ever added at the end, so a shorter save is an older one: what it
  // has is read over the defaults, and the rest stay as they are. Shorter still means
  // the struct changed shape some other way.
  Settings stored = *settings;
  int read = persist_read_data(PERSIST_KEY_SETTINGS, &stored, sizeof(stored));
  if (read < (int)offsetof(Settings, activity)) return;
  // The values below index tables or divide, so a stored copy that's out of range (an old
  // layout of the same size, say) falls back to the defaults for those fields.
  if (stored.theme >= THEME_COUNT) stored.theme = settings->theme;
  if (stored.sex > SEX_OTHER) stored.sex = settings->sex;
  if (stored.hrv_interval_min == 0) stored.hrv_interval_min = settings->hrv_interval_min;
  if (stored.hrv_off > 1) stored.hrv_off = 0;
  if (stored.activity >= ACTIVITY_COUNT) stored.activity = settings->activity;
  if (stored.goal >= GOAL_COUNT) stored.goal = settings->goal;
  if (stored.quiet_start > 23 || stored.quiet_end > 23) {
    stored.quiet_start = settings->quiet_start;
    stored.quiet_end = settings->quiet_end;
  }
  *settings = stored;
}
