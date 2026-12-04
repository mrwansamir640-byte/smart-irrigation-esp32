"""
PYTHON-LIVE MODE: the model runs on your computer, the ESP32 only sends sensor data.

Flow:  ESP32 (esp32_smart_irrigation.ino) -> Blynk cloud -> THIS SCRIPT reads the live
       sensor values -> model predicts -> best watering time is sent back to the app (V5)
       (and in AUTO mode the pump command is sent on V7).

Do NOT use this together with esp32_smart_irrigation_ai.ino (that one runs the model on the ESP32).
The computer must stay on while this runs.

Blynk pins: V0 temp, V1 hum, V2 light, V3 soil, V4 TDS, V5 advice, V6 auto switch, V7 pump.
Works with fake data: if sensor_log.csv is missing it trains on synthetic data.
Install: pip install requests pandas scikit-learn joblib numpy
"""
import os
import time

import joblib
import pandas as pd
import requests

from best_time_to_water import (THRESHOLD, hourly_profile, make_synthetic,
                                prepare, recommend, train)

TOKEN = "YOUR_BLYNK_AUTH_TOKEN"
BASE = "https://blynk.cloud/external/api"

MAX_TDS = 1000            # don't auto-water if the water is saltier than your plant tolerates
VERY_DRY = THRESHOLD - 5  # in auto mode, water right away below this, whatever the hour
COOLDOWN_H = 6            # minimum hours between waterings
CHECK_MIN = 10

# Model: trained on sensor_log.csv, or on synthetic (fake) data if that file doesn't exist
raw = pd.read_csv("sensor_log.csv") if os.path.exists("sensor_log.csv") else make_synthetic()
df = prepare(raw)
model = joblib.load("drying_model.joblib") if os.path.exists("drying_model.joblib") else train(df)
profile = hourly_profile(df)

last_watered = None
last_notified_hour = None


def get(pin):
    r = requests.get(f"{BASE}/get", params={"token": TOKEN, pin: ""}, timeout=10)
    return float(r.text.strip('[]"'))


def update(pin, value):
    requests.get(f"{BASE}/update", params={"token": TOKEN, pin: value}, timeout=10)


def notify(text):
    requests.get(f"{BASE}/logEvent",
                 params={"token": TOKEN, "code": "water_now", "description": text}, timeout=10)


while True:
    try:
        now = pd.Timestamp.now()
        # LIVE inputs from the ESP32 sensors
        live = {"temp": get("v0"), "hum": get("v1"), "light": get("v2")}
        soil, tds, auto = get("v3"), get("v4"), get("v6") == 1

        plan = recommend(model, soil, profile, now, THRESHOLD, live=live)
        dry = plan[plan["soil_before"] - plan["drop_per_h"] < THRESHOLD]

        if dry.empty:
            update("v5", "No watering needed in the next 24 h")
        else:
            window = plan.loc[:dry.index[0]]
            best = window.loc[window["drop_per_h"].idxmin()]
            update("v5", f"Best time to water: {best['time']:%a %H:%M}")

            in_best_hour = now.floor("h") == best["time"]
            cooled_down = last_watered is None or (now - last_watered) > pd.Timedelta(hours=COOLDOWN_H)

            if in_best_hour and last_notified_hour != now.floor("h"):
                notify("Best time to water your plant is now")
                last_notified_hour = now.floor("h")

            if auto and cooled_down and tds <= MAX_TDS and (in_best_hour or soil < VERY_DRY):
                update("v7", 1)
                last_watered = now
                update("v5", f"Auto-watered at {now:%H:%M}")
    except Exception as e:
        print("Error:", e)
    time.sleep(CHECK_MIN * 60)
