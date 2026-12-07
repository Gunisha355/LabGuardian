/*
 * ==========================================================================
 * LAB GUARDIAN - AHT10 DRIVER (I2C 0x38)
 * ==========================================================================
 * Init: read status; if calibration bit (bit 3) is clear send 0xE1 0x08 0x00.
 * Measure: send 0xAC 0x33 0x00, wait >= 75 ms (task waits 80 ms with
 * vTaskDelay so the CPU is free), then read 6 bytes.
 * RH = raw20 / 2^20 x 100 %, T = raw20 / 2^20 x 200 - 50 degC.
 * Values are returned x10 as integers (e.g. 253 = 25.3 degC).
 * ==========================================================================
 */
#include "main.h"
#include "aht10.h"

extern I2C_HandleTypeDef hi2c1;

#define AHT10_ADDR (0x38U << 1)

static uint8_t read_status(uint8_t *status)
{
    return (HAL_I2C_Master_Receive(&hi2c1, AHT10_ADDR, status, 1, 50) == HAL_OK);
}

uint8_t AHT10_Init(void)
{
    uint8_t status = 0;

    HAL_Delay(50);

    if (!read_status(&status)) {
        return 0;
    }

    if ((status & (1U << 3)) == 0U) {
        uint8_t init_cmd[3] = {0xE1U, 0x08U, 0x00U};

        if (HAL_I2C_Master_Transmit(&hi2c1, AHT10_ADDR,
                                    init_cmd, sizeof(init_cmd), 50) != HAL_OK) {
            return 0;
        }

        HAL_Delay(20);
    }

    return 1;
}

uint8_t AHT10_Trigger(void)
{
    uint8_t cmd[3] = {0xACU, 0x33U, 0x00U};

    return (HAL_I2C_Master_Transmit(&hi2c1, AHT10_ADDR,
                                    cmd, sizeof(cmd), 50) == HAL_OK);
}

uint8_t AHT10_ReadResult(int16_t *temp_x10, uint16_t *hum_x10)
{
    uint8_t d[6];

    if (HAL_I2C_Master_Receive(&hi2c1, AHT10_ADDR, d, sizeof(d), 50) != HAL_OK) {
        return 0;
    }

    if (d[0] & 0x80U) {
        return 0; /* busy */
    }

    uint32_t raw_h = ((uint32_t)d[1] << 12)
                   | ((uint32_t)d[2] << 4)
                   | ((uint32_t)d[3] >> 4);

    uint32_t raw_t = (((uint32_t)d[3] & 0x0FU) << 16)
                   | ((uint32_t)d[4] << 8)
                   | ((uint32_t)d[5]);

    float rh = ((float)raw_h * 100.0f) / 1048576.0f;
    float tc = ((float)raw_t * 200.0f) / 1048576.0f - 50.0f;

    if (rh < 0.0f) rh = 0.0f;
    if (rh > 100.0f) rh = 100.0f;

    *hum_x10 = (uint16_t)(rh * 10.0f + 0.5f);
    *temp_x10 = (int16_t)(tc * 10.0f + (tc >= 0.0f ? 0.5f : -0.5f));

    return 1;
}
