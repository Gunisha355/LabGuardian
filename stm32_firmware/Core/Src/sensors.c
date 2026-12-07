/*
 * ==========================================================================
 * LAB GUARDIAN - ANALOG + DIGITAL SENSOR LAYER
 * ==========================================================================
 * - Gas: 32 polled ADC conversions averaged per read (noise reduction).
 * - Door: EXTI3 ISR with 30 ms software debounce records last-open time.
 * - Radar: state accepted only after 2 equal samples (~1 s at 500 ms).
 * - ARMED switch and B1 reset button: active-LOW with internal pull-ups.
 * - fault_flags: bit0 = MPU6500 error, bit1 = AHT10 error.
 * ==========================================================================
 */
#include "main.h"
#include "sensors.h"
#include "app_config.h"

extern ADC_HandleTypeDef hadc2;
extern ADC_HandleTypeDef hadc3;

static volatile uint32_t door_last_edge_ms = 0;
static volatile uint32_t door_last_open_ms = 0;
static volatile uint32_t fault_flags = 0;


/* ============================================================
 * ADC helper
 * Reads each gas sensor 32 times and returns the average.
 * ============================================================ */
static uint16_t adc_read_average(ADC_HandleTypeDef *hadc)
{
    uint32_t total = 0;
    uint32_t good = 0;

    for (uint32_t i = 0; i < 32U; ++i)
    {
        if (HAL_ADC_Start(hadc) == HAL_OK)
        {
            if (HAL_ADC_PollForConversion(hadc, 20) == HAL_OK)
            {
                total += HAL_ADC_GetValue(hadc);
                good++;
            }

            HAL_ADC_Stop(hadc);
        }
    }

    if (good == 0U)
    {
        return 0U;
    }

    return (uint16_t)(total / good);
}


/* ============================================================
 * MQ-135
 * ============================================================ */
uint16_t Sensors_ReadMQ135(void)
{
    return adc_read_average(&hadc2);
}


/* ============================================================
 * MQ-3
 * ============================================================ */
uint16_t Sensors_ReadMQ3(void)
{
    return adc_read_average(&hadc3);
}


/* ============================================================
 * Door sensor
 * ============================================================ */
uint8_t Sensors_DoorOpen(void)
{
    return (HAL_GPIO_ReadPin(DOOR_GPIO_Port, DOOR_Pin)
            == DOOR_OPEN_LEVEL) ? 1U : 0U;
}


/* ============================================================
 * RADAR - RAW GPIO VALUE
 *
 * Returns:
 * 0 = no presence
 * 1 = presence
 *
 * This function is mainly useful for debugging.
 * The application should normally use
 * Sensors_RadarPresentFiltered().
 * ============================================================ */
uint8_t Sensors_RadarPresentRaw(void)
{
    return (HAL_GPIO_ReadPin(RADAR_GPIO_Port, RADAR_Pin)
            == RADAR_PRESENT_LEVEL) ? 1U : 0U;
}


/* ============================================================
 * RADAR - FILTERED VALUE
 *
 * Task_Environment calls this every 500 ms.
 *
 * A change is accepted only after TWO consecutive
 * identical raw samples.
 *
 * Example:
 *
 * Raw:
 * 1 0 1 0 0
 *
 * Stable output:
 * 1 1 1 1 0
 *
 * This helps prevent the radar from rapidly flickering
 * between presence/no-presence when a person leaves
 * the detection region.
 * ============================================================ */
uint8_t Sensors_RadarPresentFiltered(void)
{
    static uint8_t stable_state = 0U;
    static uint8_t last_raw = 0U;
    static uint8_t same_count = 0U;
    static uint8_t initialized = 0U;

    uint8_t raw = Sensors_RadarPresentRaw();

    /* First reading after startup */
    if (initialized == 0U)
    {
        last_raw = raw;
        same_count = 1U;
        initialized = 1U;

        /*
         * Do not immediately trust the first radar sample.
         * Wait for another matching sample.
         */
        return stable_state;
    }


    /* Raw value is same as previous sample */
    if (raw == last_raw)
    {
        if (same_count < 2U)
        {
            same_count++;
        }
    }
    else
    {
        /*
         * Radar changed.
         * Restart confirmation counter.
         */
        last_raw = raw;
        same_count = 1U;
    }


    /*
     * Accept radar state only after two consecutive
     * identical samples.
     *
     * Since this function is called every 500 ms,
     * the state requires approximately 1 second
     * of stable detection.
     */
    if (same_count >= 2U)
    {
        stable_state = raw;
    }

    return stable_state;
}


/* ============================================================
 * ARMED switch
 * ============================================================ */
uint8_t Sensors_Armed(void)
{
    return (HAL_GPIO_ReadPin(ARMED_GPIO_Port, ARMED_Pin)
            == ARMED_ACTIVE_LEVEL) ? 1U : 0U;
}


/* ============================================================
 * Nucleo user reset button
 * ============================================================ */
uint8_t Sensors_ResetButtonPressed(void)
{
    /*
     * Nucleo B1 configured here as active-low.
     */
    return (HAL_GPIO_ReadPin(B1_GPIO_Port, B1_Pin)
            == GPIO_PIN_RESET) ? 1U : 0U;
}


/* ============================================================
 * Door recently opened
 *
 * Used for NORMAL_OCCUPIED_WORK classification.
 * ============================================================ */
uint8_t Sensors_DoorOpenedRecently(uint32_t window_ms)
{
    uint32_t now = HAL_GetTick();

    return ((now - door_last_open_ms) <= window_ms)
           ? 1U
           : 0U;
}


/* ============================================================
 * Fault handling
 * ============================================================ */
uint32_t Sensors_GetFaultFlags(void)
{
    return fault_flags;
}


void Sensors_SetFault(uint32_t mask)
{
    fault_flags |= mask;
}


void Sensors_ClearFault(uint32_t mask)
{
    fault_flags &= ~mask;
}


/* ============================================================
 * GPIO interrupt callback
 *
 * Used for MC-38 door switch.
 * Includes 30 ms debounce.
 * ============================================================ */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == DOOR_Pin)
    {
        uint32_t now = HAL_GetTick();

        /* Ignore switch bounce */
        if ((now - door_last_edge_ms) < 30U)
        {
            return;
        }

        door_last_edge_ms = now;

        /*
         * Store the last time the door was detected open.
         */
        if (Sensors_DoorOpen())
        {
            door_last_open_ms = now;
        }
    }
}
