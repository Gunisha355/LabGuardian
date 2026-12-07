# Lab Guardian - TinyML

A small neural network (110 → 16 → 8 → 5) that runs on the STM32 and gives a
second opinion next to the rule classifier. The rules still drive the LEDs,
buzzer and relay.

## Why the first model gave wrong predictions

1. **The training CSV didn't match the board.** In the old CSV, gas in clean
   air was about +575 (MQ-135) and -925 (MQ-3), but the firmware sends the
   *change from baseline*, which is about 0. On the board, every reading looked
   far outside anything the model had seen.
2. **It used absolute temperature and humidity.** The old CSV had temperature
   fixed at 25.6 °C (±0.05) and humidity at 56.9 % (±0.15). A real room at
   28 °C looked like a hazard. In our check, an empty 28 °C room came out as
   `chemical_thermal`.
3. **The CSV contradicted our own rules.** In its chemical class the MQ-3
   reading went *down*. It had no "door open, disarmed" examples of normal
   work, and no "armed but empty" examples of safe.
4. `%.3f` in `snprintf` prints nothing with newlib-nano (the default STM32
   C library), so the confidence value was blank.

## What we changed

| Change | Where |
|---|---|
| Only room-independent features: dtemp, gas deltas, vibration, FFT bands, door, radar, armed (11 features) | `train_labguardian_mlp.py`, `tinyml_adapter.c` |
| Minimum scale per feature, and inputs clipped to ±4 | training script + `tinyml.c` |
| New training data that follows the same rules as `classifier.c` | `make_training_data.py` |
| Small random changes added to training windows (baseline drift, fan speed) | `augment()` in training script |
| Plain float network, written as readable C, with no int8 quantisation | `tinyml.c` |
| ML class numbers = `LabState_t` numbers | training script |
| Self-test at boot compares the STM32 answers with Python's | `LG_TinyML_SelfTest()` |
| The `conf_pct` field in the $LAB frame now shows how much ML agrees with the rule state | `app.c` |
| `ML,<class>,<percent>,<name>` uses integers only | `app.c` |

## Files

- `make_training_data.py`: writes `generated_training_data.csv`
- `train_labguardian_mlp.py`: trains the network, prints test accuracy, writes `tinyml_model.h`
- `log_labguardian.py`: records **real** labelled frames from the board
- `tinyml_model.h`: copy this into `Core/Inc/` of the STM32 project

## Results (generated data, held-out sessions)

100 % on 115 test windows. This only shows that the network learned our
definitions. **It is not real-world accuracy.** For real accuracy, record
sessions with `log_labguardian.py` and retrain.

## Expected UART output after flashing

```
TinyML self-test: 5/5 passed
...
ML,0,100,safe_idle          (every 2.5 s)
$LAB,...,0,99,0*HH          (conf_pct = 99 -> ML agrees with the rule state)
```
