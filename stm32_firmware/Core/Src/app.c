/*
 * ==========================================================================
 * LAB GUARDIAN - APPLICATION / FREERTOS TASKS
 * ==========================================================================
 * App_Hardware_Init(): safe output state, FFT tables, sensor probing
 *                      (called in main() after MX_* init, before kernel start).
 * App_RTOS_Init():     creates IPC objects and the 4 application tasks.
 *
 * Task              Prio  Period                 Job
 * Task_Vibration     4    1 ms (vTaskDelayUntil)  MPU6500 accel -> 256-sample
 *                                                 window -> RMS + FFT features
 * Task_Environment   3    500 ms                  AHT10 (trigger, 80 ms wait,
 *                                                 read), MQ ADCs, door, radar, ARMED
 * Task_Inference     3    500 ms                  rule classifier on latest frames
 * Task_Output        2    event (stateQueue)      LEDs/buzzer/relay + $LAB frame
 *
 * IPC: vibMailbox, envMailbox = length-1 queues written with xQueueOverwrite
 * and read with xQueuePeek (always the newest sample, never blocks).
 * stateQueue = length 4. i2cMutex = mutex with priority inheritance; the
 * vibration task waits max 2 ms, the environment task max 20 ms.
 * Stacks: 1024 words (4 KB) each; heap_4, 32 KB total.
 * ==========================================================================
 */
#include "main.h"
#include "app.h"
#include "app_config.h"
#include "interfaces.h"
#include "imu.h"
#include "aht10.h"
#include "sensors.h"
#include "features.h"
#include "classifier.h"
#include "outputs.h"
#include "telemetry.h"
#include "tinyml_adapter.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

#include <string.h>
#include <stdio.h>

extern I2C_HandleTypeDef hi2c1;

static QueueHandle_t vibMailbox;
static QueueHandle_t envMailbox;
static QueueHandle_t stateQueue;
static SemaphoreHandle_t i2cMutex;

static float ax_buf[VIB_WINDOW_SAMPLES];
static float ay_buf[VIB_WINDOW_SAMPLES];
static float az_buf[VIB_WINDOW_SAMPLES];

static uint16_t mq135_baseline = 0;
static uint16_t mq3_baseline = 0;

typedef struct {
    LabState_t state;
    int16_t dtemp_x10;
    uint8_t ml_agree_pct;   /* TinyML probability of this rule state, 0-100 */
} StateMsg_t;

static void Task_Vibration(void *argument);
static void Task_Environment(void *argument);
static void Task_Inference(void *argument);
static void Task_Output(void *argument);

void App_Hardware_Init(void)
{
    Outputs_InitSafe();
    Features_Init();
    Classifier_Reset();

    Telemetry_Text("\r\n=== LAB GUARDIAN STM32 BOOT ===\r\n");

    if (!MPU6500_Init()) {
        Sensors_SetFault(1U << 0);
        Telemetry_Text("MPU6500: FAIL (expect I2C 0x68, WHO_AM_I 0x70)\r\n");
    } else {
        Telemetry_Text("MPU6500: OK\r\n");
    }

    if (!AHT10_Init()) {
        Sensors_SetFault(1U << 1);
        Telemetry_Text("AHT10: FAIL\r\n");
    } else {
        Telemetry_Text("AHT10: OK\r\n");
    }

    Telemetry_Text("Gas baseline will learn for ~60 s after scheduler starts.\r\n");

    /* Check that the neural network on the STM32 gives the same answers
     * as the Python training script for the stored test windows. */
    int ml_total = 0;
    int ml_passed = LG_TinyML_SelfTest(&ml_total);
    char line[64];
    snprintf(line, sizeof(line), "TinyML self-test: %d/%d passed\r\n",
             ml_passed, ml_total);
    Telemetry_Text(line);
    LG_TinyML_Reset();
}

