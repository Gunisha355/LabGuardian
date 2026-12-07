# Exact wiring used by this project

The pin map is chosen specifically for NUCLEO-F446RE and leaves PA9/PA10 free for a future ESP32 UART.

## 1. Shared I2C bus

### MPU6500
- VCC -> Nucleo **3V3**
- GND -> Nucleo **GND**
- SCL -> **D15 / PB8**
- SDA -> **D14 / PB9**
- AD0 -> GND if the breakout exposes it, giving I2C address 0x68
- CS -> 3V3 if the breakout exposes CS and requires it HIGH for I2C mode

### AHT10
- VCC -> **3V3**
- GND -> **GND**
- SCL -> **D15 / PB8**
- SDA -> **D14 / PB9**

Both sensors share the same SCL/SDA because they have different I2C addresses.

## 2. Analog sensors

### MQ-135
- Module VCC/heater -> external regulated **5 V**
- Module GND -> common GND
- AO -> **10 kΩ resistor -> A0 / PA0**
- **15 kΩ resistor from A0 / PA0 -> GND**
- DO is unused

This divider makes ADC voltage = 0.6 × sensor AO voltage.
Measure A0 with a multimeter before connecting it to the STM32. It must stay <= 3.3 V.

### MQ-3
- Module VCC/heater -> external regulated **5 V**
- Module GND -> common GND
- AO -> **10 kΩ resistor -> A1 / PA1**
- **15 kΩ resistor from A1 / PA1 -> GND**
- DO is unused

> **A2 / PA4 is unused in this revision because the microphone is not available.**

## 3. Digital sensors / switches

### MC-38 door switch
- One contact -> **D3 / PB3**
- Other contact -> **GND**
- Firmware uses internal pull-up and EXTI on both edges
- Closed door = LOW; open door = HIGH

### 24 GHz Waveshare HMMD radar
- 3V3 -> **3V3**
- GND -> **GND**
- OT2 / presence output -> **D4 / PB5**
- Radar UART pins are not used in Phase 1

### ARMED switch
Use a simple toggle switch:
- one side -> **D6 / PB10**
- other side -> **GND**
- internal pull-up is enabled
- switch CLOSED = ARMED

## 4. Local outputs

### Green LED
Uses the Nucleo onboard LD2:
- **D13 / PA5**
No external wiring needed.

### Amber LED
- **D7 / PA8 -> 220–330 Ω resistor -> LED anode**
- LED cathode -> GND

### Red LED
- **D9 / PC7 -> 220–330 Ω resistor -> LED anode**
- LED cathode -> GND

### Buzzer module
- Signal / IN -> **D10 / PB6**
- GND -> common GND
- Power according to the module rating
- Default firmware assumes active-HIGH signal; change `BUZZER_ACTIVE_HIGH` if yours is inverted.

### Relay module (optional)
- IN -> **D11 / PA7**
- GND -> common GND
- power according to the module rating
- default firmware assumes an active-LOW relay input
- use only a LOW-VOLTAGE demo load

## 5. PC serial logging

USART2 is already connected to the Nucleo ST-LINK Virtual COM Port:
- PA2 / D1 = USART2_TX
- PA3 / D0 = USART2_RX

No jumper wire is required. Plug the Nucleo USB cable into the laptop and open the ST-LINK COM port at **115200 8N1**.

## 6. Reserved now for ESP32 later

Do not use these pins in Phase 1:
- **D8 / PA9** = future USART1_TX from STM32 to ESP32
- **D2 / PA10** = future USART1_RX from ESP32 to STM32

## Pin summary
                                                          
| Function | Arduino label | STM32 pin |
|---|---|---|
| MQ-135 | A0 | PA0 |
| MQ-3 | A1 | PA1 |
| I2C SCL | D15 | PB8 |
| I2C SDA | D14 | PB9 |
| Door | D3 | PB3 |
| Radar presence | D4 | PB5 |
| ARMED switch | D6 | PB10 |
| Amber LED | D7 | PA8 |
| Red LED | D9 | PC7 |
| Buzzer | D10 | PB6 |
| Relay | D11 | PA7 |
| Green LED | D13 | PA5 |
| PC UART TX/RX | D1/D0 | PA2/PA3 |
| Future ESP TX/RX | D8/D2 | PA9/PA10 |
