#ifndef CONFIG_LOG_H
#define CONFIG_LOG_H

// 日志记录接口 (可变参数)
void log_event(const char *format, ...);

// 每 50 个循环调用一次此函数，内部自动通过 stat 检查文件是否被修改并热重载
void config_check_and_load(void);

// 获取某个 bit 对应的系统 keycode (返回 0 表示未映射)
int get_mapped_key(int bit);

// 判断某个 bit 是否为退出键
int is_exit_key(int bit);

// 杀掉黑名单进程
void kill_blacklisted_processes(void);

#endif

