/*
 * Copyright (c) 2026 hrhmshdm
 * SPDX-License-Identifier: MIT
 *
 * Runtime sensor rotation, pointer speed scaling, and drag scroll scaling
 * input processor with Q10 fixed-point arithmetic, remainder tracking,
 * and Zephyr Settings persistence.
 *
 * param1 modes:
 *   0 = sensor XY rotation only (for drag scroll pre-stage)
 *   1 = sensor XY rotation + pointer speed scaling (for cursor movement)
 *   2 = drag scroll divisor scaling (1 / drag_div, for WHEEL / HWHEEL)
 */

#define DT_DRV_COMPAT zmk_input_processor_nmouse_tuning

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/util.h>

#include <drivers/input_processor.h>

#include "nmouse_tuning.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#define NMOUSE_MAX_LISTENERS 4

/* Q10 (1024 = 1.0) cos/sin lookup tables for 0..30 deg in 1-deg steps */
static const int32_t cos_table_q10[31] = {
    1024, 1024, 1023, 1023, 1022, 1020, 1018, 1016, 1014, 1011, 1008,
    1005, 1002, 998,  994,  989,  984,  979,  974,  968,  962,  956,
    949,  943,  935,  928,  920,  912,  904,  896,  887,
};

static const int32_t sin_table_q10[31] = {
    0,   18,  36,  54,  71,  89,  107, 125, 143, 160, 178,
    195, 213, 230, 248, 265, 282, 299, 316, 333, 350, 367,
    384, 400, 417, 433, 449, 465, 481, 496, 512,
};

static const struct nmouse_tuning_cfg default_cfg = {
    .magic = NMOUSE_TUNING_MAGIC,
    .version = NMOUSE_TUNING_VERSION,
    .rot_deg = 0,
    .speed_pct = 100,
    .accel_en = 0,
    .accel_mid = 2,
    .accel_fast = 4,
    .rev_filter_ms = 40,
    .drag_div = 4,
    .inertia_lvl = 2,
};

static struct nmouse_tuning_cfg tuning_cfg = {
    .magic = NMOUSE_TUNING_MAGIC,
    .version = NMOUSE_TUNING_VERSION,
    .rot_deg = 0,
    .speed_pct = 100,
    .accel_en = 0,
    .accel_mid = 2,
    .accel_fast = 4,
    .rev_filter_ms = 40,
    .drag_div = 4,
    .inertia_lvl = 2,
};

static uint32_t tuning_gen = 0;

struct nmouse_tuning_listener_state {
    int32_t pending_x;
    int32_t pending_y;
    int32_t rem_x;
    int32_t rem_y;
    int32_t rem_wheel;
    int32_t rem_hwheel;
    uint32_t seen_gen;
    uint8_t bypass_events;
};

struct nmouse_tuning_data {
    struct nmouse_tuning_listener_state listeners[NMOUSE_MAX_LISTENERS];
};

static void sanitize_tuning_cfg(struct nmouse_tuning_cfg *cfg) {
    cfg->magic = NMOUSE_TUNING_MAGIC;
    cfg->version = NMOUSE_TUNING_VERSION;
    cfg->rot_deg = (int8_t)CLAMP(cfg->rot_deg, NMOUSE_ROT_MIN_DEG, NMOUSE_ROT_MAX_DEG);
    cfg->speed_pct = (uint16_t)CLAMP(cfg->speed_pct, NMOUSE_SPEED_MIN_PCT, NMOUSE_SPEED_MAX_PCT);
    cfg->accel_en = cfg->accel_en ? 1U : 0U;
    cfg->accel_mid = (uint8_t)CLAMP(cfg->accel_mid, NMOUSE_ACCEL_MID_MIN, NMOUSE_ACCEL_MID_MAX);
    cfg->accel_fast = (uint8_t)CLAMP(cfg->accel_fast, NMOUSE_ACCEL_FAST_MIN, NMOUSE_ACCEL_FAST_MAX);
    cfg->rev_filter_ms = (uint8_t)CLAMP(cfg->rev_filter_ms, 0, NMOUSE_REV_FILTER_MAX);
    cfg->drag_div = (uint8_t)CLAMP(cfg->drag_div, NMOUSE_DRAG_DIV_MIN, NMOUSE_DRAG_DIV_MAX);
    cfg->inertia_lvl = (uint8_t)CLAMP(cfg->inertia_lvl, 0, NMOUSE_INERTIA_MAX);
    /* Enforce mutual exclusion between Auto Free-Spin and velocity acceleration */
    if (cfg->inertia_lvl > 0U && cfg->accel_en != 0U) {
        cfg->accel_en = 0U;
    }
}

