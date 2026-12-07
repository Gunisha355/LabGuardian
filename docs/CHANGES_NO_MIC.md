# Revision: microphone removed

This build was revised because the HW-484 microphone is unavailable.

Removed:
- microphone feature (`mic_rms`)
- PA4/A2 microphone input
- ADC1 audio configuration
- ADC1 circular DMA
- TIM3 8 kHz audio trigger
- microphone RMS calculation
- microphone branch in `NORMAL_OCCUPIED_WORK`

Still present:
- MPU6500 at 1 kHz
- 256-sample vibration RMS + FFT + 3 frequency-band features
- AHT10 temperature/humidity
- MQ-135 and MQ-3 ADC inputs
- door EXTI
- radar presence
- ARMED switch
- FreeRTOS four-task architecture
- five-state rule classifier
- LEDs, buzzer and optional relay
- USART2 telemetry

The 13 Phase-1 features are now:
`temp_x10, dtemp_x10, hum_x10, d135, d3, vib_rms_mg, vib_peak_hz, band1, band2, band3, door, radar, armed`
