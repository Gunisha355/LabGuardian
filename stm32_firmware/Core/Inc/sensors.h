#ifndef SENSORS_H
#define SENSORS_H

#include <stdint.h>
#include "interfaces.h"


/* ============================================================
 * Gas sensors
 * ============================================================ */
uint16_t Sensors_ReadMQ135(void);
uint16_t Sensors_ReadMQ3(void);


/* ============================================================
 * Digital sensors / inputs
 * ============================================================ */
uint8_t Sensors_DoorOpen(void);

/*
 * Raw radar GPIO value.
 * Mainly for debugging.
 */
uint8_t Sensors_RadarPresentRaw(void);

/*
 * Filtered radar value.
 * Use this in the application.
 */
uint8_t Sensors_RadarPresentFiltered(void);

uint8_t Sensors_Armed(void);
uint8_t Sensors_ResetButtonPressed(void);


/* ============================================================
 * Door timing
 * ============================================================ */
uint8_t Sensors_DoorOpenedRecently(uint32_t window_ms);


/* ============================================================
 * Fault handling
 * ============================================================ */
uint32_t Sensors_GetFaultFlags(void);
void Sensors_SetFault(uint32_t mask);
void Sensors_ClearFault(uint32_t mask);


#endif /* SENSORS_H */
