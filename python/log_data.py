"""
Saves your sensor readings from Blynk into sensor_log.csv every 5 minutes.
Run it on the same computer as deploy.py and leave it running 24/7.
Needs: pip install requests
"""
import csv
import os
import time
from datetime import datetime

import requests

TOKEN = "YOUR_BLYNK_AUTH_TOKEN"
BASE = "https://blynk.cloud/external/api"
FILE = "sensor_log.csv"
PINS = {"temp": "v0", "hum": "v1", "light": "v2", "soil": "v3", "tds": "v4"}


def get(pin):
    r = requests.get(f"{BASE}/get", params={"token": TOKEN, pin: ""}, timeout=10)
    r.raise_for_status()
    return float(r.text.strip('[]"'))


def esp32_online():
    r = requests.get(f"{BASE}/isHardwareConnected", params={"token": TOKEN}, timeout=10)
    return r.text.strip().lower() == "true"


while True:
    try:
        if esp32_online():     # skip when the ESP32 is offline (avoids repeated old values)
            row = [get(p) for p in PINS.values()]
            need_header = not os.path.exists(FILE) or os.path.getsize(FILE) == 0
            with open(FILE, "a", newline="") as f:
                w = csv.writer(f)
                if need_header:
                    w.writerow(["timestamp", *PINS.keys()])
                w.writerow([datetime.now().strftime("%Y-%m-%d %H:%M:%S"), *row])
    except Exception as e:
        print("Error:", e)
    time.sleep(300)
