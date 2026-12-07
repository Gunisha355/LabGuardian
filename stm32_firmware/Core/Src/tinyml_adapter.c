/*
 * ==========================================================================
 * LAB GUARDIAN - TINYML ADAPTER (ring buffer of the last 10 frames)
 * ==========================================================================
 * Feature order MUST match FEATURES in train_labguardian_mlp.py:
 *   0 dtemp_x10  1 d135  2 d3  3 vib_rms_mg  4 vib_peak_hz
 *   5 band1      6 band2 7 band3  8 door  9 radar  10 armed
 * Absolute temperature and humidity are not used, so the model does not
 * depend on the room it was trained in.
 * ==========================================================================
 */
#include "tinyml_adapter.h"
#include <string.h>

#define WINDOW    10      /* frames per prediction (10 x 0.5 s = 5 s) */
#define FEATURES  11
#define STRIDE    5       /* predict every 5 frames (2.5 s)          */

static float   history[WINDOW][FEATURES];
static uint8_t next_slot = 0;     /* where the next frame will be written */
static uint8_t frames_stored = 0; /* grows to WINDOW, then stays there    */
static uint8_t since_last = 0;    /* frames since the last prediction     */

void LG_TinyML_Reset(void)
{
    memset(history, 0, sizeof(history));
    next_slot = 0;
    frames_stored = 0;
    since_last = 0;
}

int LG_TinyML_Update(const EnvFrame_t *e, const VibFeatures_t *v,
                     int16_t dtemp_x10, LG_TinyML_Result *result)
{
    if (e == 0 || v == 0 || result == 0) {
        return -1;
    }

    /* 1. Store this frame in the ring buffer. */
    float *s = history[next_slot];
    s[0]  = (float)dtemp_x10;
    s[1]  = (float)e->d135;
    s[2]  = (float)e->d3;
    s[3]  = (float)v->vib_rms_mg;
    s[4]  = (float)v->vib_peak_hz;
    s[5]  = (float)v->band1;
    s[6]  = (float)v->band2;
    s[7]  = (float)v->band3;
    s[8]  = (float)e->door_open;
    s[9]  = (float)e->radar;
    s[10] = (float)e->armed;

    next_slot = (uint8_t)((next_slot + 1U) % WINDOW);
    if (frames_stored < WINDOW) {
        frames_stored++;
    }

    /* 2. Wait until 10 frames exist, then predict every 5th frame. */
    if (frames_stored < WINDOW) {
        return 0;
    }
    since_last++;
    if (since_last < STRIDE) {
        return 0;
    }
    since_last = 0;

    /* 3. Copy oldest -> newest. After the write above, next_slot points to
     *    the oldest frame. */
    float ordered[WINDOW * FEATURES];
    for (uint8_t t = 0; t < WINDOW; t++) {
        uint8_t slot = (uint8_t)((next_slot + t) % WINDOW);
        memcpy(&ordered[t * FEATURES], history[slot], sizeof(history[slot]));
    }

    return (LG_TinyML_Predict(ordered, result) == 0) ? 1 : -1;
}