void App_RTOS_Init(void)
{
    vibMailbox = xQueueCreate(1, sizeof(VibFeatures_t));
    envMailbox = xQueueCreate(1, sizeof(EnvFrame_t));
    stateQueue = xQueueCreate(4, sizeof(StateMsg_t));
    i2cMutex = xSemaphoreCreateMutex();

    configASSERT(vibMailbox);
    configASSERT(envMailbox);
    configASSERT(stateQueue);
    configASSERT(i2cMutex);

    xTaskCreate(Task_Vibration, "Vibration", 1024, NULL, 4, NULL);
    xTaskCreate(Task_Environment, "Environment", 1024, NULL, 3, NULL);
    xTaskCreate(Task_Inference, "Inference", 1024, NULL, 3, NULL);
    xTaskCreate(Task_Output, "Output", 1024, NULL, 2, NULL);
}

static void Task_Vibration(void *argument)
{
    (void)argument;

    TickType_t last = xTaskGetTickCount();
    uint32_t idx = 0;
    VibFeatures_t f;
    memset(&f, 0, sizeof(f));

    for (;;) {
        float ax = 0, ay = 0, az = 0;
        uint8_t ok = 0;

        if (xSemaphoreTake(i2cMutex, pdMS_TO_TICKS(2)) == pdTRUE) {
            ok = MPU6500_ReadAccel(&ax, &ay, &az);
            xSemaphoreGive(i2cMutex);
        }

        if (!ok) {
            Sensors_SetFault(1U << 0);
        } else {
            ax_buf[idx] = ax;
            ay_buf[idx] = ay;
            az_buf[idx] = az;
            idx++;

            if (idx >= VIB_WINDOW_SAMPLES) {
                idx = 0;

                Features_ComputeVibration(ax_buf, ay_buf, az_buf, &f);
                xQueueOverwrite(vibMailbox, &f);
            }
        }

        vTaskDelayUntil(&last, pdMS_TO_TICKS(1));
    }
}

