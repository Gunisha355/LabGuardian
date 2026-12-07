# Next steps after wiring (STM32-only, no microphone)

Do these in order. Do not jump straight to the five-state demo.

## 1. Power safety check BEFORE USB
- MQ-135 and MQ-3 heaters: external regulated 5 V.
- All grounds common: external 5 V GND, Nucleo GND, sensors GND.
- Measure A0/PA0 and A1/PA1 with a multimeter. They must be <= 3.3 V before connecting to the Nucleo ADC pins.
- A2/PA4 is unused in this revision.
- Relay is optional. If absent, leave D11/PA7 unconnected.

## 2. Open / generate project
1. Extract the ZIP.
2. Open `LabGuardian_F446RE.ioc` in STM32CubeIDE.
3. Allow STM32CubeF4 package install/migration if asked.
4. Click **Generate Code**.
5. Build the project.
6. If CubeMX regenerated `main.c` and the App calls are missing, follow `PATCH_MAIN_IF_REGENERATED.txt`.

## 3. First flash: board + UART only
- Connect Nucleo USB.
- Build and Run/Debug.
- Open the ST-LINK Virtual COM port at 115200 baud, 8N1.
- Expected boot text begins with `=== LAB GUARDIAN STM32 BOOT ===`.

Do not continue until UART output works.

## 4. Check the I2C sensors
Expected boot results:
- `MPU6500: OK`
- `AHT10: OK`

If MPU6500 fails, first check VCC=3.3 V, GND, D15/PB8=SCL, D14/PB9=SDA, AD0=GND and I2C address 0x68.
If AHT10 fails, check the same bus and address 0x38.

## 5. Let gas sensors warm up
The firmware learns a clean-air baseline for about 60 s after the scheduler starts, but the MQ modules physically need their heater warm-up first. Do not use early readings as final thresholds.

After the firmware baseline is learned, UART prints:
`Gas clean-air baseline READY`

## 6. Read the live telemetry
Every roughly 500 ms the UART sends:
`$LAB,seq,temp_x10,dtemp_x10,hum_x10,d135,d3,vib_rms_mg,vib_peak_hz,band1,band2,band3,door,radar,armed,state_id,conf_pct,flags*HH`

State IDs:
- 0 SAFE_IDLE
- 1 NORMAL_OCCUPIED_WORK
- 2 EQUIPMENT_VIBRATION_ANOMALY
- 3 CHEMICAL_THERMAL_HAZARD
- 4 AFTER_HOURS_INTRUSION

## 7. Test one subsystem at a time
A. AHT10: warm it gently with your hand and confirm temp/humidity change.
B. Door: open/close MC-38 and confirm `door` changes.
C. Radar: move/stand in its detection region and confirm `radar` changes.
D. ARMED switch: toggle it and confirm `armed` changes.
E. MPU6500: keep fan/motor off, then run balanced fan/motor, then create a safe small imbalance and confirm vibration features change.
F. MQ-3/MQ-135: only after warm-up and baseline; use only the safe demo method approved in your project guide.

## 8. Verify the five states
1. SAFE_IDLE: ARMED off, door closed, no radar, clean air, normal temperature.
2. NORMAL_OCCUPIED_WORK: ARMED off and radar present or door open.
3. EQUIPMENT_VIBRATION_ANOMALY: vibration remains above tuned threshold for about 3 s.
4. CHEMICAL_THERMAL_HAZARD: gas delta or 10 s temperature-rise threshold is exceeded.
5. AFTER_HOURS_INTRUSION: ARMED on AND (door open OR radar present).

## 9. Tune thresholds
The starting values in `Core/Inc/app_config.h` are placeholders. Record normal and abnormal values first, then tune:
- GAS135_HIGH_DELTA
- GAS3_HIGH_DELTA
- DTEMP_X10_HIGH
- VIB_RMS_HIGH_MG

Do not claim a threshold as a result until you measured it.

## 10. Only after STM32 works
Add ESP32 on the reserved PA9/PA10 UART and build the dashboard. Do not change the sensor wiring.
