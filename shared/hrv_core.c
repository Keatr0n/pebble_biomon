#include "hrv_core.h"
#include "energy_core.h"

// HRV comes from the sensor's peak-to-peak (RR) intervals. The Goodix algorithm reports
// bursts of up to 4 consecutive intervals, each as its own HealthEventHRVUpdate. Beats
// can go missing between one burst and the next, so only differences inside a burst are
// counted towards RMSSD.
// Holding an HRV sample period keeps the PPG sensor and the HRV algorithm running, so the
// sensor is only opened for a short measurement window every so often rather than left on.
//
// Readings are taken round the clock but kept apart. Waking ones are scored against a
// baseline of other waking ones to give the stress figure. Sleeping ones run much higher,
// so they'd wreck that baseline; they go to the energy meter instead, which uses them to
// judge how restorative the night is.
//
// With HRV switched off in the settings the sensor is never opened. A reading is then
// the mean heart rate the watch logged for itself since the last one, kept as ln(256/bpm):
// like ln(RMSSD) it rises as the wearer calms down, so the same baselines, scoring and
// nights work on it unchanged. The two kinds of reading are stored apart, so switching
// back and forth keeps what each has learned.
//
// Persistent storage is the only copy of the baseline. It's re-read before every change
// so that a reset from the app's settings isn't undone by whoever is measuring.
#define HRV_BUF_LEN 24             // RR intervals collected per window
#define HRV_MIN_DIFFS 6            // Successive differences needed for a usable RMSSD
#define HRV_BURST_GAP_MS 250       // Intervals of one burst arrive closer together than this
#define HRV_PPI_MIN_MS 300         // 200 bpm - anything shorter is an artifact
#define HRV_PPI_MAX_MS 2000        // 30 bpm - anything longer is an artifact
#define HRV_MAX_DIFF_MS 250        // Reject ectopic beats and gaps between bursts
#define HRV_BURST_PERIOD_SEC 5     // Sample fast inside a window so it closes quickly
#define HRV_WINDOW_MAX_SEC 120     // Abandon a window that isn't filling up
#define HRV_WINDOW_MAX_STEPS 10    // Walking wrecks the optical signal; bin the window
#define MOVING_STEPS_PER_MIN 5
#define HRV_MIN_SPAN_SEC (2 * SECONDS_PER_DAY)  // The baseline must cover this long
#define HRV_HIGH_RUN 2             // High readings in a row before it counts as an alert
// A reading this far above the baseline is more likely a noisy signal or an irregular
// beat than sudden calm, so it's set aside - unless they keep coming, which makes it real.
#define HRV_SUSPECT_Z_Q8 (5 * 128)
#define HRV_SUSPECT_RUN 2
#define HRV_USUAL_MIN_SAMPLES (3 * STRESS_BASELINE_WINDOW)
#define HRV_WORN_DOWN_Z_Q8 128     // Half a standard deviation, for a whole week's readings
#define HR_SETTLE_MIN 5            // A pulse is still coming down this long after walking
#define HR_LOOKBACK_MAX_MIN 30     // The furthest back a heart-rate-only reading looks
#define HR_CHUNK 8                 // Minute records read from the log at a time
#define HR_CALM_REF_X16 4096       // 256 bpm, above any real heart rate

static void prv_load_key(HrvStore *store, uint32_t key) {
  if (persist_read_data(key, store, sizeof(*store)) != (int)sizeof(*store)) {
    memset(store, 0, sizeof(*store));
  }
}

void hrv_core_load(HrvStore *store, const Settings *settings) {
  prv_load_key(store, settings_use_hrv(settings) ? PERSIST_KEY_HRV : PERSIST_KEY_HR_READINGS);
}

static int32_t prv_sd_floor(const Settings *settings) {
  return settings_use_hrv(settings) ? STRESS_SD_FLOOR_HRV : STRESS_SD_FLOOR_HR;
}

bool hrv_core_fresh(const HrvStore *store, const Settings *settings, time_t now) {
  // Two missed readings, and time for the third to finish. A heart-rate-only reading
  // finishes when the watch next logs a heart rate, which can take a while.
  int32_t finish = settings_use_hrv(settings) ? HRV_WINDOW_MAX_SEC
                                              : HR_LOOKBACK_MAX_MIN * SECONDS_PER_MINUTE;
  int32_t limit = 2 * settings->hrv_interval_min * SECONDS_PER_MINUTE + finish;
  return store->result_at != 0 && (now - store->result_at) <= limit;
}