static void Task_Environment(void *argument)
{
    (void)argument;

    TickType_t last = xTaskGetTickCount();
    EnvFrame_t e;
    memset(&e, 0, sizeof(e));

    uint32_t baseline_count = 0;
    uint32_t sum135 = 0, sum3 = 0;

    for (;;) {
        int16_t t = e.temp_x10;
        uint16_t h = e.hum_x10;
        uint8_t aht_ok = 0;

        if (xSemaphoreTake(i2cMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            aht_ok = AHT10_Trigger();
            xSemaphoreGive(i2cMutex);
        }

        if (aht_ok) {
            vTaskDelay(pdMS_TO_TICKS(80));

            if (xSemaphoreTake(i2cMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
                aht_ok = AHT10_ReadResult(&t, &h);
                xSemaphoreGive(i2cMutex);
            } else {
                aht_ok = 0;
            }
        }

        if (aht_ok) {
            e.temp_x10 = t;
            e.hum_x10 = h;
            Sensors_ClearFault(1U << 1);
        } else {
            Sensors_SetFault(1U << 1);
        }

        uint16_t raw135 = Sensors_ReadMQ135();
        uint16_t raw3 = Sensors_ReadMQ3();

        if (!e.gas_baseline_ready) {
            sum135 += raw135;
            sum3 += raw3;
            baseline_count++;

            if (baseline_count >= 120U) { /* 120 x ~500 ms ~= 60 s */
                mq135_baseline = (uint16_t)(sum135 / baseline_count);
                mq3_baseline = (uint16_t)(sum3 / baseline_count);
                e.gas_baseline_ready = 1U;
                Telemetry_Text("Gas clean-air baseline READY\r\n");
            }

            e.d135 = 0;
            e.d3 = 0;
        } else {
            e.d135 = (int16_t)raw135 - (int16_t)mq135_baseline;
            e.d3 = (int16_t)raw3 - (int16_t)mq3_baseline;

            /* very slow baseline adaptation only while nominal is handled conservatively */
            if (e.d135 > -30 && e.d135 < 30) {
                mq135_baseline = (uint16_t)((99UL * mq135_baseline + raw135) / 100UL);
            }
            if (e.d3 > -30 && e.d3 < 30) {
                mq3_baseline = (uint16_t)((99UL * mq3_baseline + raw3) / 100UL);
            }
        }

        e.door_open = Sensors_DoorOpen();
        e.radar = Sensors_RadarPresentFiltered();
        e.armed = Sensors_Armed();

        xQueueOverwrite(envMailbox, &e);

        vTaskDelayUntil(&last, pdMS_TO_TICKS(ENV_PERIOD_MS));
    }
}

static void Task_Inference(void *argument)
{
    (void)argument;

    TickType_t last = xTaskGetTickCount();
    VibFeatures_t v;
    EnvFrame_t e;
    memset(&v, 0, sizeof(v));
    memset(&e, 0, sizeof(e));

    int16_t temp_hist[20] = {0};
    uint32_t hist_i = 0;
    uint32_t hist_n = 0;

    for (;;) {
        if (xQueuePeek(vibMailbox, &v, 0) == pdTRUE &&
            xQueuePeek(envMailbox, &e, 0) == pdTRUE) {

            int16_t dtemp_x10 = 0;

            if (hist_n < 20U) {
                temp_hist[hist_i] = e.temp_x10;
                hist_i = (hist_i + 1U) % 20U;
                hist_n++;
            } else {
                int16_t old = temp_hist[hist_i];
                temp_hist[hist_i] = e.temp_x10;
                hist_i = (hist_i + 1U) % 20U;
                dtemp_x10 = e.temp_x10 - old;
            }

            uint8_t reset = Sensors_ResetButtonPressed();

            LabState_t s = Classifier_Update(&v, &e, dtemp_x10, reset);

            /* TinyML only gives a second opinion. The rule classifier above
               still decides the LEDs, buzzer and relay. ML class numbers are
               the same as LabState_t, so prob[s] is how much the network
               agrees with the rule state s. A new prediction comes every
               2.5 s; in between the last one is reused. */
            static LG_TinyML_Result ml;
            static uint8_t ml_valid = 0;
            if (LG_TinyML_Update(&e, &v, dtemp_x10, &ml) == 1) {
                ml_valid = 1;
                char ml_line[64];
                /* integers only: newlib-nano printf has no %f by default */
                (void)snprintf(ml_line, sizeof(ml_line), "ML,%u,%u,%s\r\n",
                               (unsigned)ml.class_id,
                               (unsigned)ml.confidence_pct,
                               LG_TinyML_ClassName(ml.class_id));
                Telemetry_Text(ml_line);
            }
            uint8_t agree = ml_valid
                ? (uint8_t)(ml.prob[s] * 100.0f + 0.5f)
                : 0U;           /* 0 = network has not run yet */

            StateMsg_t msg = {s, dtemp_x10, agree};
            xQueueSend(stateQueue, &msg, 0);
        }

        vTaskDelayUntil(&last, pdMS_TO_TICKS(INFERENCE_PERIOD_MS));
    }
}

static void Task_Output(void *argument)
{
    (void)argument;

    StateMsg_t msg = {SAFE_IDLE, 0, 0};
    EnvFrame_t e;
    VibFeatures_t v;
    memset(&e, 0, sizeof(e));
    memset(&v, 0, sizeof(v));

    for (;;) {
        if (xQueueReceive(stateQueue, &msg, pdMS_TO_TICKS(1000)) == pdTRUE) {
            Outputs_ApplyState(msg.state);
        }

        if (xQueuePeek(envMailbox, &e, 0) == pdTRUE) {
            (void)xQueuePeek(vibMailbox, &v, 0);

            uint32_t flags = 0;
            if (msg.state == CHEMICAL_THERMAL_HAZARD ||
                msg.state == AFTER_HOURS_INTRUSION) {
                flags |= (1U << 1); /* rule override/safety state */
            }
            if (msg.state == CHEMICAL_THERMAL_HAZARD ||
                msg.state == EQUIPMENT_VIBRATION_ANOMALY) {
                flags |= (1U << 2); /* relay tripped */
            }
            if (Sensors_GetFaultFlags()) {
                flags |= (1U << 3);
            }

            /* conf_pct field = how much TinyML agrees with the rule state */
            Telemetry_Send(&e, &v, msg.dtemp_x10, msg.state, msg.ml_agree_pct, flags);
        }
    }
}
