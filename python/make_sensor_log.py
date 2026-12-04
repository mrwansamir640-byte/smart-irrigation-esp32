"""
Generates sensor_log.csv in the exact format of your ESP32 setup.

THIS IS SYNTHETIC DATA for testing your pipeline and dashboard.
Replace it with your real readings as soon as you have them.

Columns: timestamp, temp (DHT11 °C), hum (DHT11 %), light (LDR %),
         soil (soil sensor %), tds (water ppm), watered (1 = you watered)
"""
import numpy as np
import pandas as pd

rng = np.random.default_rng(7)
DAYS = 30
idx = pd.date_range("2026-10-01", periods=DAYS * 288, freq="5min")   # 5-min readings
n = len(idx)
hour = idx.hour + idx.minute / 60
day = (idx - idx[0]).days

# Daily weather: some days hotter, some cloudy
day_temp_offset = rng.normal(0, 3, DAYS)[day]
cloud = rng.uniform(0.35, 1.0, DAYS)[day]

temp = 25 + 7 * np.sin((hour - 9) / 24 * 2 * np.pi) + day_temp_offset + rng.normal(0, 0.4, n)
hum = np.clip(62 - 1.6 * (temp - 25) + rng.normal(0, 3, n), 20, 95)
light = np.clip(100 * np.sin((hour - 6) / 12 * np.pi), 0, 100) * cloud
light = np.clip(light + rng.normal(0, 3, n), 0, 100)

# Water TDS: stable with slow drift (tank refills change it a bit)
tds = 380 + np.cumsum(rng.normal(0, 0.6, n)) + 25 * np.sin(day / 6)
tds = np.clip(tds, 250, 600)

# Soil: dries faster when hot, bright and dry air. You water by hand twice a day max.
soil = np.empty(n)
watered = np.zeros(n, dtype=int)
s = 70.0
for i in range(n):
    rate_h = 0.15 + 0.045 * max(temp[i] - 15, 0) + 0.014 * light[i] + 0.006 * (60 - hum[i])
    rate_h *= 0.6 + s / 150                        # slower when already dry
    s -= max(rate_h, 0.05) / 12 + rng.normal(0, 0.02)
    t = idx[i]
    if t.minute == 0 and t.hour in (7, 18) and s < 38:   # you check twice a day
        s = min(s + rng.uniform(30, 42), 85)
        watered[i] = 1
    soil[i] = s

# Sensor imperfections
temp_dht = np.round(temp)                          # DHT11: 1 °C steps
hum_dht = np.round(hum)                            # DHT11: 1 % steps
soil_read = np.clip(soil + rng.normal(0, 0.6, n), 0, 100)

df = pd.DataFrame({
    "timestamp": idx,
    "temp": temp_dht,
    "hum": hum_dht,
    "light": light.round(1),
    "soil": soil_read.round(1),
    "tds": tds.round(0),
    "watered": watered,
})

# Simulate Wi-Fi dropouts: remove a few short chunks
for _ in range(6):
    start = rng.integers(0, n - 30)
    df = df.drop(df.index[start:start + rng.integers(3, 25)], errors="ignore")

df.to_csv("sensor_log.csv", index=False)
print(f"Wrote sensor_log.csv: {len(df)} rows, {df.watered.sum()} watering events")
