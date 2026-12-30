/*
 * Copyright (c) 2026 hrhmshdm
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define NMOUSE_TUNING_MAGIC   0x4E4DU /* 'NM' */
#define NMOUSE_TUNING_VERSION 3U

#define NMOUSE_ROT_MIN_DEG     (-30)
#define NMOUSE_ROT_MAX_DEG     (30)
#define NMOUSE_SPEED_MIN_PCT   50
#define NMOUSE_SPEED_MAX_PCT   200
#define NMOUSE_ACCEL_MID_MIN   1
#define NMOUSE_ACCEL_MID_MAX   6
#define NMOUSE_ACCEL_FAST_MIN  1
#define NMOUSE_ACCEL_FAST_MAX  10
#define NMOUSE_REV_FILTER_MAX  60
#define NMOUSE_DRAG_DIV_MIN    1
#define NMOUSE_DRAG_DIV_MAX    8
#define NMOUSE_INERTIA_MAX     3

struct nmouse_tuning_cfg {
    uint16_t magic;
    uint8_t version;
    int8_t rot_deg;        /* -30 .. +30 deg (default 0) */
    uint16_t speed_pct;    /* 50 .. 200 % (default 100) */
    uint8_t accel_en;      /* 0 or 1 (L1 velocity accel mode, default 0; mutually exclusive with inertia_lvl) */
    uint8_t accel_mid;     /* 1 .. 6 (default 2) */
    uint8_t accel_fast;    /* 1 .. 10 (default 4) */
    uint8_t rev_filter_ms; /* 0 .. 60 ms (default 40) */
    uint8_t drag_div;      /* 1 .. 8 -> 1/N drag scroll speed (default 4) */
    uint8_t inertia_lvl;   /* 0 = OFF, 1..3 = Win L1 Auto Free-Spin level (default 2) */
};

void nmouse_tuning_get(struct nmouse_tuning_cfg *out);
bool nmouse_tuning_set_param(const char *key, int32_t value);
void nmouse_tuning_reset(void);
