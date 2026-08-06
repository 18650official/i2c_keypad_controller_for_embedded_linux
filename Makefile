CC = arm-rockchip830-linux-uclibcgnueabihf-gcc
CFLAGS = -O2 -Wall -Isrc
LDLIBS = -lpthread

TARGET = build/virtual_keypad
SRC = src/main.c src/hw_input.c src/sys_io.c src/config_log.c src/bl_control.c src/vol_control.c src/osd.c src/mpu6050.c
HDR = src/key.h src/hw_input.h src/sys_io.h src/config_log.h src/bl_control.h src/vol_control.h src/osd.h src/mpu6050.h
OBJS = $(patsubst src/%.c, build/%.o, $(SRC))

all: $(TARGET)

# 链接生成最终可执行文件
$(TARGET): $(OBJS) | build
	$(CC) $(CFLAGS) $^ -o $@

# 编译各个 .c 文件到 build 目录
build/%.o: src/%.c $(HDR) | build
	$(CC) $(CFLAGS) -c $< -o $@

build:
	mkdir -p build

clean:
	rm -rf build

.PHONY: all clean