#if IS_ENABLED(CONFIG_SETTINGS)
static void tuning_save_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    struct nmouse_tuning_cfg snap;
    unsigned int key = irq_lock();
    snap = tuning_cfg;
    irq_unlock(key);

    int rc = settings_save_one("nmouse_tune/cfg", &snap, sizeof(snap));
    if (rc < 0) {
        LOG_ERR("Failed to save nmouse tuning (%d)", rc);
    }
}

static K_WORK_DELAYABLE_DEFINE(tuning_save_work, tuning_save_work_cb);

static void tuning_schedule_save(void) {
    k_work_reschedule(&tuning_save_work, K_MSEC(200));
}

struct nmouse_tuning_cfg_v2 {
    uint16_t magic;
    uint8_t version;
    int8_t rot_deg;
    uint16_t speed_pct;
    uint8_t accel_en;
    uint8_t accel_mid;
    uint8_t accel_fast;
    uint8_t rev_filter_ms;
    uint8_t drag_div;
};

BUILD_ASSERT(offsetof(struct nmouse_tuning_cfg, drag_div) ==
                 offsetof(struct nmouse_tuning_cfg_v2, drag_div),
             "v2/v3 tuning struct prefix layout mismatch");

static int tuning_settings_set(const char *name, size_t len, settings_read_cb read_cb,
                               void *cb_arg) {
    const char *next;
    if (settings_name_steq(name, "cfg", &next) && !next) {
        if (len == sizeof(tuning_cfg) || len == sizeof(struct nmouse_tuning_cfg_v2)) {
            struct nmouse_tuning_cfg loaded = default_cfg;
            int rc = read_cb(cb_arg, &loaded, len);
            if (rc < 0) {
                return rc;
            }
            if (loaded.magic != NMOUSE_TUNING_MAGIC) {
                return -EINVAL;
            }
            if (loaded.version == NMOUSE_TUNING_VERSION && len == sizeof(tuning_cfg)) {
                sanitize_tuning_cfg(&loaded);
            } else if (loaded.version == 2U && len == sizeof(struct nmouse_tuning_cfg_v2)) {
                /* Seamless v2 -> v3 migration: preserve calibration, adopt Free-Spin default */
                loaded.version = NMOUSE_TUNING_VERSION;
                loaded.accel_en = default_cfg.accel_en;
                loaded.inertia_lvl = default_cfg.inertia_lvl;
                sanitize_tuning_cfg(&loaded);
            } else {
                return -EINVAL;
            }
            unsigned int key = irq_lock();
            tuning_cfg = loaded;
            tuning_gen++;
            irq_unlock(key);
            return 0;
        }
        return -EINVAL;
    }
    return -ENOENT;
}

SETTINGS_STATIC_HANDLER_DEFINE(nmouse_tune, "nmouse_tune", NULL, tuning_settings_set, NULL, NULL);
#else
static void tuning_schedule_save(void) {}
#endif

void nmouse_tuning_get(struct nmouse_tuning_cfg *out) {
    if (out == NULL) {
        return;
    }
    unsigned int key = irq_lock();
    *out = tuning_cfg;
    irq_unlock(key);
}

