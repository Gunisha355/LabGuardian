#ifndef AHT10_H
#define AHT10_H

#include <stdint.h>

uint8_t AHT10_Init(void);
uint8_t AHT10_Trigger(void);
uint8_t AHT10_ReadResult(int16_t *temp_x10, uint16_t *hum_x10);

#endif
