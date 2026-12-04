# Smart Irrigation with an ESP32 and a Small ML Model

An ESP32 irrigation prototype that reads air temperature, humidity, light, soil moisture and water salinity (TDS), shows them in the Blynk app, predicts how fast the soil is drying, and tells you the **best hour to water**. You can water by hand from the app, or switch on an automatic mode where the ESP32 runs a pump by itself (with safety limits). A lookup table also suggests which crops tolerate the measured water salinity.

> **Status: working prototype, trained on simulated data.**
> No real sensor logs were collected, so the model learned from a simulator. The whole pipeline works, but the watering advice has **not** been validated on a real plant. Keep automatic mode off until you retrain on real readings.

## How it works

```
Sensors (DHT11, LDR, TDS, soil)
        |
      ESP32 -- runs the model, decides --> relay --> water pump
        |
   Wi-Fi / Blynk cloud <--> phone app and web dashboard
```

1. The ESP32 reads the sensors every few minutes and sends the values to Blynk.
2. A small model predicts the **soil drying rate** (soil % lost in the next hour) from temperature, humidity, light and soil moisture.
3. The ESP32 simulates the next 24 hours (the current hour uses live readings, later hours use a typical day), finds when the soil would fall below 30 %, and picks the hour with the lowest drying rate before that.
4. The advice appears in the app. In manual mode you get a notification. In auto mode the ESP32 also starts the pump.

The model runs **on the ESP32** itself. Python is only used to train it and export it as C code (`drying_model.h`).

## Hardware

| Part | ESP32 pin |
|---|---|
| DHT11 (temperature, humidity) | GPIO 4 |
| LDR + 10k resistor (light) | GPIO 34 |
| TDS sensor (probe in the water tank) | GPIO 35 |
| Soil moisture sensor (capacitive recommended) | GPIO 32 |
| 1-channel 5V relay module (IN) | GPIO 26 |

Sensors run on 3.3V and the relay on VIN (5V). The analog sensors use ADC1 pins, which keep working while Wi-Fi is on.

**Pump wiring:** the relay is a switch in the pump's positive wire. Pump supply `+` to **COM**, **NO** to pump `+`, pump `-` straight to the supply `-`. Leave NC empty. Power the pump from its **own low-voltage supply**, never from an ESP32 pin.

The relay module used here is active-LOW and stays on when driven with only 3.3V, so the firmware pulls the pin low to switch on and releases it to switch off (`RELAY_ACTIVE_LOW` and `RELAY_OPEN_DRAIN` at the top of the sketch).

## Blynk setup

Create a template (ESP32, Wi-Fi) with these datastreams, a dashboard, and an event with the code `water_now` (notifications on):

| Pin | Name | Type |
|---|---|---|
| V0 | Temperature | Double |
| V1 | Humidity | Double |
| V2 | Brightness | Integer 0-100 |
| V3 | Soil moisture | Integer 0-100 |
| V4 | TDS | Double (ppm) |
| V5 | Advice | String |
| V6 | Automation control | Integer 0-1 |
| V7 | Pump | Integer 0-1 (button) |
| V8 | Crops | String |

## Quick start

1. Install the Arduino IDE, the **esp32 by Espressif** board package, and the libraries **Blynk** and **DHT sensor library** (Adafruit, with Adafruit Unified Sensor).
2. Wire the sensors and upload `arduino/sensor_test/` to check the readings. Note the raw soil values in dry air and in water.
3. Open `arduino/esp32_smart_irrigation_ai/esp32_smart_irrigation_ai.ino` (keep `drying_model.h` in the same folder) and fill in:
   - your Blynk template ID, name and token,
   - your Wi-Fi name and password (2.4 GHz only),
   - `SOIL_DRY` and `SOIL_WET` from step 2.
4. Upload, open the Serial Monitor at 115200 baud, and check the Blynk dashboard.
5. Test the relay with the pump in a cup of water before connecting a plant.

**Never commit your real Blynk token or Wi-Fi password.** The sketches contain placeholders; keep them that way in the repository.

## Sketches

| Folder | Purpose |
|---|---|
| `arduino/sensor_test` | Prints raw sensor values (no Wi-Fi) |
| `arduino/sensor_test_blynk` | Same, and sends values to Blynk |
| `arduino/esp32_smart_irrigation` | Sensors, Blynk and pump, no model (use it to collect data) |
| `arduino/esp32_smart_irrigation_ai` | Full system with the **simple linear model** (default) |
| `arduino/esp32_smart_irrigation_ai_random_forest` | Same system with a 20-tree random forest |

## Python

```
pip install -r requirements.txt
cd python
python simple_model.py        # trains the simple model and writes drying_model.h
```

| File | Purpose |
|---|---|
| `simple_model.py` | Linear regression: `drop = a + b*temp + c*hum + d*light + e*soil`. Writes `drying_model.h` |
| `export_to_esp32.py` | Trains a small random forest and exports it as C code |
| `best_time_to_water.py` | Data preparation, training and recommendation helpers |
| `log_data.py` | Saves your Blynk readings to `sensor_log.csv` every 5 minutes |
| `deploy.py` | Optional: run the model on a computer instead of the ESP32 |
| `make_sensor_log.py` | Generates the simulated `sensor_log.csv` |
| `simple_model_sensor_log.ipynb` | Notebook for the simple model on `sensor_log.csv` |
| `smart_irrigation_model.ipynb` | Notebook for the random forest version |

`python/sensor_log.csv` is **simulated** data (30 days with sensor noise, cloudy days and twice-daily manual watering). To use real data, delete it, run `log_data.py` for a couple of weeks, then train again and copy the new `drying_model.h` next to the sketch.

## Results (simulated data only)

Mean absolute error in soil % per hour, time-ordered cross-validation (lower is better):

| Model | Error | Baseline (always guess the average) |
|---|---|---|
| Linear regression (default) | 0.494 | 0.662 |
| Small random forest (20 trees) | 0.501 | 0.662 |
| Full random forest | 0.513 | 0.662 |

These numbers show that the models learn the simulator. They do not measure accuracy on a real plant.

## Safety features

- The pump stops by itself after `PUMP_SECONDS` (10 s by default).
- It refuses to run when the soil is already at 80 % or wetter.
- Auto mode needs a 6-hour cooldown, water below the `MAX_TDS` limit, and a free pump.
- The pump button stops it immediately, and manual control always works.
- Use low-voltage power only and keep the electronics away from water.

## Limitations

- Trained on simulated data, not validated on a real plant, soil or pot.
- DHT11 accuracy is limited (about plus or minus 2 C and 5 % humidity).
- Resistive soil sensors corrode and respond to salinity. Soil moisture is relative to your calibration.
- The TDS formula is approximate and needs calibration.
- The crop table (based on FAO Irrigation and Drainage Paper 29, entered from memory) is generic. Check the values before relying on them.
- The forecast uses a typical day, not a weather forecast.
- No tank level sensor, so the pump could run dry.

## Roadmap

- Collect real data and retrain.
- Capacitive soil sensor and a waterproof temperature probe for TDS compensation.
- Tank level sensor.
- Weather forecast input.
- Save the learned profile in flash and update the model over the air.

## License

MIT, see `LICENSE`. Replace `[your name]` in the license file.
