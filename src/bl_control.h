#ifndef BL_CONTROL_H
#define BL_CONTROL_H

/* 简单背光控制接口，直接操作 sysfs GPIO
 * bl_query_gpio(): 返回 0/1 表示当前 value，失败返回 -1
 * bl_set_gpio(v): 设置 value 为 0/1，成功返回 0，失败返回 -1
 */
int bl_query_gpio(void);
int bl_set_gpio(int v);

#endif
