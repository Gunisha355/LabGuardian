#ifndef IMU_H
#define IMU_H

#include <stdint.h>

uint8_t MPU6500_Init(void);
uint8_t MPU6500_ReadAccel(float *ax, float *ay, float *az);

#endif
