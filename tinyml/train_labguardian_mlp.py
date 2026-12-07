"""
Lab Guardian - TinyML training script
=====================================

Trains a small neural network (MLP) that looks at the last 5 seconds of
sensor data (10 frames x 11 features) and predicts one of the 5 lab states.
It then writes  tinyml_model.h  which is copied into the STM32 project.

Usage:
    python train_labguardian_mlp.py  data.csv  [more.csv ...]  --out tinyml_model.h

CSV columns needed (same names as the $LAB frame, plus label and session_id):
    timestamp_ms, dtemp_x10, d135, d3, vib_rms_mg, vib_peak_hz,
    band1, band2, band3, door, radar, armed, label, session_id

Why the numbers are chosen the way they are is explained in the comments.
"""
import argparse
import sys
from pathlib import Path

import numpy as np
import pandas as pd
from sklearn.neural_network import MLPClassifier
from sklearn.metrics import confusion_matrix

# ---------------------------------------------------------------------------
# 1. Inputs and outputs of the model
# ---------------------------------------------------------------------------
# Only features that do NOT depend on the room are used. Absolute temperature
# and humidity are left out on purpose: a model trained in one room at 25 C
# would think a 30 C room is a hazard. The firmware already sends gas as a
# change from the clean-air baseline and temperature as a 10 s change.
FEATURES = ["dtemp_x10", "d135", "d3",
            "vib_rms_mg", "vib_peak_hz", "band1", "band2", "band3",
            "door", "radar", "armed"]

# Same order and numbers as LabState_t in the firmware (interfaces.h),
# so ML class 3 means the same thing as rule state 3.
CLASSES = ["safe_idle", "normal_work", "vibration_anomaly",
           "chemical_thermal", "intrusion"]

WINDOW = 10            # 10 frames x 0.5 s = 5 s of history per prediction
STRIDE = 5             # a new prediction every 5 frames = 2.5 s
PERIOD_MS = 500        # frames must be 500 ms apart (no gaps inside a window)
CLIP = 4.0             # normalised inputs are limited to +/-4

# Smallest allowed spread (scale) per feature. Without this, a feature that
# hardly changes in training (std ~0) would be divided by ~0 and any small
# real-world change would look enormous to the model.
MIN_SCALE = {"dtemp_x10": 2.0, "d135": 20.0, "d3": 20.0,
             "vib_rms_mg": 5.0, "vib_peak_hz": 10.0,
             "band1": 5.0, "band2": 5.0, "band3": 5.0}
BINARY = {"door", "radar", "armed"}   # already 0/1, left as they are


def load(paths):
    frames = [pd.read_csv(p) for p in paths]
    df = pd.concat(frames, ignore_index=True)
    need = ["timestamp_ms", *FEATURES, "label", "session_id"]
    missing = [c for c in need if c not in df.columns]
    if missing:
        sys.exit(f"CSV is missing columns: {missing}")
    df = df[need].copy()
    for c in ["timestamp_ms", *FEATURES]:
        df[c] = pd.to_numeric(df[c], errors="coerce")
    df = df.dropna()
    df["label"] = df["label"].astype(str)
    df["session_id"] = df["session_id"].astype(str)
    bad = set(df["label"]) - set(CLASSES)
    if bad:
        sys.exit(f"Unknown labels {bad}. Allowed: {CLASSES}")

    # The old synthetic CSV stored the gas columns with a large fixed offset
    # (about +575 and -925 in clean air) while the firmware sends ~0 in clean
    # air. If that is detected, the clean-air level is removed so the data
    # matches what the board really sends.
    clean = df[df.label == "safe_idle"]
    for c in ("d135", "d3"):
        level = float(clean[c].median()) if len(clean) else 0.0
        if abs(level) > 100:
            print(f"NOTE: {c} clean-air level is {level:.0f}, not ~0. "
                  f"Subtracting it so it matches the firmware's delta.")
            df[c] = df[c] - level
    return df


