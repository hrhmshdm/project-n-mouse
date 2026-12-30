/*
 * Copyright (c) 2026 hrhmshdm
 * SPDX-License-Identifier: MIT
 *
 * Custom one-shot encoder mouse scroll behavior with:
 * - Single-tick reverse-glitch (chattering) suppression (all layers)
 * - Mutually exclusive Windows L1 scroll enhancement modes:
 *     1) Auto Free-Spin mode (default):
 *        * 1:1 precision scrolling at normal speed; deliberate fast flick enters
 *          constant-rhythm high-speed cruise (3 levels: Slow / Standard / Hyper,
 *          3 cruise gears each)
 *        * Instant 0 ms brake on:
 *            - Opposite 1-notch nudge (consumes 1 brake notch, no rebound)
 *            - Forward slow 1-notch nudge (stops cruise cleanly)
 *            - Any button press (L/R/M/Side/EX Ctrl), layer change, or BLE profile switch
 *        * Fast re-flick within 350 ms gears up seamlessly without swallowing ticks
 *     2) Velocity acceleration mode:
 *        * Classic 2-stage velocity multiplier (mid / fast) on L1
 */

#define DT_DRV_COMPAT zmk_behavior_nmouse_scroll

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <drivers/behavior.h>
#include <dt-bindings/zmk/pointing.h>
#include <zmk/behavior.h>
#include <zmk/endpoints.h>
#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/hid.h>
#include <zmk/keymap.h>
#include <zmk/sensors.h>
#include <zmk/virtual_key_position.h>

#if IS_ENABLED(CONFIG_ZMK_BLE)
#include <zmk/events/ble_active_profile_changed.h>
#endif

#include "nmouse_tuning.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#ifndef ZMK_KEYMAP_SENSORS_LEN
#define ZMK_KEYMAP_SENSORS_LEN 4
#endif

#ifndef ZMK_KEYMAP_LAYERS_LEN
#define ZMK_KEYMAP_LAYERS_LEN 16
#endif

#define ACCEL_RESET_IDLE_MS       150
#define FREESPIN_TRIGGER_STREAK   4
#define FREESPIN_REENGAGE_STREAK  3
#define FREESPIN_TRIGGER_AVG_MS   32
#define FREESPIN_REENGAGE_WIN_MS  350
#define FREESPIN_FORWARD_BRAKE_MS 120
#define FREESPIN_MIN_INTERVAL     18
#define FREESPIN_COAST_END_MS     280
#define FREESPIN_STOP_INTERVAL    130

struct freespin_gear {
    uint16_t interval_ms;
    uint8_t step_mult;
};

struct freespin_profile {
    struct freespin_gear gears[3];
    uint16_t max_duration_ms;
};

/*
 * 3 levels (1..3), each with 3 cruise gears (base + 2 re-flick gear-ups).
 * Keeps interval >= 18 ms (<= 55 Hz, safely above Windows 15 ms BLE CI) and caps
 * per-packet step_mult <= 4 for smooth compatibility with heavy PDF/document viewers.
 */
static const struct freespin_profile freespin_profiles[NMOUSE_INERTIA_MAX] = {
    /* 1: Slow */
    {
        .gears = {{36, 1}, {24, 1}, {18, 2}},
        .max_duration_ms = 1800,
    },
    /* 2: Standard */
    {
        .gears = {{24, 1}, {18, 2}, {18, 3}},
        .max_duration_ms = 2500,
    },
    /* 3: Hyper */
    {
        .gears = {{18, 2}, {18, 3}, {18, 4}},
        .max_duration_ms = 3500,
    },
};

struct freespin_state {
    bool active;
    uint8_t layer;
    int8_t phys_dir;
    int16_t unit_h;
    int16_t unit_v;
    uint16_t interval_ms;
    uint8_t step_mult;
    uint8_t gear_idx;
    int64_t end_uptime_ms;
    int64_t last_input_ms;
    /* Remembers recent forward-stopped cruise so a fast re-flick gears up cleanly */
    int8_t recent_dir;
    uint8_t recent_gear;
    int64_t recent_stop_ms;
};

static struct freespin_state g_fs = {0};
static uint32_t g_cancel_gen = 0;

