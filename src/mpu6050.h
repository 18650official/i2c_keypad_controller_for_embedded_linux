#ifndef MPU6050_H
#define MPU6050_H

// 启动 MPU6050 后台线程（非阻塞）
void mpu_start(void);

// 停止 MPU6050 后台线程并等待退出
void mpu_stop(void);

#endif
