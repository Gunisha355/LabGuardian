/*
 * ==========================================================================
 * LAB GUARDIAN - 5-STATE RULE CLASSIFIER
 * ==========================================================================
 * Priority order (first match wins):
 *  1. CHEMICAL_THERMAL_HAZARD (3): gas delta > GAS*_HIGH_DELTA or
 *     10 s temperature rise > DTEMP_X10_HIGH
 *  2. AFTER_HOURS_INTRUSION (4): ARMED and (door open or radar presence)
 *  3. EQUIPMENT_VIBRATION_ANOMALY (2): RMS > VIB_RMS_HIGH_MG for 6 cycles (3 s)
 *  4. NORMAL_OCCUPIED_WORK (1): disarmed and (radar or door open)
 *  5. SAFE_IDLE (0): default
 * A new state must repeat for STATE_CONFIRM_CYCLES (3 x 500 ms = 1.5 s).
 * States 3 and 4 latch until the B1 user button is pressed.
 * ==========================================================================
 */
#include "classifier.h"
#include "app_config.h"

static LabState_t stable_state = SAFE_IDLE;
static LabState_t candidate_state = SAFE_IDLE;
static uint8_t candidate_count = 0;
static uint8_t vib_count = 0;
static uint8_t alarm_latched = 0;

void Classifier_Reset(void)
{
    stable_state = SAFE_IDLE;
    candidate_state = SAFE_IDLE;
    candidate_count = 0;
    vib_count = 0;
    alarm_latched = 0;
}

static LabState_t raw_rule(const VibFeatures_t *vib,
                           const EnvFrame_t *env,
                           int16_t dtemp_x10)
{
    if (env->gas_baseline_ready &&
        (env->d135 > GAS135_HIGH_DELTA || env->d3 > GAS3_HIGH_DELTA)) {
        return CHEMICAL_THERMAL_HAZARD;
    }

    if (dtemp_x10 > DTEMP_X10_HIGH) {
        return CHEMICAL_THERMAL_HAZARD;
    }

    if (env->armed && (env->door_open || env->radar)) {
        return AFTER_HOURS_INTRUSION;
    }

    if (vib->vib_rms_mg > VIB_RMS_HIGH_MG) {
        if (vib_count < 255U) vib_count++;
    } else {
        vib_count = 0;
    }

    if (vib_count >= VIB_ANOMALY_CONFIRM_CYCLES) {
        return EQUIPMENT_VIBRATION_ANOMALY;
    }

    if (!env->armed &&
        (env->radar || env->door_open)) {
        return NORMAL_OCCUPIED_WORK;
    }

    return SAFE_IDLE;
}

LabState_t Classifier_Update(const VibFeatures_t *vib,
                             const EnvFrame_t *env,
                             int16_t dtemp_x10,
                             uint8_t reset_request)
{
    if (reset_request) {
        alarm_latched = 0;
    }

    LabState_t raw = raw_rule(vib, env, dtemp_x10);

    if (raw == CHEMICAL_THERMAL_HAZARD || raw == AFTER_HOURS_INTRUSION) {
        if (raw == candidate_state) {
            if (candidate_count < 255U) candidate_count++;
        } else {
            candidate_state = raw;
            candidate_count = 1;
        }

        if (candidate_count >= STATE_CONFIRM_CYCLES) {
            stable_state = raw;
            alarm_latched = 1;
        }
    } else {
        if (alarm_latched) {
            return stable_state;
        }

        if (raw == candidate_state) {
            if (candidate_count < 255U) candidate_count++;
        } else {
            candidate_state = raw;
            candidate_count = 1;
        }

        if (candidate_count >= STATE_CONFIRM_CYCLES) {
            stable_state = raw;
        }
    }

    return stable_state;
}
