/*
 * ==========================================================================
 * LAB GUARDIAN - TINYML ADAPTER
 * ==========================================================================
 * Keeps the last 10 frames in a ring buffer and runs the network every
 * 5th frame (every 2.5 s) once 10 frames have been collected.
 * ==========================================================================
 */
#ifndef LABGUARDIAN_TINYML_ADAPTER_H
#define LABGUARDIAN_TINYML_ADAPTER_H

#include "interfaces.h"
#include "tinyml.h"

/* Call once per 500 ms frame. Returns 1 when *result holds a new prediction,
 * 0 when no prediction was made this time, -1 on error. */
int LG_TinyML_Update(const EnvFrame_t *env, const VibFeatures_t *vib,
                     int16_t dtemp_x10, LG_TinyML_Result *result);

void LG_TinyML_Reset(void);

#endif
