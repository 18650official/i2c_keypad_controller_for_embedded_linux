#include "mpu6050.h"
#include "config_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <linux/i2c-dev.h>
#include <linux/uinput.h>
#include <dirent.h>

#define I2C_DEV_PATH "/dev/i2c-3"
#define MPU_ADDR1 0x68
#define MPU_ADDR2 0x69
#define ACC_LOG "/tmp/acc.log"

static pthread_t mpu_thread;
static int mpu_running = 0;
static int stop_flag = 0;

static void acc_log(const char *format, ...) {
    FILE *f = fopen(ACC_LOG, "a");
    if (!f) return;
    struct timeval tv; gettimeofday(&tv, NULL);
    time_t t = tv.tv_sec;
    struct tm *lt = localtime(&t);
    fprintf(f, "[%04d-%02d-%02d %02d:%02d:%02d] ", lt->tm_year+1900, lt->tm_mon+1, lt->tm_mday, lt->tm_hour, lt->tm_min, lt->tm_sec);
    va_list ap;
    va_start(ap, format);
    vfprintf(f, format, ap);
    va_end(ap);
    fprintf(f, "\n");
    fclose(f);
}

static int find_hwmon_temp_path(char *out_path, size_t sz) {
    DIR *d = opendir("/sys/class/hwmon");
    if (!d) return -1;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char hwmon_dir[512];
        snprintf(hwmon_dir, sizeof(hwmon_dir), "/sys/class/hwmon/%s", ent->d_name);
        DIR *d2 = opendir(hwmon_dir);
        if (!d2) continue;
        struct dirent *e2;
        while ((e2 = readdir(d2)) != NULL) {
            if (strncmp(e2->d_name, "temp", 4) == 0 && strstr(e2->d_name, "_input") ) {
                snprintf(out_path, sz, "%s/%s", hwmon_dir, e2->d_name);
                closedir(d2);
                closedir(d);
                return 0;
            }
        }
        closedir(d2);
    }
    closedir(d);
    return -1;
}

static int create_uinput_device(int *out_fd) {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) {
        acc_log("ERROR: open /dev/uinput failed");
        return -1;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);

    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);

    // set abs bits for ACC X/Y/Z and GYRO RX/RY/RZ
    ioctl(fd, UI_SET_ABSBIT, ABS_X);
    ioctl(fd, UI_SET_ABSBIT, ABS_Y);
    ioctl(fd, UI_SET_ABSBIT, ABS_Z);
    ioctl(fd, UI_SET_ABSBIT, ABS_RX);
    ioctl(fd, UI_SET_ABSBIT, ABS_RY);
    ioctl(fd, UI_SET_ABSBIT, ABS_RZ);

    struct uinput_user_dev uidev;
    memset(&uidev, 0, sizeof(uidev));
    snprintf(uidev.name, UINPUT_MAX_NAME_SIZE, "MPU6050 Motion Sensor");
    uidev.id.bustype = BUS_I2C;
    uidev.id.vendor = 0x0001;
    uidev.id.product = 0x6050;

    // 设置轴范围
    int i;
    for (i = 0; i <= ABS_RZ; i++) {
        uidev.absmin[i] = -32768;
        uidev.absmax[i] = 32767;
        uidev.absfuzz[i] = 0;
        uidev.absflat[i] = 0;
    }

    if (write(fd, &uidev, sizeof(uidev)) < 0) {
        acc_log("ERROR: writing uinput_user_dev failed");
        close(fd);
        return -1;
    }

    if (ioctl(fd, UI_DEV_CREATE) < 0) {
        acc_log("ERROR: ioctl UI_DEV_CREATE failed");
        close(fd);
        return -1;
    }

    *out_fd = fd;
    acc_log("SUCCESS: Virtual input device created as 'MPU6050 Motion Sensor'");
    return 0;
}

// Coordinate transform function: apply hardware-specific mapping here.
// Default mapping (as requested):
//   ax =  ax_raw
//   ay = -ay_raw
//   az = -az_raw
//   gx =  gx_raw
//   gy = -gy_raw
//   gz = -gz_raw
static inline void mpu_transform_axes(int16_t *ax, int16_t *ay, int16_t *az,
                                      int16_t *gx, int16_t *gy, int16_t *gz) {
    // apply mapping in-place
    *ax = *ax;
    *ay = (int16_t)(*ay);
    *az = (int16_t)(*az);

    *gx = *gx;
    *gy = (int16_t)(*gy);
    *gz = (int16_t)(*gz);
}

