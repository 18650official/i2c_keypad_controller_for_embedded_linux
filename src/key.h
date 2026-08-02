#ifndef KEY_H
#define KEY_H

#include <linux/input.h>

struct KeyDict {
    const char *name;
    int code;
};

// 按键映射字典
static const struct KeyDict key_dict[] = {
    // 控制键与特殊键
    {"TAB", KEY_TAB}, {"SPACE", KEY_SPACE}, {"ENTER", KEY_ENTER},
    {"ESC", KEY_ESC}, {"CTRL", KEY_LEFTCTRL}, {"ALT", KEY_LEFTALT},
    {"UP", KEY_UP}, {"DOWN", KEY_DOWN}, {"LEFT", KEY_LEFT}, {"RIGHT", KEY_RIGHT},

    // 数字键 (0-9)
    {"0", KEY_0}, {"1", KEY_1}, {"2", KEY_2}, {"3", KEY_3}, {"4", KEY_4},
    {"5", KEY_5}, {"6", KEY_6}, {"7", KEY_7}, {"8", KEY_8}, {"9", KEY_9},

    // 英文字母 (A-Z)
    {"A", KEY_A}, {"B", KEY_B}, {"C", KEY_C}, {"D", KEY_D}, {"E", KEY_E},
    {"F", KEY_F}, {"G", KEY_G}, {"H", KEY_H}, {"I", KEY_I}, {"J", KEY_J},
    {"K", KEY_K}, {"L", KEY_L}, {"M", KEY_M}, {"N", KEY_N}, {"O", KEY_O},
    {"P", KEY_P}, {"Q", KEY_Q}, {"R", KEY_R}, {"S", KEY_S}, {"T", KEY_T},
    {"U", KEY_U}, {"V", KEY_V}, {"W", KEY_W}, {"X", KEY_X}, {"Y", KEY_Y},
    {"Z", KEY_Z},

    // Function 键 (F1-F12)
    {"F1", KEY_F1}, {"F2", KEY_F2}, {"F3", KEY_F3}, {"F4", KEY_F4},
    {"F5", KEY_F5}, {"F6", KEY_F6}, {"F7", KEY_F7}, {"F8", KEY_F8},
    {"F9", KEY_F9}, {"F10", KEY_F10}, {"F11", KEY_F11}, {"F12", KEY_F12}
};

#define DICT_SIZE (sizeof(key_dict)/sizeof(key_dict[0]))

#endif // KEY_H