bool nmouse_tuning_set_param(const char *key_name, int32_t value) {
    if (key_name == NULL) {
        return false;
    }

    unsigned int key = irq_lock();
    struct nmouse_tuning_cfg next = tuning_cfg;
    bool ok = true;

    if (strcmp(key_name, "rot") == 0) {
        next.rot_deg = (int8_t)CLAMP(value, NMOUSE_ROT_MIN_DEG, NMOUSE_ROT_MAX_DEG);
    } else if (strcmp(key_name, "speed") == 0) {
        next.speed_pct = (uint16_t)CLAMP(value, NMOUSE_SPEED_MIN_PCT, NMOUSE_SPEED_MAX_PCT);
    } else if (strcmp(key_name, "accel") == 0) {
        next.accel_en = (value != 0) ? 1U : 0U;
        if (next.accel_en != 0U) {
            next.inertia_lvl = 0U;
        }
    } else if (strcmp(key_name, "mid") == 0) {
        next.accel_mid = (uint8_t)CLAMP(value, NMOUSE_ACCEL_MID_MIN, NMOUSE_ACCEL_MID_MAX);
    } else if (strcmp(key_name, "fast") == 0) {
        next.accel_fast = (uint8_t)CLAMP(value, NMOUSE_ACCEL_FAST_MIN, NMOUSE_ACCEL_FAST_MAX);
    } else if (strcmp(key_name, "rev") == 0) {
        next.rev_filter_ms = (uint8_t)CLAMP(value, 0, NMOUSE_REV_FILTER_MAX);
    } else if (strcmp(key_name, "drag") == 0) {
        next.drag_div = (uint8_t)CLAMP(value, NMOUSE_DRAG_DIV_MIN, NMOUSE_DRAG_DIV_MAX);
    } else if (strcmp(key_name, "inertia") == 0) {
        next.inertia_lvl = (uint8_t)CLAMP(value, 0, NMOUSE_INERTIA_MAX);
        if (next.inertia_lvl > 0U) {
            next.accel_en = 0U;
        }
    } else {
        ok = false;
    }

    if (ok) {
        sanitize_tuning_cfg(&next);
        tuning_cfg = next;
        tuning_gen++;
    }
    irq_unlock(key);

    if (ok) {
        tuning_schedule_save();
    }
    return ok;
}

void nmouse_tuning_reset(void) {
    unsigned int key = irq_lock();
    tuning_cfg = default_cfg;
    tuning_gen++;
    irq_unlock(key);
    tuning_schedule_save();
}

static int handle_drag_scroll_scale(struct nmouse_tuning_listener_state *st,
                                    struct input_event *event, int32_t div) {
    if (event->type != INPUT_EV_REL ||
        (event->code != INPUT_REL_WHEEL && event->code != INPUT_REL_HWHEEL)) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    if (div <= 1) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    int32_t *rem = (event->code == INPUT_REL_WHEEL) ? &st->rem_wheel : &st->rem_hwheel;
    int32_t acc = *rem + (int32_t)event->value;
    int32_t out = acc / div;
    *rem = acc % div;
    event->value = out;

    if (out == 0 && !event->sync) {
        return ZMK_INPUT_PROC_STOP;
    }
    return ZMK_INPUT_PROC_CONTINUE;
}

