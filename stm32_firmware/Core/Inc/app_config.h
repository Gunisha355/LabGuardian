#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* Sampling */
#define VIB_SAMPLE_HZ              1000U
#define VIB_WINDOW_SAMPLES         256U
#define ENV_PERIOD_MS              500U
#define INFERENCE_PERIOD_MS        500U

/* Starting thresholds ONLY. Tune using your own recorded data. */
#define GAS135_HIGH_DELTA          300
#define GAS3_HIGH_DELTA            300
#define DTEMP_X10_HIGH             30      /* +3.0 C over ~10 s */
#define VIB_RMS_HIGH_MG            250U

/* Require persistence for vibration anomaly: 6 x 500ms = 3 s */
#define VIB_ANOMALY_CONFIRM_CYCLES 6U

/* General state debounce: 3 x 500ms = 1.5 s */
#define STATE_CONFIRM_CYCLES       3U

/* IO polarity */
#define DOOR_OPEN_LEVEL            GPIO_PIN_SET
#define ARMED_ACTIVE_LEVEL         GPIO_PIN_RESET
#define RADAR_PRESENT_LEVEL        GPIO_PIN_SET

#define BUZZER_ACTIVE_HIGH         1
#define RELAY_ACTIVE_LOW           1
#define LED_ACTIVE_HIGH            1

#endif
