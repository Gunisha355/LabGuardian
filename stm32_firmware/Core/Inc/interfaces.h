#ifndef INTERFACES_H
#define INTERFACES_H

#include <stdint.h>

typedef struct {
    uint16_t vib_rms_mg;
    uint16_t vib_peak_hz;
    uint16_t band1;
    uint16_t band2;
    uint16_t band3;
} VibFeatures_t;

typedef struct {
    int16_t temp_x10;
    uint16_t hum_x10;
    int16_t d135;
    int16_t d3;
    uint8_t door_open;
    uint8_t radar;
    uint8_t armed;
    uint8_t gas_baseline_ready;
} EnvFrame_t;

typedef enum {
    SAFE_IDLE = 0,
    NORMAL_OCCUPIED_WORK = 1,
    EQUIPMENT_VIBRATION_ANOMALY = 2,
    CHEMICAL_THERMAL_HAZARD = 3,
    AFTER_HOURS_INTRUSION = 4
} LabState_t;

#endif
