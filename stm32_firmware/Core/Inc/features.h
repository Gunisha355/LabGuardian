#ifndef FEATURES_H
#define FEATURES_H

#include "interfaces.h"

void Features_Init(void);
void Features_ComputeVibration(const float *ax, const float *ay, const float *az,
                               VibFeatures_t *out);

#endif
