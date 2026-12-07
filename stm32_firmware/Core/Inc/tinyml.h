/*
 * ==========================================================================
 * LAB GUARDIAN - TINYML (small neural network) INTERFACE
 * ==========================================================================
 * The network looks at the last 10 frames (5 s) of 11 features and gives a
 * probability for each of the 5 lab states. Class numbers are the same as
 * LabState_t (0 safe_idle ... 4 intrusion).
 *
 * The rule classifier still controls the LEDs, buzzer and relay. The network
 * only reports how much it agrees (conf_pct in the $LAB frame) and prints an
 * "ML,..." line on the PC UART.
 * ==========================================================================
 */
#ifndef LABGUARDIAN_TINYML_H
#define LABGUARDIAN_TINYML_H

#include <stdint.h>

#define LG_ML_NUM_CLASSES 5

typedef struct {
    uint8_t class_id;                  /* most likely state, 0..4            */
    uint8_t confidence_pct;            /* probability of that state, 0..100  */
    float   prob[LG_ML_NUM_CLASSES];   /* probability of every state         */
} LG_TinyML_Result;

/* raw_window: 10 frames x 11 features, oldest frame first, same units as the
 * $LAB frame. Returns 0 on success. */
int LG_TinyML_Predict(const float *raw_window, LG_TinyML_Result *result);

/* Runs the stored test windows and compares with the answers Python gave.
 * Returns the number of tests that passed; *total gets the number of tests. */
int LG_TinyML_SelfTest(int *total);

const char *LG_TinyML_ClassName(uint8_t class_id);

#endif
