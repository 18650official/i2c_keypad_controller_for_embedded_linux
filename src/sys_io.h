#ifndef SYS_IO_H
#define SYS_IO_H

// 注册 Linux 系统虚拟键盘，申请控制权
int sys_io_init(void);

// 发送按键事件 (value: 1 为按下, 0 为松开)
void sys_io_emit_key(int keycode, int value);

// 销毁并关闭虚拟键盘
void sys_io_close(void);

#endif