int hrv_core_calib_pct(const HrvStore *store, time_t now) {
  if (store->baseline.count == 0) return 0;
  int by_count = (store->baseline.count * 100) / STRESS_MIN_SAMPLES;
  int32_t span = now - store->first_at;
  if (span < 0) span = 0;
  if (span > HRV_MIN_SPAN_SEC) span = HRV_MIN_SPAN_SEC;
  int by_span = (int)((span * 100) / HRV_MIN_SPAN_SEC);

  int pct = by_count < by_span ? by_count : by_span;
  return pct > 100 ? 100 : pct;
}

int hrv_core_stress(const HrvStore *store, const Settings *settings, time_t now) {
  bool learned = hrv_core_calib_pct(store, now) == 100;
  if (!learned || !hrv_core_fresh(store, settings, now)) return -1;
  return stress_score(&store->baseline, store->current_ln, prv_sd_floor(settings));
}

bool hrv_core_stress_high(const HrvStore *store, const Settings *settings, time_t now) {
  return store->high_run >= HRV_HIGH_RUN && hrv_core_stress(store, settings, now) >= STRESS_HIGH;
}

bool hrv_core_worn_down(const HrvStore *store, const Settings *settings) {
  return store->usual.count >= HRV_USUAL_MIN_SAMPLES &&
         stress_z_q8(&store->usual, store->baseline.mean >> 8, prv_sd_floor(settings)) <=
             -HRV_WORN_DOWN_Z_Q8;
}

#if defined(PBL_HEALTH)
static int s_interval_sec = 0;
static int s_steps_last_tick = -1;

static int prv_steps_today(void) {
  return (int)health_service_sum_today(HealthMetricStepCount);
}

static bool prv_asleep(void) {
  return health_service_peek_current_activities() &
         (HealthActivitySleep | HealthActivityRestfulSleep);
}

static void prv_save(const HrvStore *store, uint32_t key) {
  persist_write_data(key, store, sizeof(*store));
}

// Takes a waking reading into the baselines and the score. Returns false if it was set
// aside instead.
static bool prv_waking_reading(HrvStore *store, int32_t ln, time_t now, int32_t sd_floor) {
  bool suspect = store->baseline.count >= STRESS_MIN_SAMPLES &&
                 stress_z_q8(&store->baseline, ln, sd_floor) > HRV_SUSPECT_Z_Q8;
  if (!suspect) {
    store->suspect_run = 0;
  } else if (store->suspect_run < HRV_SUSPECT_RUN) {
    store->suspect_run++;
    return false;
  }

  // Averaging with the previous reading takes the edge off single noisy windows, but
  // only when that reading is recent enough to still describe the same state.
  bool recent = store->result_at != 0 && (now - store->result_at) <= 2 * s_interval_sec;
  store->current_ln = recent ? (store->current_ln + ln) / 2 : ln;
  if (store->baseline.count == 0) store->first_at = now;
  stress_baseline_add(&store->baseline, ln, STRESS_BASELINE_WINDOW);
  stress_baseline_add(&store->usual, ln, STRESS_USUAL_WINDOW);
  store->result_at = now;

  if (stress_score(&store->baseline, store->current_ln, sd_floor) < STRESS_HIGH) {
    store->high_run = 0;
  } else if (!recent) {
    store->high_run = 1;
  } else if (store->high_run < UINT8_MAX) {
    store->high_run++;
  }
  return true;
}

