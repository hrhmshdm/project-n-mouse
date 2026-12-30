/*
 * Copyright (c) 2026 hrhmshdm
 * SPDX-License-Identifier: MIT
 *
 * Lightweight USB CDC-ACM text/JSON command interface for N-Mouse Web Configurator.
 * Uses the board's existing console CDC-ACM UART (separate from ZMK Studio RPC UART).
 *
 * Commands (newline-terminated):
 *   PING               -> PONG nmouse-v1
 *   GET                -> OK {"rot":0,"speed":100,"accel":0,"mid":2,"fast":4,"rev":40,"drag":4,"inertia":2}
 *   SET <key> <val>    -> OK {...}   (keys: rot, speed, accel, mid, fast, rev, drag, inertia)
 *   RESET              -> OK {...}
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "nmouse_tuning.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if DT_HAS_CHOSEN(zephyr_console)

#define RX_LINE_MAX 96

static const struct device *const cfg_uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));

static char rx_isr_buf[RX_LINE_MAX];
static size_t rx_isr_len = 0;

static char cmd_buf[RX_LINE_MAX];
static bool cmd_pending = false;

static void uart_send_str(const char *s) {
    if (!device_is_ready(cfg_uart)) {
        return;
    }
    while (*s != '\0') {
        uart_poll_out(cfg_uart, (unsigned char)(*s));
        s++;
    }
}

static void send_current_cfg_ok(void) {
    struct nmouse_tuning_cfg cfg;
    nmouse_tuning_get(&cfg);

    char out[160];
    snprintf(out, sizeof(out),
             "OK {\"rot\":%d,\"speed\":%u,\"accel\":%u,\"mid\":%u,\"fast\":%u,\"rev\":%u,\"drag\":%u,\"inertia\":%u}\n",
             (int)cfg.rot_deg, (unsigned int)cfg.speed_pct, (unsigned int)cfg.accel_en,
             (unsigned int)cfg.accel_mid, (unsigned int)cfg.accel_fast,
             (unsigned int)cfg.rev_filter_ms, (unsigned int)cfg.drag_div,
             (unsigned int)cfg.inertia_lvl);
    uart_send_str(out);
}

static void process_command_line(char *line) {
    while (*line == ' ' || *line == '\t') {
        line++;
    }
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t' ||
                       line[len - 1] == '\r' || line[len - 1] == '\n')) {
        line[--len] = '\0';
    }
    if (len == 0) {
        return;
    }

    if (strcmp(line, "PING") == 0) {
        uart_send_str("PONG nmouse-v1\n");
        return;
    }

    if (strcmp(line, "GET") == 0) {
        send_current_cfg_ok();
        return;
    }

    if (strcmp(line, "RESET") == 0) {
        nmouse_tuning_reset();
        send_current_cfg_ok();
        return;
    }

    if (strncmp(line, "SET ", 4) == 0) {
        char *p = line + 4;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        char *key = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p == '\0') {
            uart_send_str("ERR missing_value\n");
            return;
        }
        *p++ = '\0';
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            uart_send_str("ERR missing_value\n");
            return;
        }

        char *endptr = NULL;
        long val = strtol(p, &endptr, 10);
        if (endptr == p) {
            uart_send_str("ERR invalid_number\n");
            return;
        }

        if (!nmouse_tuning_set_param(key, (int32_t)val)) {
            uart_send_str("ERR unknown_key\n");
            return;
        }

        send_current_cfg_ok();
        return;
    }

    uart_send_str("ERR unknown_cmd\n");
}

static void cmd_work_cb(struct k_work *work) {
    ARG_UNUSED(work);

    char local[RX_LINE_MAX];
    unsigned int key = irq_lock();
    if (!cmd_pending) {
        irq_unlock(key);
        return;
    }
    strncpy(local, cmd_buf, sizeof(local));
    local[sizeof(local) - 1] = '\0';
    cmd_pending = false;
    irq_unlock(key);

    process_command_line(local);
}

static K_WORK_DEFINE(cmd_work, cmd_work_cb);

static void uart_isr_cb(const struct device *dev, void *user_data) {
    ARG_UNUSED(user_data);

    if (!uart_irq_update(dev)) {
        return;
    }

    while (uart_irq_rx_ready(dev)) {
        uint8_t chunk[16];
        int n = uart_fifo_read(dev, chunk, sizeof(chunk));
        if (n <= 0) {
            break;
        }

        for (int i = 0; i < n; i++) {
            char c = (char)chunk[i];
            if (c == '\n' || c == '\r') {
                if (rx_isr_len > 0) {
                    rx_isr_buf[rx_isr_len] = '\0';
                    if (!cmd_pending) {
                        memcpy(cmd_buf, rx_isr_buf, rx_isr_len + 1);
                        cmd_pending = true;
                        k_work_submit(&cmd_work);
                    }
                    rx_isr_len = 0;
                }
            } else if (rx_isr_len + 1 < RX_LINE_MAX) {
                rx_isr_buf[rx_isr_len++] = c;
            } else {
                rx_isr_len = 0;
            }
        }
    }
}

static int nmouse_web_serial_init(void) {
    if (!device_is_ready(cfg_uart)) {
        LOG_WRN("Config UART not ready");
        return -ENODEV;
    }

    int rc = uart_irq_callback_user_data_set(cfg_uart, uart_isr_cb, NULL);
    if (rc < 0) {
        LOG_ERR("Failed to set config UART ISR (%d)", rc);
        return rc;
    }

    uart_irq_rx_enable(cfg_uart);
    return 0;
}

SYS_INIT(nmouse_web_serial_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

#endif /* DT_HAS_CHOSEN(zephyr_console) */
