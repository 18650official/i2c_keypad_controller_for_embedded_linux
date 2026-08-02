# I2C Keypad for Embedded Linux

## Intro / 介绍
This program is a library for archiving. It is a Linux program running in the background that reads 2 bytes from the 0x08 address of the I2C interface and converts them into a scan code for standard Linux keyboard input. It is suitable for embedded Linux devices that support I2C input and can be used for the development of open-source handheld consoles and micro industrial control devices.

此程序是一个作为归档的程序库，这是一个运行在后台的Linux程序，从I2C接口的0x08地址读取2个字节，并转换为Linux标准键盘输入的扫描码。适用于支持I2C输入的嵌入式Linux设备，可以用作开源掌机、微型工控设备的开发。

## Usage / 使用方法
Set this program as the auto-start item at startup. Refer to 'S80virtual_keypad.sh'
The log file will be written to `/tmp/keypad.log`

将此程序设置为开机自启动项，参考`S80virtual_keypad.sh`.
日志文件将会保存到：`tmp/keypad.log`