def make_windows(df, sessions):
    """Cut each session into 10-frame windows. Windows never cross sessions."""
    xs, ys = [], []
    for sid in sessions:
        g = df[df.session_id == sid].sort_values("timestamp_ms")
        vals = g[FEATURES].to_numpy(np.float32)
        t = g["timestamp_ms"].to_numpy(np.int64)
        lab = g["label"].to_numpy()
        for s in range(0, len(g) - WINDOW + 1, STRIDE):
            e = s + WINDOW
            if not np.all(np.abs(np.diff(t[s:e]) - PERIOD_MS) <= 50):
                continue                    # gap in the recording
            if len(set(lab[s:e])) != 1:
                continue                    # window mixes two labels
            xs.append(vals[s:e])
            ys.append(CLASSES.index(lab[s]))
    return np.array(xs, np.float32), np.array(ys, np.int64)


def split_sessions(df):
    """Last session of every class is kept aside for testing."""
    train, test = [], []
    for c in CLASSES:
        ss = sorted(df.loc[df.label == c, "session_id"].unique())
        if len(ss) < 2:
            sys.exit(f"Class '{c}' needs at least 2 recording sessions.")
        train += ss[:-1]
        test.append(ss[-1])
    return train, test


def augment(x, y, copies, rng):
    """Make extra training windows with small random changes, so the model
    does not memorise exact numbers from one recording."""
    xs, ys = [x], [y]
    i = {f: k for k, f in enumerate(FEATURES)}
    for _ in range(copies):
        a = x.copy()
        n = len(a)
        a[:, :, i["d135"]] += rng.normal(0, 15, (n, 1))      # baseline drift
        a[:, :, i["d3"]] += rng.normal(0, 15, (n, 1))
        a[:, :, i["dtemp_x10"]] += rng.normal(0, 1.0, (n, 1))
        k = rng.uniform(0.7, 1.4, (n, 1))                   # mounting / fan speed
        for f in ("vib_rms_mg", "band1", "band2", "band3"):
            a[:, :, i[f]] *= k
        a[:, :, i["vib_peak_hz"]] += rng.normal(0, 4, (n, 1))
        xs.append(a)
        ys.append(y)
    return np.concatenate(xs), np.concatenate(ys)


def normalise(x, mean, scale):
    z = (x - mean[None, None, :]) / scale[None, None, :]
    return np.clip(z, -CLIP, CLIP).reshape(len(x), -1)


def forward_like_c(raw_window, m):
    """Exactly the same maths as tinyml.c, used to check the exported model."""
    x = np.clip((raw_window.reshape(WINDOW, -1) - m["mean"]) / m["scale"], -CLIP, CLIP).reshape(-1)
    h1 = np.maximum(0, x @ m["w1"] + m["b1"])
    h2 = np.maximum(0, h1 @ m["w2"] + m["b2"])
    z = h2 @ m["w3"] + m["b3"]
    e = np.exp(z - z.max())
    return e / e.sum()


