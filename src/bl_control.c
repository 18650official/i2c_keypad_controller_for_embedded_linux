#include "bl_control.h"
#include "config_log.h"
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>

#define BACKLIGHT_GPIO_PIN 52
#define GPIO_BASE_PATH "/sys/class/gpio"

static int ensure_exported(void) {
    char gpio_path[128];
    snprintf(gpio_path, sizeof(gpio_path), GPIO_BASE_PATH "/gpio%d", BACKLIGHT_GPIO_PIN);
    if (access(gpio_path, F_OK) == 0) return 0;

    int fd = open(GPIO_BASE_PATH "/export", O_WRONLY);
    if (fd < 0) {
        log_event("WARN: Cannot open gpio export: %s", strerror(errno));
        return -1;
    }
    char buf[16];
    int len = snprintf(buf, sizeof(buf), "%d", BACKLIGHT_GPIO_PIN);
    if (write(fd, buf, len) != len) {
        /* 有可能已经被导出，忽略错误 */
        log_event("INFO: write to export returned: %s", strerror(errno));
    }
    close(fd);
    usleep(100000); /* 等待 sysfs 创建 */
    return 0;
}

static int set_direction_out(void) {
    char path[256];
    snprintf(path, sizeof(path), GPIO_BASE_PATH "/gpio%d/direction", BACKLIGHT_GPIO_PIN);
    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        log_event("WARN: open direction failed: %s", strerror(errno));
        return -1;
    }
    if (write(fd, "out", 3) != 3) {
        log_event("WARN: write direction failed: %s", strerror(errno));
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

int bl_query_gpio(void) {
    char path[256];
    snprintf(path, sizeof(path), GPIO_BASE_PATH "/gpio%d/value", BACKLIGHT_GPIO_PIN);
    if (access(path, R_OK) != 0) {
        if (ensure_exported() != 0) return -1;
        if (set_direction_out() != 0) return -1;
    }

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        log_event("WARN: open value failed: %s", strerror(errno));
        return -1;
    }
    char buf[8] = {0};
    ssize_t r = read(fd, buf, sizeof(buf)-1);
    close(fd);
    if (r <= 0) return -1;
    for (int i = 0; buf[i]; i++) {
        if (buf[i] == '0') return 0;
        if (buf[i] == '1') return 1;
    }
    return -1;
}

int bl_set_gpio(int v) {
    if (v != 0 && v != 1) return -1;
    if (ensure_exported() != 0) return -1;
    if (set_direction_out() != 0) return -1;

    char path[256];
    snprintf(path, sizeof(path), GPIO_BASE_PATH "/gpio%d/value", BACKLIGHT_GPIO_PIN);
    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        log_event("ERROR: open value for write failed: %s", strerror(errno));
        return -1;
    }
    const char *buf = v ? "1" : "0";
    if (write(fd, buf, 1) != 1) {
        log_event("ERROR: write value failed: %s", strerror(errno));
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}
