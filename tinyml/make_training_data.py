"""
Lab Guardian - training data generator
======================================

We did not yet have enough labelled recordings from the real board, so this
script creates training data that follows the SAME definitions as the rule
classifier (classifier.c) and uses value ranges in the same units the STM32
sends in its $LAB frame:

    dtemp_x10   temperature change over 10 s, x10   (30 = +3.0 C)
    d135, d3    gas ADC counts above the clean-air baseline (0 in clean air)
    vib_rms_mg  vibration RMS in milli-g
    vib_peak_hz strongest FFT frequency
    band1..3    FFT band energies (low / mid / high)
    door, radar, armed   0 or 1

Each class gets several "sessions" of 120 frames (60 s at 0.5 s per frame).
Every number range below is written next to the reason for it.

Replace or extend this with REAL recordings made with log_labguardian.py.

Usage:  python make_training_data.py  --out generated_training_data.csv
"""
import argparse
import numpy as np
import pandas as pd

FRAMES = 120          # 60 s per session
PERIOD_MS = 500
SESSIONS = 4          # per class; the last one is kept for testing


def quiet_room(rng, n):
    """Readings with nothing happening: sensor noise only."""
    return {
        "dtemp_x10": rng.normal(0, 1.0, n).round(),                 # +/-0.1 C jitter
        "d135": (rng.normal(0, 8, n) + rng.normal(0, 10)).round(),  # noise + small baseline error
        "d3": (rng.normal(0, 8, n) + rng.normal(0, 10)).round(),
        "vib_rms_mg": rng.uniform(3, 12, n).round(1),               # MPU6500 noise floor on a desk
        "vib_peak_hz": rng.integers(4, 125, n),                     # noise has no fixed peak
        "band1": rng.uniform(1, 7, n).round(), "band2": rng.uniform(1, 7, n).round(),
        "band3": rng.uniform(1, 7, n).round(),
        "door": np.zeros(n, int), "radar": np.zeros(n, int), "armed": np.zeros(n, int),
    }


def running_fan(d, rng, n, rms_lo, rms_hi, freq):
    """A fan or motor: vibration energy at its rotation frequency."""
    rms = rng.uniform(rms_lo, rms_hi) * rng.uniform(0.9, 1.1, n)
    d["vib_rms_mg"] = rms.round(1)
    d["vib_peak_hz"] = (freq + rng.normal(0, 2, n)).round()
    # most energy in the band that contains the rotation frequency
    low, mid, high = (0.8, 0.4, 0.15) if freq < 30 else (0.3, 0.8, 0.2)
    d["band1"] = (rms * low * rng.uniform(0.8, 1.2, n)).round()
    d["band2"] = (rms * mid * rng.uniform(0.8, 1.2, n)).round()
    d["band3"] = (rms * high * rng.uniform(0.8, 1.2, n)).round()


def occupancy(d, rng, n, mode):
    """mode: 'radar' (person in room), 'door' (door left open), 'mixed'."""
    if mode == "radar":
        d["radar"] = (rng.random(n) > 0.05).astype(int)      # radar drops out ~5 %
    elif mode == "door":
        d["door"] = np.ones(n, int)
    else:
        d["radar"] = (rng.random(n) > 0.3).astype(int)
        d["door"] = (rng.random(n) > 0.6).astype(int)
        both_off = (d["radar"] == 0) & (d["door"] == 0)
        d["radar"][both_off] = 1                             # someone is always there
    d["vib_rms_mg"] = d["vib_rms_mg"] + rng.uniform(0, 6, n).round(1)   # footsteps


def make_session(label, k, rng):
    n = FRAMES
    d = quiet_room(rng, n)

    if label == "safe_idle":
        # Rule: nothing else true. Includes an ARMED but empty room, and
        # sometimes a healthy (balanced) fan running.
        d["armed"] = np.full(n, k % 2)
        if k % 3 == 2:
            running_fan(d, rng, n, 15, 45, rng.uniform(20, 50))

    elif label == "normal_work":
        # Rule: disarmed AND (radar OR door).
        occupancy(d, rng, n, ["radar", "door", "mixed", "radar"][k % 4])
        if k % 2:
            running_fan(d, rng, n, 15, 45, rng.uniform(20, 50))
            occupancy(d, rng, n, "radar")

    elif label == "vibration_anomaly":
        # Rule: RMS stays above the limit. Unbalanced fan: 120-400 mg.
        running_fan(d, rng, n, 120, 400, rng.uniform(12, 50))
        if k % 2:
            occupancy(d, rng, n, "radar")

    elif label == "chemical_thermal":
        # Rule: gas well above baseline OR fast temperature rise.
        kind = k % 3
        if kind in (0, 2):                                    # vapour reaches the sensors
            level = rng.uniform(250, 800)
            ramp = np.minimum(1, np.linspace(0.6, 1.4, n))
            sensor = "d3" if k % 2 == 0 else "d135"           # alcohol -> MQ-3, smoke -> MQ-135
            d[sensor] = (d[sensor] + level * ramp).round()
            other = "d135" if sensor == "d3" else "d3"
            d[other] = (d[other] + 0.3 * level * ramp).round()  # the other one reacts a bit
        if kind in (1, 2):                                    # heat source: +3..6 C per 10 s
            d["dtemp_x10"] = (rng.uniform(35, 60) + rng.normal(0, 3, n)).round()
        if k % 2:
            occupancy(d, rng, n, "radar")

    elif label == "intrusion":
        # Rule: ARMED AND (door OR radar).
        d["armed"] = np.ones(n, int)
        occupancy(d, rng, n, ["door", "radar", "mixed", "radar"][k % 4])

    df = pd.DataFrame(d)
    df.insert(0, "timestamp_ms", np.arange(n) * PERIOD_MS)
    df["label"] = label
    df["session_id"] = f"{label}_s{k + 1}"
    return df


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="generated_training_data.csv")
    ap.add_argument("--seed", type=int, default=7)
    args = ap.parse_args()
    rng = np.random.default_rng(args.seed)
    labels = ["safe_idle", "normal_work", "vibration_anomaly", "chemical_thermal", "intrusion"]
    df = pd.concat([make_session(l, k, rng) for l in labels for k in range(SESSIONS)],
                   ignore_index=True)
    df.to_csv(args.out, index=False)
    print(f"wrote {args.out}: {len(df)} rows, {df.session_id.nunique()} sessions")


if __name__ == "__main__":
    main()