static int nmouse_tuning_handle_event(const struct device *dev, struct input_event *event,
                                      uint32_t param1, uint32_t param2,
                                      struct zmk_input_processor_state *state) {
    ARG_UNUSED(param2);

    struct nmouse_tuning_data *data = dev->data;
    uint8_t lidx = (state != NULL && state->input_device_index < NMOUSE_MAX_LISTENERS)
                       ? state->input_device_index
                       : 0;
    struct nmouse_tuning_listener_state *st = &data->listeners[lidx];

    if (st->seen_gen != tuning_gen) {
        st->pending_x = 0;
        st->pending_y = 0;
        st->rem_x = 0;
        st->rem_y = 0;
        st->rem_wheel = 0;
        st->rem_hwheel = 0;
        st->seen_gen = tuning_gen;
    }

    /* Mode 2: runtime drag scroll divisor scaling (WHEEL / HWHEEL) */
    if (param1 == 2U) {
        return handle_drag_scroll_scale(st, event, (int32_t)tuning_cfg.drag_div);
    }

    /* Modes 0 & 1: sensor XY rotation (+ optional pointer speed scaling) */
    if (event->type != INPUT_EV_REL ||
        (event->code != INPUT_REL_X && event->code != INPUT_REL_Y)) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    /* Let re-injected transformed X/Y events pass straight through */
    if (st->bypass_events > 0) {
        st->bypass_events--;
        return ZMK_INPUT_PROC_CONTINUE;
    }

    int8_t rot_deg = tuning_cfg.rot_deg;
    bool apply_scale = (param1 == 1U);
    int32_t scale = apply_scale ? (((int32_t)tuning_cfg.speed_pct * 1024 + 50) / 100) : 1024;

    /* Fast path: no rotation and 1.0x scale */
    if (rot_deg == 0 && scale == 1024) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    /* Scaling-only path: independent axes, no event re-injection needed */
    if (rot_deg == 0) {
        int32_t *rem = (event->code == INPUT_REL_X) ? &st->rem_x : &st->rem_y;
        int32_t acc = *rem + ((int32_t)event->value * scale);
        int32_t out = acc / 1024;
        *rem = acc % 1024;
        event->value = out;
        if (out == 0 && !event->sync) {
            return ZMK_INPUT_PROC_STOP;
        }
        return ZMK_INPUT_PROC_CONTINUE;
    }

    /* Rotation path: accumulate X and Y until sync, then rotate (+ optional scale) */
    if (event->code == INPUT_REL_X) {
        st->pending_x += event->value;
    } else {
        st->pending_y += event->value;
    }

    if (!event->sync) {
        return ZMK_INPUT_PROC_STOP;
    }

    int32_t x = st->pending_x;
    int32_t y = st->pending_y;
    st->pending_x = 0;
    st->pending_y = 0;

    int32_t abs_deg = (rot_deg >= 0) ? rot_deg : -rot_deg;
    if (abs_deg >= (int32_t)ARRAY_SIZE(cos_table_q10)) {
        abs_deg = (int32_t)ARRAY_SIZE(cos_table_q10) - 1;
    }

    int32_t c = cos_table_q10[abs_deg];
    int32_t s = (rot_deg >= 0) ? sin_table_q10[abs_deg] : -sin_table_q10[abs_deg];

    int32_t rx_q10 = (x * c) - (y * s);
    int32_t ry_q10 = (x * s) + (y * c);

    if (scale != 1024) {
        rx_q10 = (rx_q10 * scale) / 1024;
        ry_q10 = (ry_q10 * scale) / 1024;
    }

    int32_t acc_x = st->rem_x + rx_q10;
    int32_t acc_y = st->rem_y + ry_q10;

    int32_t out_x = acc_x / 1024;
    int32_t out_y = acc_y / 1024;
    st->rem_x = acc_x % 1024;
    st->rem_y = acc_y % 1024;

    if (out_x == 0 && out_y == 0) {
        return ZMK_INPUT_PROC_STOP;
    }

    if (out_x != 0 && out_y == 0) {
        event->code = INPUT_REL_X;
        event->value = out_x;
        return ZMK_INPUT_PROC_CONTINUE;
    }

    if (out_x == 0 && out_y != 0) {
        event->code = INPUT_REL_Y;
        event->value = out_y;
        return ZMK_INPUT_PROC_CONTINUE;
    }

    /* Both axes non-zero: re-inject paired X (no sync) + Y (sync) with bypass guard */
    st->bypass_events += 2;
    int rc_x = input_report_rel(event->dev, INPUT_REL_X, out_x, false, K_NO_WAIT);
    if (rc_x < 0) {
        st->bypass_events = (st->bypass_events >= 2) ? (st->bypass_events - 2) : 0;
        event->code = INPUT_REL_Y;
        event->value = out_y;
        return ZMK_INPUT_PROC_CONTINUE;
    }

    int rc_y = input_report_rel(event->dev, INPUT_REL_Y, out_y, true, K_NO_WAIT);
    if (rc_y < 0) {
        st->bypass_events = (st->bypass_events >= 1) ? (st->bypass_events - 1) : 0;
        event->code = INPUT_REL_Y;
        event->value = out_y;
        return ZMK_INPUT_PROC_CONTINUE;
    }

    return ZMK_INPUT_PROC_STOP;
}

static const struct zmk_input_processor_driver_api nmouse_tuning_driver_api = {
    .handle_event = nmouse_tuning_handle_event,
};

#define NMOUSE_TUNING_INST(n)                                                                      \
    static struct nmouse_tuning_data nmouse_tuning_data_##n = {};                                  \
    DEVICE_DT_INST_DEFINE(n, NULL, NULL, &nmouse_tuning_data_##n, NULL, POST_KERNEL,               \
                          CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &nmouse_tuning_driver_api);

DT_INST_FOREACH_STATUS_OKAY(NMOUSE_TUNING_INST)
