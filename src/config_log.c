#include "config_log.h"
#include "key.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <signal.h>

#define LOG_FILE "/tmp/keypad.log"
#define CONFIG_FILE "/etc/virtual_keypad.conf"

static int key_map[16] = {0};
static int exit_key_bit = -1;
static char blacklist[32][64];
static int blacklist_count = 0;
static char vol_whitelist[32][64];
static int vol_whitelist_count = 0;
static time_t last_mtime = 0;

void log_event(const char *format, ...) {
    FILE *f = fopen(LOG_FILE, "a");
    if (!f) return;

    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    fprintf(f, "[%02d:%02d:%02d] ", t->tm_hour, t->tm_min, t->tm_sec);
    
    va_list args;
    va_start(args, format);
    vfprintf(f, format, args);
    va_end(args);
    
    fprintf(f, "\n");
    fclose(f);
}

static void trim_newline(char *str) {
    int len = strlen(str);
    while(len > 0 && (str[len-1] == '\n' || str[len-1] == '\r' || str[len-1] == ' ')) {
        str[len-1] = '\0';
        len--;
    }
}

static int str_to_keycode(const char *name) {
    for (int i = 0; i < DICT_SIZE; i++) {
        if (strcasecmp(name, key_dict[i].name) == 0) return key_dict[i].code;
    }
    return 0; 
}

static void generate_default_config() {
    FILE *fp = fopen(CONFIG_FILE, "w");
    if (!fp) return;
    fprintf(fp, "# Auto-generated default configuration\n\n");
    fprintf(fp, "0=1\n1=2\n2=A\n3=D\n4=S\n5=W\n6=SPACE\n7=ENTER\n8=TAB\n\n");
    fprintf(fp, "EXIT_KEY=9\n\n");
    fprintf(fp, "BLACKLIST=nesemu\nBLACKLIST=meow_arm\nBLACKLIST=stella\n");
    fclose(fp);
    log_event("WARN: Config file not found, generated default.");
}

static void parse_config() {
    if (access(CONFIG_FILE, F_OK) != 0) {
        generate_default_config();
    }

    FILE *fp = fopen(CONFIG_FILE, "r");
    if (!fp) return;

    // Reset current config
    memset(key_map, 0, sizeof(key_map));
    exit_key_bit = -1;
    blacklist_count = 0;

    char line[128];
    while (fgets(line, sizeof(line), fp)) {
        trim_newline(line);
        if (line[0] == '#' || line[0] == '\0') continue;

        char key[64], val[64];
        if (sscanf(line, "%63[^=]=%63s", key, val) == 2) {
            if (strcmp(key, "EXIT_KEY") == 0) {
                exit_key_bit = atoi(val);
            } else if (strcmp(key, "BLACKLIST") == 0) {
                if (blacklist_count < 32) {
                    snprintf(blacklist[blacklist_count++], sizeof(blacklist[0]), "%s", val);
                }
            } else if (strcmp(key, "VOL_WHITELIST") == 0) {
                if (vol_whitelist_count < 32) {
                    snprintf(vol_whitelist[vol_whitelist_count++], sizeof(vol_whitelist[0]), "%s", val);
                }
            } else {
                int bit = atoi(key);
                if (bit >= 0 && bit < 16) {
                    key_map[bit] = str_to_keycode(val);
                }
            }
        }
    }
    fclose(fp);
    log_event("SUCCESS: Configuration loaded/reloaded into memory.");
}

int vol_whitelist_active(void) {
    DIR *dir;
    struct dirent *ent;
    if (vol_whitelist_count == 0) return 0; // empty means disabled
    if ((dir = opendir("/proc")) != NULL) {
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] >= '0' && ent->d_name[0] <= '9') {
                char path[512];
                snprintf(path, sizeof(path), "/proc/%s/comm", ent->d_name);
                FILE *f = fopen(path, "r");
                if (f) {
                    char comm[256];
                    if (fgets(comm, sizeof(comm), f) != NULL) {
                        trim_newline(comm);
                        for (int i = 0; i < vol_whitelist_count; i++) {
                            if (strcmp(comm, vol_whitelist[i]) == 0) {
                                fclose(f);
                                closedir(dir);
                                return 1;
                            }
                        }
                    }
                    fclose(f);
                }
            }
        }
        closedir(dir);
    }
    return 0;
}

void config_check_and_load(void) {
    struct stat st;
    // 使用 stat 获取文件时间戳，无视 Inode 变化
    if (stat(CONFIG_FILE, &st) == 0) {
        if (st.st_mtime != last_mtime) {
            parse_config();
            last_mtime = st.st_mtime;
        }
    } else if (last_mtime == 0) {
        // 如果连stat都失败，且是第一次运行，强制尝试加载一次
        parse_config();
        last_mtime = 1; 
    }
}

int get_mapped_key(int bit) {
    if (bit >= 0 && bit < 16) return key_map[bit];
    return 0;
}

int is_exit_key(int bit) {
    return bit == exit_key_bit;
}

int kill_blacklisted_processes(void) {
    int killed = 0;
    DIR *dir;
    struct dirent *ent;
    if ((dir = opendir("/proc")) != NULL) {
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] >= '0' && ent->d_name[0] <= '9') {
                char path[512];
                snprintf(path, sizeof(path), "/proc/%s/comm", ent->d_name);
                FILE *f = fopen(path, "r");
                if (f) {
                    char comm[256];
                    if (fgets(comm, sizeof(comm), f) != NULL) {
                        trim_newline(comm);
                        for (int i = 0; i < blacklist_count; i++) {
                            if (strcmp(comm, blacklist[i]) == 0) {
                                pid_t pid = atoi(ent->d_name);
                                if (pid <= 1 || pid == getpid()) {
                                    log_event("WARN: Skipping attempt to kill pid %d (protected)", pid);
                                    break;
                                }
                                if (kill(pid, SIGKILL) == 0) {
                                    killed++;
                                    log_event("ACTION: Killed blacklisted process %s (PID: %d)", comm, pid);
                                } else {
                                    log_event("WARN: Failed to kill blacklisted process %s (PID: %d)", comm, pid);
                                }
                                break;
                            }
                        }
                    }
                    fclose(f);
                }
            }
        }
        closedir(dir);
    }
    return killed;
}

