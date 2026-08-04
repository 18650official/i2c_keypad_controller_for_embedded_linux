#include "hw_input.h"
#include "config_log.h"
#include <fcntl.h>
#include <unistd.h>
#include <linux/i2c-dev.h>
#include <sys/ioctl.h>

#define I2C_DEV "/dev/i2c-3"
#define I2C_ADDR 0x08

static int i2c_fd = -1;

int hw_input_init(void) {
    i2c_fd = open(I2C_DEV, O_RDWR);
    if (i2c_fd < 0) {
        log_event("ERROR: Failed to open I2C bus device %s", I2C_DEV);
        return -1;
    }

    /* 避免子进程继承 i2c fd */
    fcntl(i2c_fd, F_SETFD, FD_CLOEXEC);

    if (ioctl(i2c_fd, I2C_SLAVE, I2C_ADDR) < 0) {
        log_event("ERROR: Failed to acquire bus access for slave address 0x%02X", I2C_ADDR);
        close(i2c_fd);
        i2c_fd = -1;
        return -1;
    }

    // --- 探针测试：尝试探测 0x08 设备是否有 ACK 响应 ---
    uint8_t test_buf[2];
    if (read(i2c_fd, test_buf, 2) == 2) {
        uint16_t initial_val = test_buf[0] | (test_buf[1] << 8);
        log_event("SUCCESS: I2C slave 0x%02X ACK received! Probe successful (Initial Raw: 0x%04X).", I2C_ADDR, initial_val);
        return 0;
    } else {
        log_event("ERROR: I2C device /dev/i2c-3 opened, but slave 0x%02X NOT responding (No ACK).", I2C_ADDR);
        close(i2c_fd);
        i2c_fd = -1;
        return -1;
    }
}

int hw_input_read(uint16_t *state) {
    if (i2c_fd < 0) return -1;

    uint8_t buf[2];
    if (read(i2c_fd, buf, 2) == 2) {
        *state = buf[0] | (buf[1] << 8);
        return 0;
    }
    return -1;
}

void hw_input_close(void) {
    if (i2c_fd >= 0) {
        close(i2c_fd);
        i2c_fd = -1;
        log_event("INFO: I2C hardware bus handle closed.");
    }
}

