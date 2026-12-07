/*
 * ==========================================================================
 * LAB GUARDIAN - UART TELEMETRY FRAME
 * ==========================================================================
 * $LAB,seq,temp_x10,dtemp_x10,hum_x10,d135,d3,vib_rms_mg,vib_peak_hz,
 *      band1,band2,band3,door,radar,armed,state_id,conf_pct,flags*HH\r\n
 * HH = XOR of every character between '$' and '*' (NMEA-0183 style), 2 hex
 * digits. Sent on USART2 (PC) and USART1 (ESP-12E) every ~500 ms with a
 * 100 ms blocking timeout (~110 bytes = ~9.5 ms at 115200 baud).
 * ==========================================================================
 */
#include "main.h"
#include "telemetry.h"
#include <stdio.h>
#include <string.h>
extern UART_HandleTypeDef huart1;

extern UART_HandleTypeDef huart2;

static uint32_t seq = 0;

static uint8_t checksum_xor(const char *s)
{
    uint8_t c = 0;
    while (*s) c ^= (uint8_t)*s++;
    return c;
}

void Telemetry_Text(const char *text)
{
    HAL_UART_Transmit(&huart2, (uint8_t *)text, (uint16_t)strlen(text), 100);
}

void Telemetry_Send(const EnvFrame_t *env,
                    const VibFeatures_t *vib,
                    int16_t dtemp_x10,
                    LabState_t state,
                    uint8_t confidence,
                    uint32_t flags)
{
    char body[220];
    char frame[250];

    snprintf(body, sizeof(body),
             "LAB,%lu,%d,%d,%u,%d,%d,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%lu",
             (unsigned long)seq++,
             env->temp_x10,
             dtemp_x10,
             env->hum_x10,
             env->d135,
             env->d3,
             vib->vib_rms_mg,
             vib->vib_peak_hz,
             vib->band1,
             vib->band2,
             vib->band3,
             env->door_open,
             env->radar,
             env->armed,
             (unsigned)state,
             confidence,
             (unsigned long)flags);

    uint8_t crc = checksum_xor(body);

    snprintf(frame, sizeof(frame), "$%s*%02X\r\n", body, crc);
    uint16_t len = (uint16_t)strlen(frame);
      HAL_UART_Transmit(&huart2, (uint8_t *)frame, len, 100); // PC / PuTTY
      HAL_UART_Transmit(&huart1, (uint8_t *)frame, len, 100); // ESP-12E on PA9 (D8)

}
