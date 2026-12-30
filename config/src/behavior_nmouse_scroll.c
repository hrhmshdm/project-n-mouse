/*
 * Copyright (c) 2026 hrhmshdm
 * SPDX-License-Identifier: MIT
 *
 * Custom one-shot encoder mouse scroll behavior with:
 * - Single-tick reverse-glitch (chattering) suppression
 * - Optional velocity-based scroll acceleration (e.g. Windows L1 only)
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
#include <zmk/hid.h>
#include <zmk/keymap.h>
#include <zmk/sensors.h>
#include <zmk/virtual_key_position.h>

#include "nmouse_tuning.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#ifndef ZMK_KEYMAP_SENSORS_LEN
#define ZMK_KEYMAP_SENSORS_LEN 4
#endif

#ifndef ZMK_KEYMAP_LAYERS_LEN
#define ZMK_KEYMAP_LAYERS_LEN 16
#endif

#define ACCEL_RESET_IDLE_MS 150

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
    int64_t dt = st->has_last_tick ? (now - st->last_tick_ms) : INT64_MAX;
    if (dt < 0) {
        dt = 0;
    }

    struct nmouse_tuning_cfg rt_cfg;
    nmouse_tuning_get(&rt_cfg);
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

    if (dir != st->last_dir || !st->has_last_tick || dt > ACCEL_RESET_IDLE_MS) {
        st->accel_streak = 1;
    } else if (st->accel_streak < UINT8_MAX) {
        st->accel_streak++;
    }

    st->last_dir = dir;
    st->last_tick_ms = now;
    st->has_last_tick = true;

    int32_t mult = 1;
    if (cfg->accel_enabled && rt_cfg.accel_en && st->accel_streak >= 2) {
        int64_t eff_dt = dt / abs_trig;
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

    zmk_hid_mouse_scroll_set((int16_t)out_h, (int16_t)out_v);
    zmk_endpoint_send_mouse_report();

    zmk_hid_mouse_scroll_set(0, 0);
    zmk_endpoint_send_mouse_report();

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