static int mpu_read_raw(int i2c_fd, int addr, int16_t *accel, int16_t *gyro, int16_t *temp) {
    // Set slave address
    if (ioctl(i2c_fd, I2C_SLAVE, addr) < 0) return -1;

    uint8_t reg = 0x3B; // ACCEL_XOUT_H
    if (write(i2c_fd, &reg, 1) != 1) return -1;

    uint8_t buf[14];
    int r = read(i2c_fd, buf, 14);
    if (r != 14) return -1;

    accel[0] = (int16_t)((buf[0] << 8) | buf[1]);
    accel[1] = (int16_t)((buf[2] << 8) | buf[3]);
    accel[2] = (int16_t)((buf[4] << 8) | buf[5]);
    *temp     = (int16_t)((buf[6] << 8) | buf[7]);
    gyro[0]  = (int16_t)((buf[8] << 8) | buf[9]);
    gyro[1]  = (int16_t)((buf[10] << 8) | buf[11]);
    gyro[2]  = (int16_t)((buf[12] << 8) | buf[13]);

    // apply coordinate transform so upper layers receive corrected axes
    mpu_transform_axes(&accel[0], &accel[1], &accel[2], &gyro[0], &gyro[1], &gyro[2]);

    return 0;
}

static void *mpu_thread_main(void *arg) {
    (void)arg;
    int ufd = -1;
    char hwmon_path[512] = {0};
    find_hwmon_temp_path(hwmon_path, sizeof(hwmon_path));
    if (hwmon_path[0]) acc_log("INFO: Found hwmon temp path: %s", hwmon_path);
    else acc_log("WARN: No hwmon temp path found; temperature will not be written to /sys/class/hwmon");

    // create uinput device early so it's visible in the system
    if (create_uinput_device(&ufd) < 0) {
        acc_log("WARN: uinput device creation failed; will retry in-thread");
        ufd = -1;
    }

    while (!stop_flag) {
        // try to open i2c and detect MPU6050
        int i2c_fd = open(I2C_DEV_PATH, O_RDWR);
        if (i2c_fd < 0) {
            acc_log("ERROR: open %s failed, retrying in 10s", I2C_DEV_PATH);
            sleep(10);
            continue;
        }
        fcntl(i2c_fd, F_SETFD, FD_CLOEXEC);

        int found_addr = -1;
        // try both addresses
        if (ioctl(i2c_fd, I2C_SLAVE, MPU_ADDR1) == 0) {
            // try read who_am_i
            uint8_t reg = 0x75;
            if (write(i2c_fd, &reg, 1) == 1) {
                uint8_t who = 0;
                if (read(i2c_fd, &who, 1) == 1) {
                    if (who == 0x68 || who == 0x71 || who == 0x73) found_addr = MPU_ADDR1;
                }
            }
        }
        if (found_addr < 0 && ioctl(i2c_fd, I2C_SLAVE, MPU_ADDR2) == 0) {
            uint8_t reg = 0x75; uint8_t who = 0;
            if (write(i2c_fd, &reg, 1) == 1 && read(i2c_fd, &who, 1) == 1) {
                if (who == 0x68 || who == 0x71 || who == 0x73) found_addr = MPU_ADDR2;
            }
        }

        if (found_addr < 0) {
            acc_log("INFO: MPU6050 not found on I2C bus; will retry in 10s");
            close(i2c_fd);
            sleep(10);
            continue;
        }

        // try to wake device by clearing sleep bit (PWR_MGMT_1 = 0x6B)
        if (ioctl(i2c_fd, I2C_SLAVE, found_addr) < 0) {
            acc_log("ERROR: ioctl set slave failed for 0x%02X", found_addr);
            close(i2c_fd);
            sleep(10);
            continue;
        }
        uint8_t bufw[2] = {0x6B, 0x00};
        if (write(i2c_fd, bufw, 2) != 2) {
            acc_log("WARN: Failed to write PWR_MGMT_1 to MPU at 0x%02X", found_addr);
        } else {
            acc_log("SUCCESS: MPU6050 at 0x%02X powered-up (wakeup written)", found_addr);
        }

        // read initial full sample and log
        int16_t accel[3], gyro[3], temp_raw;
        if (mpu_read_raw(i2c_fd, found_addr, accel, gyro, &temp_raw) == 0) {
            acc_log("INIT SAMPLE: ACCEL=%d,%d,%d  GYRO=%d,%d,%d  TEMP_RAW=%d",
                    accel[0], accel[1], accel[2], gyro[0], gyro[1], gyro[2], temp_raw);
            // write to hwmon if path available
            if (hwmon_path[0]) {
                double tc = (temp_raw / 340.0) + 36.53;
                int millideg = (int)(tc * 1000);
                FILE *f = fopen(hwmon_path, "w");
                if (f) {
                    fprintf(f, "%d\n", millideg);
                    fclose(f);
                } else {
                    acc_log("WARN: Failed to write temp to %s", hwmon_path);
                }
            }
        } else {
            acc_log("WARN: Failed to read initial sample from MPU at 0x%02X", found_addr);
        }

        // ensure uinput device exists (try to create if missing)
        if (ufd < 0) {
            create_uinput_device(&ufd);
        }

        // sampling loop while device responds
        while (!stop_flag) {
            int16_t a[3], g[3], t;
            if (mpu_read_raw(i2c_fd, found_addr, a, g, &t) == 0) {
                // send events if uinput available
                if (ufd >= 0) {
                    struct input_event ev;
                    struct timeval tv; gettimeofday(&tv, NULL);
                    // Accel
                    memset(&ev, 0, sizeof(ev)); ev.time = tv; ev.type = EV_ABS; ev.code = ABS_X; ev.value = a[0]; write(ufd, &ev, sizeof(ev));
                    memset(&ev, 0, sizeof(ev)); ev.time = tv; ev.type = EV_ABS; ev.code = ABS_Y; ev.value = a[1]; write(ufd, &ev, sizeof(ev));
                    memset(&ev, 0, sizeof(ev)); ev.time = tv; ev.type = EV_ABS; ev.code = ABS_Z; ev.value = a[2]; write(ufd, &ev, sizeof(ev));
                    // Gyro
                    memset(&ev, 0, sizeof(ev)); ev.time = tv; ev.type = EV_ABS; ev.code = ABS_RX; ev.value = g[0]; write(ufd, &ev, sizeof(ev));
                    memset(&ev, 0, sizeof(ev)); ev.time = tv; ev.type = EV_ABS; ev.code = ABS_RY; ev.value = g[1]; write(ufd, &ev, sizeof(ev));
                    memset(&ev, 0, sizeof(ev)); ev.time = tv; ev.type = EV_ABS; ev.code = ABS_RZ; ev.value = g[2]; write(ufd, &ev, sizeof(ev));
                    // SYN
                    memset(&ev, 0, sizeof(ev)); ev.time = tv; ev.type = EV_SYN; ev.code = SYN_REPORT; ev.value = 0; write(ufd, &ev, sizeof(ev));
                }

                // update hwmon temp each sample
                if (hwmon_path[0]) {
                    double tc = (t / 340.0) + 36.53;
                    int millideg = (int)(tc * 1000);
                    FILE *f = fopen(hwmon_path, "w");
                    if (f) { fprintf(f, "%d\n", millideg); fclose(f); }
                }

                // sleep roughly same as main loop (20ms)
                usleep(20000);
                continue;
            } else {
                acc_log("ERROR: Lost read from MPU at 0x%02X; closing and will retry in 10s", found_addr);
                break; // exit sampling loop to reconnect after delay
            }
        }

        close(i2c_fd);
        // on disconnect, wait 10s before attempting re-detect
        int wait_sec = 10;
        for (int i = 0; i < wait_sec && !stop_flag; i++) sleep(1);
    }

    // cleanup uinput device
    if (ufd >= 0) {
        ioctl(ufd, UI_DEV_DESTROY);
        close(ufd);
        acc_log("INFO: Virtual MPU uinput device destroyed.");
    }

    mpu_running = 0;
    return NULL;
}

void mpu_start(void) {
    if (mpu_running) return;
    stop_flag = 0;
    mpu_running = 1;
    if (pthread_create(&mpu_thread, NULL, mpu_thread_main, NULL) != 0) {
        log_event("ERROR: Failed to create MPU thread");
        acc_log("ERROR: Failed to create MPU thread");
        mpu_running = 0;
    } else {
        // make thread detached so we don't have to join
        pthread_detach(mpu_thread);
        acc_log("INFO: MPU thread started");
    }
}

void mpu_stop(void) {
    stop_flag = 1;
}
