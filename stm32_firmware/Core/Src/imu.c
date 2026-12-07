/*
 * ==========================================================================
 * LAB GUARDIAN - MPU6500 DRIVER (I2C 0x68)
 * ==========================================================================
 * Init: read WHO_AM_I (0x75) must be 0x70; PWR_MGMT_1 = 0 (wake, internal
 * osc); SMPLRT_DIV = 0 and CONFIG = 0 (1 kHz internal rate);
 * ACCEL_CONFIG = 0x08 (+/-4 g, 8192 LSB/g); ACCEL_CONFIG2 = 0 (wide-band DLPF).
 * Read: 6-byte burst from ACCEL_XOUT_H (0x3B), big-endian int16 -> g.
 * ==========================================================================
 */
#include "main.h"
#include "imu.h"

extern I2C_HandleTypeDef hi2c1;

#define MPU_ADDR            (0x68U << 1)
#define REG_SMPLRT_DIV      0x19U
#define REG_CONFIG          0x1AU
#define REG_ACCEL_CONFIG    0x1CU
#define REG_ACCEL_CONFIG2   0x1DU
#define REG_ACCEL_XOUT_H    0x3BU
#define REG_PWR_MGMT_1      0x6BU
#define REG_WHO_AM_I        0x75U

static HAL_StatusTypeDef write_reg(uint8_t reg, uint8_t val)
{
    return HAL_I2C_Mem_Write(&hi2c1, MPU_ADDR, reg, I2C_MEMADD_SIZE_8BIT,
                             &val, 1, 20);
}

uint8_t MPU6500_Init(void)
{
    uint8_t who = 0;

    if (HAL_I2C_Mem_Read(&hi2c1, MPU_ADDR, REG_WHO_AM_I, I2C_MEMADD_SIZE_8BIT,
                         &who, 1, 50) != HAL_OK) {
        return 0;
    }

    if (who != 0x70U) {
        return 0;
    }

    if (write_reg(REG_PWR_MGMT_1, 0x00U) != HAL_OK) return 0;
    HAL_Delay(50);

    /* 1 kHz sample rate path. */
    if (write_reg(REG_SMPLRT_DIV, 0x00U) != HAL_OK) return 0;

    /* Main digital low-pass settings. */
    if (write_reg(REG_CONFIG, 0x00U) != HAL_OK) return 0;

    /* ACCEL_FS_SEL = 01 => +/-4 g => 8192 counts/g. */
    if (write_reg(REG_ACCEL_CONFIG, (1U << 3)) != HAL_OK) return 0;

    /* A_DLPF_CFG = 0: high-bandwidth accelerometer path (~460 Hz class). */
    if (write_reg(REG_ACCEL_CONFIG2, 0x00U) != HAL_OK) return 0;

    return 1;
}

uint8_t MPU6500_ReadAccel(float *ax, float *ay, float *az)
{
    uint8_t d[6];

    if (HAL_I2C_Mem_Read(&hi2c1, MPU_ADDR, REG_ACCEL_XOUT_H,
                         I2C_MEMADD_SIZE_8BIT, d, sizeof(d), 5) != HAL_OK) {
        return 0;
    }

    int16_t x = (int16_t)((d[0] << 8) | d[1]);
    int16_t y = (int16_t)((d[2] << 8) | d[3]);
    int16_t z = (int16_t)((d[4] << 8) | d[5]);

    *ax = (float)x / 8192.0f;
    *ay = (float)y / 8192.0f;
    *az = (float)z / 8192.0f;

    return 1;
}
