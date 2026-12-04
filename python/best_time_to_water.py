"""
Best-time-to-water model.

Idea: learn how fast the soil dries (moisture points lost per hour) from
temperature, humidity, light and the hour of day. Then simulate the next 24 h,
find when the soil will reach the dry threshold, and pick the hour before that
deadline where losses to evaporation are lowest.

Expected CSV (sensor_log.csv), one row every few minutes:
    timestamp,temp,hum,light,soil
    2026-01-01 00:00:00,22.1,61,0,68
(light and soil are percentages 0-100, like in the ESP32 code)

If sensor_log.csv doesn't exist, synthetic data is generated so you can test
the pipeline before you have real readings.
"""
import os
import sys
import joblib
import numpy as np
import pandas as pd
from sklearn.ensemble import RandomForestRegressor
from sklearn.metrics import mean_absolute_error
from sklearn.model_selection import TimeSeriesSplit

CSV_PATH = "sensor_log.csv"
MODEL_PATH = "drying_model.joblib"
STEP = "10min"
HORIZON = 6          # 6 steps x 10 min = predict the soil change over 1 hour
THRESHOLD = 30       # soil % below which the plant needs water
FEATURES = ["temp", "hum", "light", "soil", "temp_1h", "light_1h",
            "hour_sin", "hour_cos"]


# --------------------------------------------------------------------------
# Data
# --------------------------------------------------------------------------
def make_synthetic(days=21, seed=0):
    """Fake but physically plausible data, only for testing the code."""
    rng = np.random.default_rng(seed)
    idx = pd.date_range("2026-01-01", periods=days * 144, freq=STEP)
    h = idx.hour + idx.minute / 60
    temp = 24 + 8 * np.sin((h - 9) / 24 * 2 * np.pi) + rng.normal(0, 1, len(idx))
    light = np.clip(100 * np.sin((h - 6) / 12 * np.pi), 0, 100)
    light = light * rng.uniform(0.6, 1.0, len(idx))
    hum = np.clip(70 - 1.5 * (temp - 24) + rng.normal(0, 3, len(idx)), 20, 95)

    soil = np.empty(len(idx))
    s = 75.0
    for i in range(len(idx)):
        rate_h = 0.2 + 0.05 * max(temp[i] - 15, 0) + 0.015 * light[i]
        s -= rate_h / 6 + rng.normal(0, 0.03)
        if s < 25:               # simulated manual watering
            s = 75.0
        soil[i] = s
    return pd.DataFrame({"timestamp": idx, "temp": temp, "hum": hum,
                         "light": light, "soil": soil})


def prepare(df):
    """Resample, build features, and compute the target (1 h soil drop)."""
    df = df.copy()
    df["timestamp"] = pd.to_datetime(df["timestamp"])
    df = (df.set_index("timestamp")
            .resample(STEP).mean(numeric_only=True)
            .interpolate(limit=3))

    df["temp_1h"] = df["temp"].rolling(6).mean()
    df["light_1h"] = df["light"].rolling(6).mean()
    hour = df.index.hour + df.index.minute / 60
    df["hour_sin"] = np.sin(2 * np.pi * hour / 24)
    df["hour_cos"] = np.cos(2 * np.pi * hour / 24)

    # Target: how many soil-% points are lost over the next hour
    df["drop"] = df["soil"] - df["soil"].shift(-HORIZON)

    # Ignore windows where you watered (soil suddenly jumps up)
    jump = (df["soil"].diff() > 3).astype(float)
    watered_next_hour = jump.rolling(HORIZON).max().shift(-HORIZON)
    df.loc[watered_next_hour > 0, "drop"] = np.nan
    return df


# --------------------------------------------------------------------------
# Training
# --------------------------------------------------------------------------
def train(df):
    data = df.dropna(subset=FEATURES + ["drop"])
    X, y = data[FEATURES], data["drop"]

    # Time-ordered cross-validation (never shuffle time series)
    maes, base = [], []
    for tr, te in TimeSeriesSplit(n_splits=5).split(X):
        m = RandomForestRegressor(n_estimators=200, min_samples_leaf=5,
                                  random_state=42, n_jobs=-1)
        m.fit(X.iloc[tr], y.iloc[tr])
        maes.append(mean_absolute_error(y.iloc[te], m.predict(X.iloc[te])))
        base.append(mean_absolute_error(y.iloc[te], np.full(len(te), y.iloc[tr].mean())))
    print(f"CV MAE: {np.mean(maes):.3f} %/h   (always-predict-average baseline: {np.mean(base):.3f})")

    model = RandomForestRegressor(n_estimators=300, min_samples_leaf=5,
                                  random_state=42, n_jobs=-1)
    model.fit(X, y)
    joblib.dump(model, MODEL_PATH)

    print("Feature importance:")
    for name, imp in sorted(zip(FEATURES, model.feature_importances_),
                            key=lambda t: -t[1]):
        print(f"  {name:10s} {imp:.2f}")
    return model


# --------------------------------------------------------------------------
# Recommendation
# --------------------------------------------------------------------------
def hourly_profile(df, days=7):
    """Typical temp/hum/light for each hour of day from the last N days.
    Swap this for a real weather forecast later if you want."""
    recent = df[df.index > df.index[-1] - pd.Timedelta(days=days)]
    prof = recent.groupby(recent.index.hour)[["temp", "hum", "light"]].mean()
    return prof.reindex(range(24)).interpolate(limit_direction="both")


def recommend(model, current_soil, profile, now, threshold=THRESHOLD, hours=24, live=None):
    soil = current_soil
    plan = []
    for k in range(hours):
        t = now.floor("h") + pd.Timedelta(hours=k)
        # k = 0 (right now): use the LIVE sensor values; later hours use the typical profile
        p = pd.Series(live) if (live and k == 0) else profile.loc[t.hour]
        x = pd.DataFrame([{
            "temp": p.temp, "hum": p.hum, "light": p.light, "soil": soil,
            "temp_1h": p.temp, "light_1h": p.light,
            "hour_sin": np.sin(2 * np.pi * t.hour / 24),
            "hour_cos": np.cos(2 * np.pi * t.hour / 24),
        }])[FEATURES]
        drop = max(float(model.predict(x)[0]), 0.0)
        plan.append({"time": t, "soil_before": soil, "drop_per_h": drop})
        soil -= drop
    plan = pd.DataFrame(plan)

    dry = plan[plan["soil_before"] - plan["drop_per_h"] < threshold]
    if dry.empty:
        print(f"Soil stays above {threshold}% for the next {hours} h. No watering needed.")
        return plan

    deadline = dry.index[0]
    window = plan.loc[:deadline]            # from now until the soil gets too dry
    best = window.loc[window["drop_per_h"].idxmin()]

    print(f"Soil now: {current_soil:.0f}%  ->  reaches {threshold}% around "
          f"{plan.loc[deadline, 'time']:%a %H:%M}")
    print(f"Best time to water: {best['time']:%a %H:%M} "
          f"(soil drying {best['drop_per_h']:.2f} %/h, lowest in the window)")
    return plan


# --------------------------------------------------------------------------
if __name__ == "__main__":
    raw = pd.read_csv(CSV_PATH) if os.path.exists(CSV_PATH) else make_synthetic()
    if not os.path.exists(CSV_PATH):
        print("sensor_log.csv not found, using synthetic data.\n")

    df = prepare(raw)
    model = train(df)

    current = float(sys.argv[1]) if len(sys.argv) > 1 else df["soil"].dropna().iloc[-1]
    print()
    recommend(model, current, hourly_profile(df), df.index[-1])
