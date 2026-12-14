#pragma once

// Everything the app and its background worker both need to agree on: settings, what's
// kept in persistent storage (which the two share), and the messages between them.
#if defined(BIOMON_WORKER)
#include <pebble_worker.h>
#else
#include <pebble.h>
#endif

// The HRV API landed in SDK 4.32; older SDKs still build, they just never report stress.
// Testing the symbol pebble_sdk_version.h generates, rather than going through the
// PBL_API_EXISTS() wrapper, because the wrapper expands to defined() inside an #if.
#if defined(PBL_HEALTH) && defined(_PBL_API_EXISTS_health_service_set_hrv_sample_period)
#define BIOMON_HAS_HRV 1
#endif
#if defined(_PBL_API_EXISTS_touch_service_subscribe)
#define BIOMON_HAS_TOUCH 1
#endif
#if defined(_PBL_API_EXISTS_app_touch_navigation_enable)
#define BIOMON_HAS_TOUCH_NAV 1
#endif

#define PERSIST_KEY_SETTINGS 1
#define PERSIST_KEY_HRV 3
#define PERSIST_KEY_NEEDS 6
#define PERSIST_KEY_NAG 7
#define PERSIST_KEY_ENERGY 8
#define PERSIST_KEY_LAST_LOG 9
#define PERSIST_KEY_HR_READINGS 10  // The heart-rate-only stand-in for PERSIST_KEY_HRV

#define NEED_PROMPT_PCT 50    // Below this a meter asks to be topped up
#define NEED_CRITICAL_PCT 25  // Below this it's drawn as an emergency

// Worker -> app message types.
#define WORKER_MSG_BODY 1     // A new HRV reading or energy level has been stored
#define WORKER_MSG_ALERT 2    // A reminder is waiting in the nag store

typedef enum {
  THEME_SUBNAUTICA = 0,
  THEME_RUST,
  THEME_CYBERPUNK,
  THEME_COUNT
} Theme;

typedef enum {
  NEED_NONE = 0,
  NEED_WATER,
  NEED_FOOD
} Need;

typedef enum {
  SEX_MALE = 0,
  SEX_FEMALE,
  SEX_OTHER
} Sex;

// How active the wearer is, for sizing the food meter. The watch's own count only sees
// steps, so cycling, the gym or a physical job can be set by hand instead.
typedef enum {
  ACTIVITY_WATCH = 0,  // Whatever the watch counts
  ACTIVITY_SITTING,
  ACTIVITY_LIGHT,
  ACTIVITY_ACTIVE,
  ACTIVITY_VERY,
  ACTIVITY_COUNT
} Activity;

typedef enum {
  GOAL_MAINTAIN = 0,
  GOAL_LOSE,
  GOAL_GAIN,
  GOAL_COUNT
} Goal;

typedef struct {
  uint8_t theme;
  bool track_water;
  bool track_food;
  bool vibrate;
  uint8_t quiet_start;       // Hour of day; reminders and meter drain pause until quiet_end
  uint8_t quiet_end;
  uint8_t hrv_interval_min;
  uint8_t nag_min;           // 0 = remind once only
  uint8_t sex;
  uint8_t age;
  uint16_t weight_kg;
  uint16_t height_cm;
  bool volume_floz;          // Show fl oz rather than ml
  bool energy_kcal;          // Show kcal rather than kJ
  bool profile_set;          // The body details came from the wearer, not the defaults
  // 1: no HRV readings; stress and sleep quality come from the heart rate the watch logs
  // anyway. A byte rather than a bool, and 0 for HRV, because it sits where saves made
  // before it existed have padding.
  uint8_t hrv_off;
  // Added later: a save from before these is shorter, and they keep their defaults.
  uint8_t activity;          // Activity
  uint8_t goal;              // Goal
} Settings;

// Whether HRV readings are being taken.
static inline bool settings_use_hrv(const Settings *settings) {
#if defined(BIOMON_HAS_HRV)
  return settings->hrv_off != 1;
#else
  return false;
#endif
}

// Fills in defaults, then overlays whatever has been saved.
void settings_core_load(Settings *settings);