def c_array(name, ctype, arr, per_line=8):
    flat = np.asarray(arr).reshape(-1)
    body = []
    for k in range(0, len(flat), per_line):
        body.append("    " + ", ".join(f"{v:.8e}f" for v in flat[k:k + per_line]))
    return f"static const {ctype} {name}[{len(flat)}] = {{\n" + ",\n".join(body) + "\n};\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("csv", nargs="+")
    ap.add_argument("--out", default="tinyml_model.h")
    ap.add_argument("--augment", type=int, default=4)
    args = ap.parse_args()
    rng = np.random.default_rng(42)

    df = load(args.csv)
    train_s, test_s = split_sessions(df)
    xtr_raw, ytr = make_windows(df, train_s)
    xte_raw, yte = make_windows(df, test_s)
    print(f"train windows {len(xtr_raw)} from {train_s}")
    print(f"test  windows {len(xte_raw)} from {test_s}")

    # Normalisation values come from the TRAINING sessions only.
    rows = df[df.session_id.isin(train_s)][FEATURES].to_numpy(np.float32)
    mean = rows.mean(0)
    scale = rows.std(0)
    for k, f in enumerate(FEATURES):
        if f in BINARY:
            mean[k], scale[k] = 0.0, 1.0
        else:
            scale[k] = max(scale[k], MIN_SCALE[f])

    xa, ya = augment(xtr_raw, ytr, args.augment, rng)
    model = MLPClassifier(hidden_layer_sizes=(16, 8), activation="relu",
                          alpha=1e-3, learning_rate_init=1e-3,
                          max_iter=600, random_state=42)
    model.fit(normalise(xa, mean, scale), ya)

    pred = model.predict(normalise(xte_raw, mean, scale))
    acc = (pred == yte).mean()
    print(f"\nHeld-out test accuracy: {acc * 100:.1f}%  ({len(yte)} windows)")
    print("Confusion matrix (rows = true, cols = predicted):", CLASSES)
    print(confusion_matrix(yte, pred, labels=range(len(CLASSES))))

    m = {"mean": mean, "scale": scale,
         "w1": model.coefs_[0], "b1": model.intercepts_[0],
         "w2": model.coefs_[1], "b2": model.intercepts_[1],
         "w3": model.coefs_[2], "b3": model.intercepts_[2]}

    # Check that the C-style maths gives the same answer as scikit-learn.
    sk = model.predict_proba(normalise(xte_raw, mean, scale))
    ours = np.array([forward_like_c(w, m) for w in xte_raw])
    print(f"max difference C-style vs sklearn: {np.abs(sk - ours).max():.2e}")

    # One test window per class for the on-board self-test.
    tests_x, tests_y = [], []
    for c in range(len(CLASSES)):
        idx = np.where((yte == c) & (pred == c))[0]
        if len(idx):
            tests_x.append(xte_raw[idx[len(idx) // 2]])
            tests_y.append(c)
    tests_p = [forward_like_c(w, m) for w in tests_x]

    n_in = WINDOW * len(FEATURES)
    h = []
    h.append("/* AUTO-GENERATED by train_labguardian_mlp.py - do not edit by hand. */\n")
    h.append("#ifndef LABGUARDIAN_TINYML_MODEL_H\n#define LABGUARDIAN_TINYML_MODEL_H\n\n")
    h.append(f"/* Held-out test accuracy when generated: {acc * 100:.1f}% on {len(yte)} windows. */\n")
    h.append(f"/* Training files: {', '.join(Path(p).name for p in args.csv)} */\n\n")
    h.append(f"#define LG_ML_FEATURES {len(FEATURES)}\n#define LG_ML_WINDOW {WINDOW}\n")
    h.append(f"#define LG_ML_STRIDE {STRIDE}\n#define LG_ML_INPUTS {n_in}\n")
    h.append(f"#define LG_ML_H1 16\n#define LG_ML_H2 8\n#define LG_ML_CLASSES {len(CLASSES)}\n")
    h.append(f"#define LG_ML_CLIP {CLIP:.1f}f\n\n")
    h.append("/* Feature order: " + ", ".join(FEATURES) + " */\n")
    h.append(c_array("lg_mean", "float", mean))
    h.append(c_array("lg_scale", "float", scale))
    h.append("\n/* Layer 1: inputs -> 16, weight index = input * 16 + neuron */\n")
    h.append(c_array("lg_w1", "float", m["w1"])); h.append(c_array("lg_b1", "float", m["b1"]))
    h.append("\n/* Layer 2: 16 -> 8 */\n")
    h.append(c_array("lg_w2", "float", m["w2"])); h.append(c_array("lg_b2", "float", m["b2"]))
    h.append("\n/* Layer 3: 8 -> 5 classes */\n")
    h.append(c_array("lg_w3", "float", m["w3"])); h.append(c_array("lg_b3", "float", m["b3"]))
    h.append("\nstatic const char *const lg_class_names[LG_ML_CLASSES] = {"
             + ", ".join(f'"{c}"' for c in CLASSES) + "};\n")
    h.append(f"\n/* Self-test: {len(tests_x)} real test windows and the answer Python expects. */\n")
    h.append(f"#define LG_ML_NUM_TESTS {len(tests_x)}\n")
    h.append(c_array("lg_test_input", "float", np.array(tests_x)))
    h.append("static const unsigned char lg_test_class[LG_ML_NUM_TESTS] = {"
             + ", ".join(str(c) for c in tests_y) + "};\n")
    h.append(c_array("lg_test_prob", "float", np.array([p[c] for p, c in zip(tests_p, tests_y)])))
    h.append("\n#endif\n")
    Path(args.out).write_text("".join(h), encoding="utf-8")
    print(f"\nwrote {args.out}  ({n_in}->16->8->{len(CLASSES)}, "
          f"{m['w1'].size + m['w2'].size + m['w3'].size} weights)")


if __name__ == "__main__":
    main()
