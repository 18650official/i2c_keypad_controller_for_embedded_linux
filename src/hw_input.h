#ifndef HW_INPUT_H
#define HW_INPUT_H

#include <stdint.h>

// 初始化硬件，成功返回 0，失败返回 -1
int hw_input_init(void);

// 读取 16 位状态。成功返回 0 且将状态填入 state，失败返回 -1
int hw_input_read(uint16_t *state);

// 关闭硬件资源
void hw_input_close(void);

#endif