static void freespin_work_cb(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(g_fs_work, freespin_work_cb);

/*
 * Relative HID scroll is a delta per report (matching ZMK's input_listener.c).
 * Sending 1 packet + clearing the internal scroll buffer halves BLE TX load and
 * prevents GATT TX buffer exhaustion during rapid free-spin + click braking.
 */
static void send_scroll_oneshot(int16_t h, int16_t v) {
    zmk_hid_mouse_scroll_set(h, v);
    zmk_endpoint_send_mouse_report();
    zmk_hid_mouse_scroll_set(0, 0);
}

static void freespin_cancel(bool clear_recent) {
    unsigned int key = irq_lock();
    g_fs.active = false;
    g_fs.gear_idx = 0;
    if (clear_recent) {
        g_fs.recent_dir = 0;
        g_fs.recent_gear = 0;
        g_fs.recent_stop_ms = 0;
    }
    g_cancel_gen++;
    irq_unlock(key);
    k_work_cancel_delayable(&g_fs_work);
}

static void freespin_work_cb(struct k_work *work) {
    ARG_UNUSED(work);

    struct nmouse_tuning_cfg rt_cfg;
    nmouse_tuning_get(&rt_cfg);

    int64_t now = k_uptime_get();

    unsigned int key = irq_lock();
    if (!g_fs.active || rt_cfg.inertia_lvl == 0) {
        g_fs.active = false;
        irq_unlock(key);
        return;
    }

    uint8_t layer = g_fs.layer;
    int16_t uh = g_fs.unit_h;
    int16_t uv = g_fs.unit_v;
    uint8_t mult = g_fs.step_mult;
    int64_t remaining = g_fs.end_uptime_ms - now;
    uint32_t next_ms = g_fs.interval_ms;

    bool cont = true;
    if (remaining <= 0) {
        /* Gentle 1x tail-off instead of abrupt stop */
        mult = 1;
        next_ms = (next_ms * 135U) / 100U + 6U;
        if (next_ms > FREESPIN_STOP_INTERVAL) {
            g_fs.active = false;
            g_fs.recent_dir = 0;
            g_fs.recent_gear = 0;
            cont = false;
        } else {
            g_fs.interval_ms = (uint16_t)next_ms;
            g_fs.step_mult = 1;
        }
    } else if (remaining < FREESPIN_COAST_END_MS) {
        if (mult > 1) {
            mult = 1;
            g_fs.step_mult = 1;
        }
        next_ms = (next_ms * 114U) / 100U + 2U;
        g_fs.interval_ms =
            (uint16_t)CLAMP(next_ms, FREESPIN_MIN_INTERVAL, FREESPIN_STOP_INTERVAL);
    }
    irq_unlock(key);

    /* Ensure the originating layer (L1) is still active and no higher nav/scroll layer is held */
    if (!zmk_keymap_layer_active(layer) || zmk_keymap_highest_layer_active() != layer) {
        freespin_cancel(true);
        return;
    }

    send_scroll_oneshot((int16_t)(uh * mult), (int16_t)(uv * mult));

    if (cont) {
        key = irq_lock();
        bool still_active = g_fs.active;
        irq_unlock(key);
        if (still_active) {
            k_work_reschedule(&g_fs_work, K_MSEC(next_ms));
        }
    }
}

static bool freespin_has_state(void) {
    unsigned int key = irq_lock();
    bool has = g_fs.active || (g_fs.recent_dir != 0);
    irq_unlock(key);
    return has;
}

static int freespin_cancel_event_listener(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *pos_ev = as_zmk_position_state_changed(eh);
    if (pos_ev != NULL) {
        /* Instant 0 ms brake on any button/key press (prevents Ctrl+scroll zoom accidents) */
        if (pos_ev->state && freespin_has_state()) {
            freespin_cancel(true);
        }
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (as_zmk_layer_state_changed(eh) != NULL) {
        if (freespin_has_state()) {
            freespin_cancel(true);
        }
        return ZMK_EV_EVENT_BUBBLE;
    }

#if IS_ENABLED(CONFIG_ZMK_BLE)
    if (as_zmk_ble_active_profile_changed(eh) != NULL) {
        if (freespin_has_state()) {
            freespin_cancel(true);
        }
        return ZMK_EV_EVENT_BUBBLE;
    }
#endif

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(nmouse_freespin_cancel, freespin_cancel_event_listener);
ZMK_SUBSCRIPTION(nmouse_freespin_cancel, zmk_position_state_changed);
ZMK_SUBSCRIPTION(nmouse_freespin_cancel, zmk_layer_state_changed);
#if IS_ENABLED(CONFIG_ZMK_BLE)
ZMK_SUBSCRIPTION(nmouse_freespin_cancel, zmk_ble_active_profile_changed);
#endif

struct behavior_nmouse_scroll_config {
    int32_t reverse_filter_ms;
    bool accel_enabled;
    int32_t accel_mid_ms;
    int32_t accel_fast_ms;
    int32_t accel_mid_mult;
    int32_t accel_fast_mult;
};

struct nmouse_scroll_state {
    int64_t last_tick_ms;
    int64_t prev_dt_ms;
    uint32_t seen_cancel_gen;
    int8_t last_dir;
    uint8_t accel_streak;
    bool has_last_tick;
    bool reverse_suppressed;
};

struct behavior_nmouse_scroll_data {
    int64_t remainder_udeg[ZMK_KEYMAP_SENSORS_LEN][ZMK_KEYMAP_LAYERS_LEN];
    int32_t triggers[ZMK_KEYMAP_SENSORS_LEN][ZMK_KEYMAP_LAYERS_LEN];
    struct nmouse_scroll_state state[ZMK_KEYMAP_SENSORS_LEN];
};

static inline void reset_scroll_state(struct nmouse_scroll_state *st, uint32_t gen) {
    st->last_dir = 0;
    st->accel_streak = 0;
    st->prev_dt_ms = ACCEL_RESET_IDLE_MS;
    st->reverse_suppressed = false;
    st->has_last_tick = false;
    st->seen_cancel_gen = gen;
}

static int behavior_nmouse_scroll_accept_data(
    struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event,
    const struct zmk_sensor_config *sensor_config, size_t channel_data_size,
    const struct zmk_sensor_channel_data *channel_data) {
    if (channel_data_size == 0 || channel_data == NULL) {
        return -EINVAL;
    }

    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    if (dev == NULL) {
        return -ENODEV;
    }

    int sensor_index = ZMK_SENSOR_POSITION_FROM_VIRTUAL_KEY_POSITION(event.position);
    if (sensor_index < 0 || sensor_index >= ZMK_KEYMAP_SENSORS_LEN ||
        event.layer >= ZMK_KEYMAP_LAYERS_LEN) {
        return -EINVAL;
    }

    struct behavior_nmouse_scroll_data *data = dev->data;
    const struct sensor_value value = channel_data[0].value;
    int64_t delta_udeg = (int64_t)value.val1 * 1000000LL + (int64_t)value.val2;

    int64_t *rem = &data->remainder_udeg[sensor_index][event.layer];
    if ((delta_udeg > 0 && *rem < 0) || (delta_udeg < 0 && *rem > 0)) {
        *rem = 0;
    }

    *rem += delta_udeg;

    int32_t tpr = (sensor_config != NULL && sensor_config->triggers_per_rotation > 0)
                      ? sensor_config->triggers_per_rotation
                      : 24;
    int64_t trigger_udeg = 360000000LL / tpr;
    if (trigger_udeg <= 0) {
        trigger_udeg = 15000000LL;
    }

    int32_t triggers = (int32_t)(*rem / trigger_udeg);
    *rem %= trigger_udeg;
    data->triggers[sensor_index][event.layer] = triggers;

    return 0;
}

static int behavior_nmouse_scroll_process(struct zmk_behavior_binding *binding,
                                          struct zmk_behavior_binding_event event,
                                          enum behavior_sensor_binding_process_mode mode) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    if (dev == NULL) {
        return -ENODEV;
    }

    int sensor_index = ZMK_SENSOR_POSITION_FROM_VIRTUAL_KEY_POSITION(event.position);
    if (sensor_index < 0 || sensor_index >= ZMK_KEYMAP_SENSORS_LEN ||
        event.layer >= ZMK_KEYMAP_LAYERS_LEN) {
        return -EINVAL;
    }

    const struct behavior_nmouse_scroll_config *cfg = dev->config;
    struct behavior_nmouse_scroll_data *data = dev->data;

    int32_t triggers = data->triggers[sensor_index][event.layer];
    data->triggers[sensor_index][event.layer] = 0;

    if (mode != BEHAVIOR_SENSOR_BINDING_PROCESS_MODE_TRIGGER || triggers == 0) {
        return ZMK_BEHAVIOR_TRANSPARENT;
    }

    struct nmouse_scroll_state *st = &data->state[sensor_index];
    int8_t dir = (triggers > 0) ? 1 : -1;
    int32_t abs_trig = (triggers > 0) ? triggers : -triggers;
    int64_t now = k_uptime_get();

    /* Atomic snapshot of free-spin state & cancel generation (avoids 64-bit torn reads on 32-bit MCU) */
    struct freespin_state fs_snap;
    uint32_t cur_gen;
    unsigned int snap_key = irq_lock();
    fs_snap = g_fs;
    cur_gen = g_cancel_gen;
    irq_unlock(snap_key);

    /* Reset scroll filter/streak state if a button/layer/profile brake occurred since last tick */
    if (st->seen_cancel_gen != cur_gen) {
        reset_scroll_state(st, cur_gen);
    }

    struct nmouse_tuning_cfg rt_cfg;
    nmouse_tuning_get(&rt_cfg);

    /*
     * Auto Free-Spin mode handling:
     * - Opposite direction tick: instant clean brake (consumes 1 brake notch)
     * - Forward slow tick (> 120 ms since last physical tick): instant clean stop
     *   (remembers recent gear for 350 ms so if it's actually the start of a fast
     *    re-flick, the 3rd rapid tick re-engages 1 gear higher without ever locking up!)
     * - Forward continuous fast tail of the initial flick (<= 120 ms): keep cruising smoothly
     */
    if (fs_snap.active) {
        if (!cfg->accel_enabled || rt_cfg.inertia_lvl == 0) {
            freespin_cancel(true);
            reset_scroll_state(st, g_cancel_gen);
        } else if (dir != fs_snap.phys_dir) {
            freespin_cancel(true);
            reset_scroll_state(st, g_cancel_gen);
            return ZMK_BEHAVIOR_OPAQUE;
        } else {
            int64_t since_input = now - fs_snap.last_input_ms;
            if (since_input > FREESPIN_FORWARD_BRAKE_MS) {
                /* User nudged wheel forward after finger left -> stop cruise immediately */
                unsigned int key = irq_lock();
                g_fs.recent_dir = dir;
                g_fs.recent_gear = g_fs.gear_idx;
                g_fs.recent_stop_ms = now;
                irq_unlock(key);

                freespin_cancel(false);
                reset_scroll_state(st, g_cancel_gen);
                /* Fall through so this 1st tick registers cleanly & can start a fast re-flick */
            } else {
                /* Still part of the same continuous flick: keep timer alive & extend duration */
                uint8_t lvl = CLAMP(rt_cfg.inertia_lvl, 1, NMOUSE_INERTIA_MAX);
                const struct freespin_profile *prof = &freespin_profiles[lvl - 1];
                uint16_t reschedule_ms;

                unsigned int key = irq_lock();
                g_fs.last_input_ms = now;
                g_fs.end_uptime_ms = now + prof->max_duration_ms;
                reschedule_ms = g_fs.interval_ms;
                irq_unlock(key);

                /* Guarantee timer is never left unscheduled while active */
                if (!k_work_delayable_is_pending(&g_fs_work)) {
                    k_work_reschedule(&g_fs_work, K_MSEC(reschedule_ms));
                }
                return ZMK_BEHAVIOR_OPAQUE;
            }
        }
    }

    int64_t dt = st->has_last_tick ? (now - st->last_tick_ms) : INT64_MAX;
    if (dt < 0) {
        dt = 0;
    }

    int32_t reverse_filter_ms = (int32_t)rt_cfg.rev_filter_ms;

    /*
     * Single-tick reverse-glitch suppression:
     * Ignore at most one single reverse tick arriving within reverse_filter_ms
     * of the last accepted tick without updating last_dir/last_tick_ms, so a
     * deliberate fast reversal is accepted immediately on the 2nd tick.
     */
    if (reverse_filter_ms > 0 && st->last_dir != 0 && dir != st->last_dir &&
        dt <= reverse_filter_ms && !st->reverse_suppressed && abs_trig == 1) {
        st->reverse_suppressed = true;
        LOG_DBG("Suppressed reverse glitch (dt=%lld ms)", (long long)dt);
        return ZMK_BEHAVIOR_OPAQUE;
    }

    st->reverse_suppressed = false;

    int64_t eff_dt = dt / abs_trig;
    int64_t avg_dt = eff_dt;

    if (dir != st->last_dir || !st->has_last_tick || dt > ACCEL_RESET_IDLE_MS) {
        st->accel_streak = 1;
        st->prev_dt_ms = ACCEL_RESET_IDLE_MS;
        avg_dt = ACCEL_RESET_IDLE_MS;
    } else {
        int32_t next_streak = (int32_t)st->accel_streak + abs_trig;
        st->accel_streak = (uint8_t)MIN(next_streak, UINT8_MAX);
        avg_dt = (st->prev_dt_ms + eff_dt) / 2;
        st->prev_dt_ms = eff_dt;
    }

    st->last_dir = dir;
    st->last_tick_ms = now;
    st->has_last_tick = true;

    int32_t mult = 1;
    if (cfg->accel_enabled && rt_cfg.accel_en && rt_cfg.inertia_lvl == 0 &&
        st->accel_streak >= 2) {
        if (st->accel_streak >= 3 && eff_dt <= cfg->accel_fast_ms) {
            mult = (int32_t)rt_cfg.accel_fast;
        } else if (eff_dt <= cfg->accel_mid_ms) {
            mult = (int32_t)rt_cfg.accel_mid;
        }
    }

    uint32_t param = (triggers > 0) ? binding->param1 : binding->param2;
    int16_t raw_h = MOVE_X_DECODE(param);
    int16_t raw_v = MOVE_Y_DECODE(param);

#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)
    const int32_t step = 16;
    const int32_t max_val = 32767;
#else
    const int32_t step = 1;
    const int32_t max_val = 127;
#endif

    int32_t h_dir = (raw_h > 0) ? 1 : ((raw_h < 0) ? -1 : 0);
    int32_t v_dir = (raw_v > 0) ? 1 : ((raw_v < 0) ? -1 : 0);

    int32_t out_h = CLAMP(h_dir * step * mult * abs_trig, -max_val, max_val);
    int32_t out_v = CLAMP(v_dir * step * mult * abs_trig, -max_val, max_val);

    send_scroll_oneshot((int16_t)out_h, (int16_t)out_v);

    /* Engage Auto Free-Spin cruise on deliberate fast flick (Windows L1 only) */
    if (cfg->accel_enabled && rt_cfg.inertia_lvl > 0) {
        unsigned int key = irq_lock();
        int8_t rec_dir = g_fs.recent_dir;
        uint8_t rec_gear = g_fs.recent_gear;
        int64_t rec_stop = g_fs.recent_stop_ms;
        irq_unlock(key);

        bool is_recent_reflick =
            (rec_dir == dir && (now - rec_stop) <= FREESPIN_REENGAGE_WIN_MS);
        uint8_t needed_streak =
            is_recent_reflick ? FREESPIN_REENGAGE_STREAK : FREESPIN_TRIGGER_STREAK;

        if (st->accel_streak >= needed_streak && avg_dt <= FREESPIN_TRIGGER_AVG_MS) {
            uint8_t lvl = CLAMP(rt_cfg.inertia_lvl, 1, NMOUSE_INERTIA_MAX);
            const struct freespin_profile *prof = &freespin_profiles[lvl - 1];
            uint8_t next_gear = is_recent_reflick ? (uint8_t)MIN(rec_gear + 1U, 2U) : 0U;

            key = irq_lock();
            g_fs.active = true;
            g_fs.layer = event.layer;
            g_fs.phys_dir = dir;
            g_fs.unit_h = (int16_t)(h_dir * step);
            g_fs.unit_v = (int16_t)(v_dir * step);
            g_fs.gear_idx = next_gear;
            g_fs.interval_ms = prof->gears[next_gear].interval_ms;
            g_fs.step_mult = prof->gears[next_gear].step_mult;
            g_fs.last_input_ms = now;
            g_fs.end_uptime_ms = now + prof->max_duration_ms;
            g_fs.recent_dir = 0;
            g_fs.recent_gear = 0;
            irq_unlock(key);

            k_work_reschedule(&g_fs_work, K_MSEC(prof->gears[next_gear].interval_ms));
        }
    }

    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_nmouse_scroll_driver_api = {
    .sensor_binding_accept_data = behavior_nmouse_scroll_accept_data,
    .sensor_binding_process = behavior_nmouse_scroll_process,
};

#define NMOUSE_SCROLL_INST(n)                                                                      \
    static const struct behavior_nmouse_scroll_config behavior_nmouse_scroll_config_##n = {        \
        .reverse_filter_ms = DT_INST_PROP(n, reverse_filter_ms),                                   \
        .accel_enabled = DT_INST_PROP(n, accel_enabled),                                           \
        .accel_mid_ms = DT_INST_PROP(n, accel_mid_ms),                                             \
        .accel_fast_ms = DT_INST_PROP(n, accel_fast_ms),                                           \
        .accel_mid_mult = DT_INST_PROP(n, accel_mid_mult),                                         \
        .accel_fast_mult = DT_INST_PROP(n, accel_fast_mult),                                       \
    };                                                                                             \
    static struct behavior_nmouse_scroll_data behavior_nmouse_scroll_data_##n = {};                \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, &behavior_nmouse_scroll_data_##n,                       \
                            &behavior_nmouse_scroll_config_##n, POST_KERNEL,                       \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,                                   \
                            &behavior_nmouse_scroll_driver_api);

DT_INST_FOREACH_STATUS_OKAY(NMOUSE_SCROLL_INST)
