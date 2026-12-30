/*
 * Copyright (c) 2026 hrhmshdm
 * SPDX-License-Identifier: MIT
 *
 * Per-BLE-profile Windows / Mac OS layer toggle with Zephyr Settings persistence.
 */

#define DT_DRV_COMPAT zmk_behavior_os_mode

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/keymap.h>

#if IS_ENABLED(CONFIG_ZMK_BLE)
#include <zmk/ble.h>
#include <zmk/events/ble_active_profile_changed.h>
#endif

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#define OS_MODE_WIN 0
#define OS_MODE_MAC 1

#define WIN_BASE_LAYER 1
#define MAC_BASE_LAYER 2
#define OS_PROFILE_COUNT 5

/* Default OS per profile: Profile 0 = Windows, Profile 1 = Mac, others = Windows */
static uint8_t profile_os_modes[OS_PROFILE_COUNT] = {
    OS_MODE_WIN,
    OS_MODE_MAC,
    OS_MODE_WIN,
    OS_MODE_WIN,
    OS_MODE_WIN,
};

static uint8_t get_current_profile(void) {
#if IS_ENABLED(CONFIG_ZMK_BLE)
    uint8_t idx = zmk_ble_active_profile_index();
    if (idx < OS_PROFILE_COUNT) {
        return idx;
    }
#endif
    return 0;
}

static void apply_os_layer(uint8_t profile_idx) {
    if (profile_idx >= OS_PROFILE_COUNT) {
        profile_idx = 0;
    }

    if (profile_os_modes[profile_idx] == OS_MODE_MAC) {
        zmk_keymap_layer_deactivate(WIN_BASE_LAYER, false);
        zmk_keymap_layer_activate(MAC_BASE_LAYER, false);
        LOG_INF("Profile %u -> Mac layer (%d)", profile_idx, MAC_BASE_LAYER);
    } else {
        zmk_keymap_layer_deactivate(MAC_BASE_LAYER, false);
        zmk_keymap_layer_activate(WIN_BASE_LAYER, false);
        LOG_INF("Profile %u -> Windows layer (%d)", profile_idx, WIN_BASE_LAYER);
    }
}

static void apply_initial_layer_work_cb(struct k_work *work) {
    apply_os_layer(get_current_profile());
}

static K_WORK_DELAYABLE_DEFINE(apply_initial_layer_work, apply_initial_layer_work_cb);

#if IS_ENABLED(CONFIG_SETTINGS)
static void os_mode_save_work_cb(struct k_work *work) {
    int rc = settings_save_one("nmouse/os_modes", profile_os_modes, sizeof(profile_os_modes));
    if (rc < 0) {
        LOG_ERR("Failed to save OS modes (%d)", rc);
    }
}

static K_WORK_DELAYABLE_DEFINE(os_mode_save_work, os_mode_save_work_cb);

static void os_mode_schedule_save(void) {
    k_work_reschedule(&os_mode_save_work, K_MSEC(100));
}

static int os_mode_settings_set(const char *name, size_t len, settings_read_cb read_cb,
                                void *cb_arg) {
    const char *next;
    if (settings_name_steq(name, "os_modes", &next) && !next) {
        if (len != sizeof(profile_os_modes)) {
            return -EINVAL;
        }
        int rc = read_cb(cb_arg, profile_os_modes, sizeof(profile_os_modes));
        return (rc >= 0) ? 0 : rc;
    }
    return -ENOENT;
}

static int os_mode_settings_commit(void) {
    /* Delay briefly so BLE active_profile settings finish loading first */
    k_work_reschedule(&apply_initial_layer_work, K_MSEC(50));
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(nmouse_os_mode, "nmouse", NULL, os_mode_settings_set,
                               os_mode_settings_commit, NULL);
#else
static void os_mode_schedule_save(void) {}
#endif

static int os_mode_sys_init(void) {
    k_work_reschedule(&apply_initial_layer_work, K_MSEC(100));
    return 0;
}

SYS_INIT(os_mode_sys_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

#if IS_ENABLED(CONFIG_ZMK_BLE)
static int os_mode_ble_profile_listener(const zmk_event_t *eh) {
    const struct zmk_ble_active_profile_changed *ev = as_zmk_ble_active_profile_changed(eh);
    if (!ev) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    apply_os_layer(ev->index);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(behavior_os_mode, os_mode_ble_profile_listener);
ZMK_SUBSCRIPTION(behavior_os_mode, zmk_ble_active_profile_changed);
#endif

static int on_keymap_binding_pressed(struct zmk_behavior_binding *binding,
                                     struct zmk_behavior_binding_event event) {
    ARG_UNUSED(binding);
    ARG_UNUSED(event);

    uint8_t idx = get_current_profile();
    profile_os_modes[idx] =
        (profile_os_modes[idx] == OS_MODE_MAC) ? OS_MODE_WIN : OS_MODE_MAC;

    apply_os_layer(idx);
    os_mode_schedule_save();

    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_keymap_binding_released(struct zmk_behavior_binding *binding,
                                      struct zmk_behavior_binding_event event) {
    ARG_UNUSED(binding);
    ARG_UNUSED(event);
    return ZMK_BEHAVIOR_OPAQUE;
}

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
static const struct behavior_parameter_metadata os_mode_empty_metadata = {
    .sets_len = 0,
    .sets = NULL,
};
#endif

static const struct behavior_driver_api behavior_os_mode_driver_api = {
    .binding_pressed = on_keymap_binding_pressed,
    .binding_released = on_keymap_binding_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata = &os_mode_empty_metadata,
#endif
};

#define OS_MODE_INST(n)                                                                            \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_os_mode_driver_api);

DT_INST_FOREACH_STATUS_OKAY(OS_MODE_INST)
