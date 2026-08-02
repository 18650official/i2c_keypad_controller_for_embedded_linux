#include "config_log.h"
#include "hw_input.h"
#include "sys_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>

#define PID_FILE "/var/run/gpio_keypad.pid"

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
    // 1. 初始化转为后台守护进程
    daemonize();

    // 2. 绑定安全退出信号 (让资源得以析构)
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    log_event("--- Virtual Keypad Daemon Started ---");

    // 3. 首次加载配置文件
    config_check_and_load();

    // 4. 系统 IO 层初始化 (向内核注册设备)
    if (sys_io_init() < 0) goto cleanup;

    // 5. 硬件层初始化
    if (hw_input_init() < 0) goto cleanup;

    int loop_counter = 0;
    
    // 消抖用的状态记录器
    uint16_t current_raw_state = 0;
    uint16_t last_raw_state = 0;
    uint16_t validated_state = 0;
    uint16_t last_validated_state = 0;

    // 6. 主循环：强实时、消抖与事件分发
    while (running) {
        // 每 50 次循环 (约 1 秒) 检查一次配置文件更新状态 (避免占用过多 IO)
        if (++loop_counter >= 50) {
            config_check_and_load();
            loop_counter = 0;
        }

        // 读取硬件原始状态
        if (hw_input_read(&current_raw_state) == 0) {
            
            // --- 简单的双次采样消抖 ---
            // 如果当前读取的值和上一次 (20ms前) 一样，说明状态稳定了
            if (current_raw_state == last_raw_state) {
                validated_state = current_raw_state;
            }
            last_raw_state = current_raw_state;

            // 比较消抖后的稳定状态是否发生变化
            if (validated_state != last_validated_state) {
                for (int i = 0; i < 16; i++) {
                    int was_pressed = (last_validated_state & (1 << i));
                    int is_pressed  = (validated_state & (1 << i));

                    if (was_pressed != is_pressed) {
                        // 逻辑：如果是系统退出键，且动作是"按下"
                        if (is_exit_key(i)) {
                            if (is_pressed) {
                                kill_blacklisted_processes();
                            }
                        } 
                        // 逻辑：常规按键映射
                        else {
                            int keycode = get_mapped_key(i);
                            if (keycode > 0) {
                                sys_io_emit_key(keycode, is_pressed ? 1 : 0);
                            }
                        }
                    }
                }
                last_validated_state = validated_state;
            }
        }

        // 休眠 20ms。这个时间是天然的轮询间隔，也正好配合双次采样的消抖
        usleep(20000); 
    }

cleanup:
    // 7. 退出析构阶段：安全清理所有描述符与资源，不残留
    hw_input_close();
    sys_io_close();
    unlink(PID_FILE);
    log_event("--- Daemon Exited Cleanly ---");

    return 0;
}

