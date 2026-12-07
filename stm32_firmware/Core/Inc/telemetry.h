#ifndef TELEMETRY_H
#define TELEMETRY_H

#include "interfaces.h"

void Telemetry_Send(const EnvFrame_t *env,
                    const VibFeatures_t *vib,
                    int16_t dtemp_x10,
                    LabState_t state,
                    uint8_t confidence,
                    uint32_t flags);

void Telemetry_Text(const char *text);

#endif
