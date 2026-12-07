/*
 * ==========================================================================
 * LAB GUARDIAN - LOCAL ACTUATORS
 * ==========================================================================
 * State -> outputs: SAFE/NORMAL = green; VIBRATION = amber+buzzer+relay;
 * CHEM/THERMAL = red+buzzer+relay; INTRUSION = red+buzzer (relay stays off).
 * Polarity is handled in pin_write() using the flags in app_config.h.
 * All outputs are driven directly by STM32 GPIO so alarms never depend on Wi-Fi.
 * ==========================================================================
 */
#include "main.h"
#include "outputs.h"
#include "app_config.h"

static void pin_write(GPIO_TypeDef *port, uint16_t pin, uint8_t on, uint8_t active_high)
{
    GPIO_PinState state;

    if (active_high) {
        state = on ? GPIO_PIN_SET : GPIO_PIN_RESET;
    } else {
        state = on ? GPIO_PIN_RESET : GPIO_PIN_SET;
    }

    HAL_GPIO_WritePin(port, pin, state);
}

void Outputs_InitSafe(void)
{
    pin_write(GREEN_GPIO_Port, GREEN_Pin, 0, LED_ACTIVE_HIGH);
    pin_write(AMBER_GPIO_Port, AMBER_Pin, 0, LED_ACTIVE_HIGH);
    pin_write(RED_GPIO_Port, RED_Pin, 0, LED_ACTIVE_HIGH);
    pin_write(BUZZER_GPIO_Port, BUZZER_Pin, 0, BUZZER_ACTIVE_HIGH);
    pin_write(RELAY_GPIO_Port, RELAY_Pin, 0, !RELAY_ACTIVE_LOW);
}

void Outputs_ApplyState(LabState_t state)
{
    uint8_t green = 0, amber = 0, red = 0, buzzer = 0, relay = 0;

    switch (state) {
    case SAFE_IDLE:
        green = 1;
        break;

    case NORMAL_OCCUPIED_WORK:
        green = 1;
        break;

    case EQUIPMENT_VIBRATION_ANOMALY:
        amber = 1;
        buzzer = 1;
        relay = 1;
        break;

    case CHEMICAL_THERMAL_HAZARD:
        red = 1;
        buzzer = 1;
        relay = 1;
        break;

    case AFTER_HOURS_INTRUSION:
        red = 1;
        buzzer = 1;
        relay = 0; /* do not stop equipment just for intrusion */
        break;

    default:
        red = 1;
        buzzer = 1;
        break;
    }

    pin_write(GREEN_GPIO_Port, GREEN_Pin, green, LED_ACTIVE_HIGH);
    pin_write(AMBER_GPIO_Port, AMBER_Pin, amber, LED_ACTIVE_HIGH);
    pin_write(RED_GPIO_Port, RED_Pin, red, LED_ACTIVE_HIGH);
    pin_write(BUZZER_GPIO_Port, BUZZER_Pin, buzzer, BUZZER_ACTIVE_HIGH);

    /* Helper wants active_high boolean; active-low relay means false. */
    pin_write(RELAY_GPIO_Port, RELAY_Pin, relay, RELAY_ACTIVE_LOW ? 0 : 1);
}