// The mean heart rate the watch logged in [from, to), in sixteenths of a bpm, or 0 if
// there's none to go on. Awake, a minute only counts after HR_SETTLE_MIN minutes without
// a step, so a pulse still up from a walk isn't taken for stress.
static int prv_logged_hr_x16(time_t from, time_t to, bool asleep) {
  static HealthMinuteData s_minutes[HR_CHUNK];
  time_t at = from - HR_SETTLE_MIN * SECONDS_PER_MINUTE;
  int still = 0;  // Step-free minutes in a row, up to and including this one
  uint32_t sum = 0;
  uint32_t count = 0;

  while (at < to) {
    time_t start = at;
    time_t end = to;
    uint32_t got = health_service_get_minute_history(s_minutes, HR_CHUNK, &start, &end);
    if (got == 0) break;
    if (start > at) still = 0;  // Whatever the log is missing could have held steps
    for (uint32_t i = 0; i < got; i++) {
      const HealthMinuteData *minute = &s_minutes[i];
      time_t minute_end = start + (time_t)(i + 1) * SECONDS_PER_MINUTE;
      still = (minute->is_invalid || minute->steps > 0) ? 0 : still + 1;
      if (minute_end > from && (asleep || still > HR_SETTLE_MIN) && !minute->is_invalid &&
          minute->heart_rate_bpm > 0) {
        sum += minute->heart_rate_bpm;
        count++;
      }
    }
    // Always forwards, even if the log hands back records from before what was asked for.
    time_t next = start + (time_t)got * SECONDS_PER_MINUTE;
    at = next > at ? next : at + SECONDS_PER_MINUTE;
  }
  return count ? (int)((sum * 16) / count) : 0;
}

// Takes a heart-rate-only reading once one is due and the watch has logged a heart rate
// to make it from. Returns true if the store was rewritten.
static bool prv_hr_tick(time_t now, bool moving) {
  HrvStore store;
  prv_load_key(&store, PERSIST_KEY_HR_READINGS);
  if (store.attempt_at > now) store.attempt_at = 0;
  if ((now - store.attempt_at) < s_interval_sec) return false;

  bool asleep = prv_asleep();
  if (moving && !asleep) return false;
  // Nothing in the last quarter of an hour: off the wrist, so don't bother with the log.
  if (health_service_peek_current_value(HealthMetricHeartRateBPM) <= 0) return false;

  time_t from = now - HR_LOOKBACK_MAX_MIN * SECONDS_PER_MINUTE;
  if (store.attempt_at > from) from = store.attempt_at;
  int hr_x16 = prv_logged_hr_x16(from, now, asleep);
  // The watch takes its own reading every ten minutes or so; wait for the next.
  if (hr_x16 == 0) return false;

  store.attempt_at = now;
  int hr = (hr_x16 + 8) / 16;
  int32_t calm = stress_ln_q12(HR_CALM_REF_X16) - stress_ln_q12((uint32_t)hr_x16);
  if (asleep) {
    energy_core_night_sample(calm, hr, true);
  } else if (prv_waking_reading(&store, calm, now, STRESS_SD_FLOOR_HR)) {
    store.value = (uint16_t)hr;
    energy_core_wake_sample(hr);
  }
  prv_save(&store, PERSIST_KEY_HR_READINGS);
  return true;
}
#endif

#if defined(BIOMON_HAS_HRV)
static uint16_t s_ppi[HRV_BUF_LEN];
static int s_ppi_count = 0;
static uint32_t s_breaks = 0;         // Bit i: interval i doesn't follow straight on from i - 1
static int32_t s_arrived_ms = 0;      // When the last interval came in, from the window's start
static bool s_dropped = false;        // The last interval was an artifact and wasn't kept
static bool s_measuring = false;  // True only while the sensor is actually open
static time_t s_window_start = 0;
static int s_window_start_steps = 0;
static bool s_window_asleep = false;  // Whether the open window began during sleep

static void prv_finish_window(time_t now) {
  health_service_set_hrv_sample_period(0);  // Let the sensor go back to sleep
  s_measuring = false;

  HrvStore store;
  prv_load_key(&store, PERSIST_KEY_HRV);
  store.attempt_at = now;

  bool moved = (prv_steps_today() - s_window_start_steps) > HRV_WINDOW_MAX_STEPS;
  int rmssd = moved ? 0 : stress_rmssd(s_ppi, s_ppi_count, s_breaks, HRV_MAX_DIFF_MS,
                                       HRV_MIN_DIFFS);
  if (rmssd > 0) {
    // The same intervals give the heart rate, which saves asking for it separately.
    uint32_t ppi_sum = 0;
    for (int i = 0; i < s_ppi_count; i++) ppi_sum += s_ppi[i];
    int hr = (int)((60000u * (uint32_t)s_ppi_count) / ppi_sum);
    int32_t ln = stress_ln_q12((uint32_t)rmssd);

    if (s_window_asleep) {
      energy_core_night_sample(ln, hr, false);
    } else if (prv_waking_reading(&store, ln, now, STRESS_SD_FLOOR_HRV)) {
      store.value = (uint16_t)rmssd;
      energy_core_wake_sample(hr);
    }
  }
  prv_save(&store, PERSIST_KEY_HRV);
}
#endif

