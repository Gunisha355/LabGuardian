#ifndef CLASSIFIER_H
#define CLASSIFIER_H

#include "interfaces.h"

void Classifier_Reset(void);
LabState_t Classifier_Update(const VibFeatures_t *vib,
                             const EnvFrame_t *env,
                             int16_t dtemp_x10,
                             uint8_t reset_request);

#endif
