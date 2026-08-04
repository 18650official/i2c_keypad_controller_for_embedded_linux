#include "sys_io.h"
#include "key.h"
#include "config_log.h"
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <linux/uinput.h>

static int uinput_fd = -1;

int sys_io_init(void) {
    uinput_fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (uinput_fd < 0) {
        log_event("ERROR: Failed to open /dev/uinput");
        return -1;
    }
    /* 防止子进程通过 fork/exec 继承此 fd 导致意外交互 */
    fcntl(uinput_fd, F_SETFD, FD_CLOEXEC);

    ioctl(uinput_fd, UI_SET_EVBIT, EV_KEY);
    ioctl(uinput_fd, UI_SET_EVBIT, EV_REP);
    ioctl(uinput_fd, UI_SET_EVBIT, EV_SYN);

    // 一次性注册 key_dict 中所有的按键，避免运行时频繁重启设备
    for (int i = 0; i < DICT_SIZE; i++) {
        ioctl(uinput_fd, UI_SET_KEYBIT, key_dict[i].code);
    }

    struct uinput_setup usetup;
    memset(&usetup, 0, sizeof(usetup));
    usetup.id.bustype = BUS_I2C;
    usetup.id.vendor  = 0x1234;
    usetup.id.product = 0x5678;
    strcpy(usetup.name, "RV1103_I2C_Gamepad");

    ioctl(uinput_fd, UI_DEV_SETUP, &usetup);
    if (ioctl(uinput_fd, UI_DEV_CREATE) < 0) {
        log_event("ERROR: Failed to create uinput device");
        close(uinput_fd);
        uinput_fd = -1;
        return -1;
    }

    log_event("SUCCESS: Virtual keyboard registered with OS.");
    return 0;
}

void sys_io_emit_key(int keycode, int value) {
    if (uinput_fd < 0 || keycode <= 0) return;

    struct input_event ie;
    
    // 发送按键事件
    memset(&ie, 0, sizeof(ie));
    ie.type = EV_KEY;
    ie.code = keycode;
    ie.value = value;
    write(uinput_fd, &ie, sizeof(ie));

    // 发送同步事件
    memset(&ie, 0, sizeof(ie));
    ie.type = EV_SYN;
    ie.code = SYN_REPORT;
    ie.value = 0;
    write(uinput_fd, &ie, sizeof(ie));
}

void sys_io_close(void) {
    if (uinput_fd >= 0) {
        ioctl(uinput_fd, UI_DEV_DESTROY);
        close(uinput_fd);
        uinput_fd = -1;
        log_event("INFO: Virtual keyboard destroyed.");
    }
}