bool hrv_core_tick(time_t now, const Settings *settings) {
#if defined(PBL_HEALTH)
  int steps = prv_steps_today();
  // The count resets at midnight, which would otherwise read as a huge negative burst.
  bool moving = s_steps_last_tick >= 0 && steps >= s_steps_last_tick &&
                (steps - s_steps_last_tick) >= MOVING_STEPS_PER_MIN;
  s_steps_last_tick = steps;
  s_interval_sec = settings->hrv_interval_min * SECONDS_PER_MINUTE;

  if (!settings_use_hrv(settings)) {
    hrv_core_stop();  // In case HRV was switched off with a window open
    return prv_hr_tick(now, moving);
  }
#endif
#if defined(BIOMON_HAS_HRV)
  if (s_measuring) {
    if ((now - s_window_start) < HRV_WINDOW_MAX_SEC) return false;
    prv_finish_window(now);
    return true;
  }

  HrvStore store;
  prv_load_key(&store, PERSIST_KEY_HRV);
  // A clock change can leave the last attempt in the future; don't wait for it.
  if (store.attempt_at > now) store.attempt_at = 0;
  if ((now - store.attempt_at) < s_interval_sec) return false;

  bool asleep = prv_asleep();
  // Mid-walk readings are noise; try again next minute.
  if (moving && !asleep) return false;

  store.attempt_at = now;
  prv_save(&store, PERSIST_KEY_HRV);
  // Fails on watches without the HRV algorithm and when heart rate is switched off.
  if (!health_service_set_hrv_sample_period(HRV_BURST_PERIOD_SEC)) return false;

  s_ppi_count = 0;
  s_breaks = 0;
  s_arrived_ms = 0;
  s_dropped = false;
  s_measuring = true;
  s_window_start = now;
  s_window_start_steps = steps;
  s_window_asleep = asleep;
#endif
  return false;
}

bool hrv_core_on_event(void) {
#if defined(BIOMON_HAS_HRV)
  if (!s_measuring) return false;

  // A 0 here means off-wrist or no reading; out-of-range values are sensor artifacts.
  uint16_t ppi = health_service_peek_hrv_ppi_ms();
  if (ppi < HRV_PPI_MIN_MS || ppi > HRV_PPI_MAX_MS) {
    s_dropped = true;
    return false;
  }

  time_t seconds;
  uint16_t ms;
  time_ms(&seconds, &ms);
  int32_t arrived_ms = (int32_t)(seconds - s_window_start) * 1000 + ms;
  int32_t gap = arrived_ms - s_arrived_ms;
  int32_t off_beat = gap > ppi ? gap - ppi : ppi - gap;
  // Intervals of one burst arrive together. Should the sensor ever hand them over as
  // they happen instead, each arrives one beat after the last. Anything else has a gap.
  bool follows = s_ppi_count > 0 && !s_dropped &&
                 (gap < HRV_BURST_GAP_MS || off_beat < ppi / 4);
  if (!follows) s_breaks |= 1u << s_ppi_count;
  s_arrived_ms = arrived_ms;
  s_dropped = false;

  s_ppi[s_ppi_count++] = ppi;
  // Close the window the moment there's enough data - every extra second is sensor power.
  if (s_ppi_count < HRV_BUF_LEN) return false;
  prv_finish_window(time(NULL));
  return true;
#else
  return false;
#endif
}

void hrv_core_stop(void) {
#if defined(BIOMON_HAS_HRV)
  // The request survives process exit if left set, so give the HRM its battery back.
  if (s_measuring) health_service_set_hrv_sample_period(0);
  s_measuring = false;
#endif
}
