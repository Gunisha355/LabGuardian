"""
Lab Guardian - record real labelled data from the board
=======================================================

Reads $LAB frames from the Nucleo's ST-LINK COM port, checks the XOR
checksum and appends good frames to a CSV with a label and session name.

Example (one 60 s recording of a person working at the bench):
    python log_labguardian.py --port COM5 --label normal_work --session normal_work_s1 --seconds 60

Labels: safe_idle, normal_work, vibration_anomaly, chemical_thermal, intrusion
Record at least 2 sessions per label (more is better). Then train with:
    python train_labguardian_mlp.py recorded_data.csv --out tinyml_model.h

Needs:  pip install pyserial
"""
import argparse
import csv
import os
import time

import serial

FIELDS = ["seq", "temp_x10", "dtemp_x10", "hum_x10", "d135", "d3",
          "vib_rms_mg", "vib_peak_hz", "band1", "band2", "band3",
          "door", "radar", "armed", "state_id", "conf_pct", "flags"]
LABELS = ["safe_idle", "normal_work", "vibration_anomaly", "chemical_thermal", "intrusion"]


def parse(line):
    """Return a dict of the 17 fields, or None if the line is not a good frame."""
    if not line.startswith("$LAB,") or "*" not in line:
        return None
    body, given = line[1:].split("*", 1)
    check = 0
    for ch in body:
        check ^= ord(ch)
    if f"{check:02X}" != given.strip()[:2].upper():
        return None
    parts = body.split(",")[1:]
    if len(parts) != len(FIELDS):
        return None
    return dict(zip(FIELDS, (int(p) for p in parts)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True)
    ap.add_argument("--label", required=True, choices=LABELS)
    ap.add_argument("--session", required=True)
    ap.add_argument("--seconds", type=float, default=60)
    ap.add_argument("--out", default="recorded_data.csv")
    args = ap.parse_args()

    new_file = not os.path.exists(args.out)
    good = bad = 0
    with serial.Serial(args.port, 115200, timeout=1) as port, \
            open(args.out, "a", newline="") as f:
        w = csv.writer(f)
        if new_file:
            w.writerow(["timestamp_ms", *FIELDS, "label", "session_id"])
        start = time.time()
        print(f"Recording '{args.label}' for {args.seconds:.0f} s ...")
        while time.time() - start < args.seconds:
            line = port.readline().decode("ascii", "ignore").strip()
            if not line.startswith("$LAB"):
                continue
            frame = parse(line)
            if frame is None:
                bad += 1
                continue
            good += 1
            # 500 ms steps from the frame counter, so the training script
            # can check that no frames were missed inside a window
            w.writerow([frame["seq"] * 500, *frame.values(), args.label, args.session])
    print(f"done: {good} good frames, {bad} bad frames -> {args.out}")


if __name__ == "__main__":
    main()
