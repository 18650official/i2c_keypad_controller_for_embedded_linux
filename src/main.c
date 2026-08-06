#include "config_log.h"
#include "hw_input.h"
#include "sys_io.h"
#include "bl_control.h"
#include "mpu6050.h"
#include "vol_control.h"
#include "osd.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>  // 用于获取系统精确 uptime
#include <sys/time.h>

static uint64_t now_ms(void) {
    struct timeval tv; gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

#define PID_FILE "/var/run/gpio_keypad.pid"
#define TARGET_STABLE_UPTIME 8  // 目标稳定时间

volatile sig_atomic_t running = 1;

void handle_signal(int sig) {
    log_event("INFO: Received signal %d, initiating shutdown...", sig);
    running = 0;
}

void daemonize() {
    pid_t pid = fork();
    if (pid < 0) exit(EXIT_FAILURE);
    if (pid > 0) exit(EXIT_SUCCESS);
    if (setsid() < 0) exit(EXIT_FAILURE);

    signal(SIGCHLD, SIG_IGN);
    signal(SIGHUP, SIG_IGN);

    pid = fork();
    if (pid < 0) exit(EXIT_FAILURE);
    if (pid > 0) exit(EXIT_SUCCESS);

    umask(0);
    chdir("/");

    FILE *fp = fopen(PID_FILE, "w");
    if (fp) {
        fprintf(fp, "%d\n", getpid());
        fclose(fp);
    }

    close(STDIN_FILENO);
    close(STDOUT_FILENO);
    close(STDERR_FILENO);
}

int main() {
    // 1. 转为后台守护进程
    daemonize();

    // 2. 绑定信号
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    log_event("--- Virtual Keypad Daemon Started ---");

    // 3. 加载配置
    config_check_and_load();

    // ==================== 步骤 4：偷天换日 ====================
    // 立即向系统注册虚拟键盘 (uinput)，保证 Linux 尽快识别输入设备
    while (sys_io_init() < 0 && running) {
        log_event("WARN: Waiting for /dev/uinput...");
        sleep(1);
    }
    log_event("SUCCESS: Virtual keyboard registered with OS immediately.");

    // ==================== 步骤 5：等待系统总线稳定 ====================
    struct sysinfo info;
    if (sysinfo(&info) == 0) {
        log_event("INFO: Current system uptime is %lds.", info.uptime);
        if (info.uptime < TARGET_STABLE_UPTIME) {
            long wait_sec = TARGET_STABLE_UPTIME - info.uptime;
            log_event("INFO: Holding I2C attach for %lds (waiting until uptime >= %ds)...", wait_sec, TARGET_STABLE_UPTIME);
            
            while (running) {
                sysinfo(&info);
                if (info.uptime >= TARGET_STABLE_UPTIME) break;
                sleep(1);
            }
        }
    }

    if (!running) goto cleanup;

    // ==================== 步骤 6：挂载 I2C 并探测 0x08 ====================
    log_event("INFO: Target uptime reached. Attempting I2C bus attachment...");
    while (hw_input_init() < 0 && running) {
        log_event("WARN: I2C 0x08 attachment failed. Retrying in 1s...");
        sleep(1);
    }
    // 启动 MPU6050 背景线程（独立于主循环，不阻塞）
    mpu_start();
    int loop_counter = 0;
    int i2c_error_count = 0;
    int first_10_samples_count = 0; // 打印前 10 次采样的计数器
    int saved_volume = -1;
    int saved_volume_applied = 0;
    uint64_t last_volume_scan_ms = 0;

    if (vol_load_persistent_percent(&saved_volume) == 0) {
        log_event("INFO: Loaded persistent initial volume %d", saved_volume);
    } else {
        saved_volume = -1;
    }

    if (saved_volume >= 0 && vol_card1_present()) {
        if (vol_set_percent(saved_volume) >= 0) {
            saved_volume_applied = 1;
            log_event("INFO: Applied persistent initial volume %d to card1", saved_volume);
        } else {
            log_event("WARN: Failed to apply persistent initial volume %d to card1", saved_volume);
        }
    }

    /* 屏幕状态缓存：-1 未初始化, 0 关闭, 1 打开 */
    int screen_on = -1;

    uint16_t current_raw_state = 0;
    uint16_t last_raw_state = 0;
    uint16_t validated_state = 0;
    uint16_t last_validated_state = 0;

    // 7. 主循环
    // 在进入主循环前，初始化一次屏幕状态，避免每次按键都用 system()
    {
        int q = bl_query_gpio();
        if (q == 0 || q == 1) {
            screen_on = q;
            log_event("INFO: Initial screen state read -> %d", screen_on);
        } else {
            screen_on = 1; // 保守假设屏幕开启，避免误抑制按键
            log_event("WARN: Failed to query initial screen state via sysfs, assuming ON.");
        }
    }

    while (running) {
        // 热重载配置检查
        if (++loop_counter >= 50) {
            config_check_and_load();
            loop_counter = 0;
        }

        // 读取硬件
        if (hw_input_read(&current_raw_state) == 0) {
            
            // --- 输出挂上 0x08 后的前 10 次扫描结果 ---
            if (first_10_samples_count < 10) {
                first_10_samples_count++;
                log_event("SAMPLE [#%02d/10]: Read raw data from 0x08 -> [0x%04X]", 
                          first_10_samples_count, current_raw_state);
            }

            if (i2c_error_count > 0) {
                log_event("INFO: I2C bus read recovered.");
                i2c_error_count = 0; 
            }

            // 双次采样消抖
            if (current_raw_state == last_raw_state) {
                validated_state = current_raw_state;
            }
            last_raw_state = current_raw_state;

            // 触发事件
            if (validated_state != last_validated_state) {
                for (int i = 0; i < 16; i++) {
                    int was_pressed = (last_validated_state & (1 << i));
                    int is_pressed  = (validated_state & (1 << i));

                    if (was_pressed != is_pressed) {
                        /* 如果屏幕当前被认为关闭，则任何按键的第一动作是点亮屏幕并吞掉本次事件 */
                        if (is_pressed && screen_on == 0) {
                            if (bl_set_gpio(1) == 0) {
                                log_event("ACTION: Screen lit by key press (bit %d)", i);
                                screen_on = 1;
                            } else {
                                log_event("WARN: Failed to set backlight GPIO to 1 on key press (bit %d)", i);
                            }
                            continue; /* 吞掉本次按键 */
                        }

                        if (is_exit_key(i)) {
                            if (is_pressed) {
                                int killed = kill_blacklisted_processes();
                                if (killed > 0) {
                                    /* 已经杀掉黑名单进程，退出功能已完成 */
                                    continue;
                                }

                                /* 非黑名单：查询并可能关闭屏幕（使用 system）*/
                                int q = bl_query_gpio();
                                if (q == 0 || q == 1) {
                                    screen_on = q;
                                    log_event("INFO: bl_query_gpio returned %d", q);
                                } else {
                                    log_event("WARN: bl_query_gpio failed during exit-key handling");
                                }

                                if (screen_on == 1) {
                                    if (bl_set_gpio(0) == 0) {
                                        log_event("ACTION: Screen turned OFF by exit-key");
                                        screen_on = 0;
                                    } else {
                                        log_event("ERROR: Failed to set backlight GPIO to 0 to turn off screen");
                                    }
                                }
                            }
                        } else if (i == 0 || i == 1) {
                            // Volume keys (I2C scan codes 0 and 1)
                            if (is_pressed) {
                                // Only act as volume keys when any whitelisted process is running
                                if (vol_whitelist_active()) {
                                    if (vol_card1_present()) {
                                        int delta = (i == 0) ? 5 : -5; // 0 -> +5, 1 -> -5
                                        int newv = vol_change_by(delta);
                                        if (newv >= 0) {
                                            osd_show_volume(newv, 2000);
                                            log_event("ACTION: Volume adjusted to %d%% by key %d", newv, i);
                                            if (vol_save_persistent_percent(newv) == 0) {
                                                saved_volume = newv;
                                                log_event("INFO: Persisted volume %d to file", newv);
                                            } else {
                                                log_event("WARN: Failed to persist volume %d", newv);
                                            }
                                            saved_volume_applied = 1;
                                        } else {
                                            osd_show_text("Vol adjust failed", 2000);
                                            log_event("ERROR: Volume adjust failed for key %d", i);
                                        }
                                    } else {
                                        osd_show_text("Can't found SPK", 2000);
                                        log_event("INFO: USB speaker not found; volume keys ignored");
                                    }
                                } else {
                                    // Not whitelisted: pass through as normal key
                                    int keycode = get_mapped_key(i);
                                    if (keycode > 0) sys_io_emit_key(keycode, 1);
                                }
                            } else {
                                // key release: if passed through earlier, emit release
                                if (!vol_whitelist_active()) {
                                    int keycode = get_mapped_key(i);
                                    if (keycode > 0) sys_io_emit_key(keycode, 0);
                                }
                            }
                        } else {
                            int keycode = get_mapped_key(i);
                            if (keycode > 0) {
                                sys_io_emit_key(keycode, is_pressed ? 1 : 0);
                            }
                        }
                    }
                }
                last_validated_state = validated_state;
            }
        } else {
            // I2C 读取失败处理
            i2c_error_count++;
            if (i2c_error_count == 25) { // 500ms 持续失败
                log_event("ERROR: I2C read lost. Re-opening I2C bus...");
                hw_input_close();
                while (hw_input_init() < 0 && running) {
                    sleep(1);
                }
                last_raw_state = 0;
                validated_state = 0;
                last_validated_state = 0;
                i2c_error_count = 0;
            }
        }

        uint64_t now = now_ms();
        if (saved_volume >= 0 && now - last_volume_scan_ms >= 1000) {
            last_volume_scan_ms = now;
            if (vol_card1_present()) {
                if (!saved_volume_applied) {
                    if (vol_set_percent(saved_volume) >= 0) {
                        saved_volume_applied = 1;
                        log_event("INFO: Applied persistent initial volume %d to card1", saved_volume);
                    } else {
                        log_event("WARN: Failed to apply persistent initial volume %d to card1", saved_volume);
                    }
                }
            } else {
                saved_volume_applied = 0;
            }
        }

        /* Periodic OSD tick to expire or refresh overlay. */
        osd_tick();

        usleep(20000); // 20ms
    }

cleanup:
    hw_input_close();
    // 停止 MPU 背景线程
    mpu_stop();
    sys_io_close();
    unlink(PID_FILE);
    log_event("--- Daemon Exited Cleanly ---");

    return 0;
}

