// Smart irrigation with the AI model running ON the ESP32.
// Needs drying_model.h (made by export_to_esp32.py) in the SAME folder as this file.
//
// MANUAL mode (V6 off): shows the best watering time in the app (V5) and sends a notification.
// AUTO mode   (V6 on) : same, and the ESP32 also starts the pump by itself.
//
// 1) Paste your 3 Blynk lines   2) Fill in Wi-Fi   3) Calibrate soil   4) Upload

#define BLYNK_TEMPLATE_ID   "PASTE_FROM_BLYNK"
#define BLYNK_TEMPLATE_NAME "PASTE_FROM_BLYNK"
#define BLYNK_AUTH_TOKEN    "PASTE_FROM_BLYNK"

#include <WiFi.h>
#include <BlynkSimpleEsp32.h>
#include <DHT.h>
#include <time.h>
#include "drying_model.h"

char ssid[] = "YOUR_WIFI_NAME";
char pass[] = "YOUR_WIFI_PASSWORD";

// ---- Pins (ADC1, so they work with Wi-Fi on) ----
#define DHT_PIN   4
#define LDR_PIN   34
#define TDS_PIN   35
#define SOIL_PIN  32
#define PUMP_PIN  26

// Relay settings (most blue 1-channel modules like HW-307 are ACTIVE-LOW: ON when the pin is LOW).
// Check: upload with the pump disconnected. The GREEN relay LED must be OFF at boot.
const bool RELAY_ACTIVE_LOW = true;   // if the relay is ON at boot and stays on, try false
// Many modules stay ON when driven with only 3.3V "HIGH". With this true, the ESP32 releases the
// pin to turn the relay OFF (the module pulls it up to 5V) and pulls it LOW to turn it ON.
const bool RELAY_OPEN_DRAIN = true;

void relayWrite(bool on) {
  if (RELAY_ACTIVE_LOW && RELAY_OPEN_DRAIN) {
    if (on) { pinMode(PUMP_PIN, OUTPUT); digitalWrite(PUMP_PIN, LOW); }
    else    { pinMode(PUMP_PIN, INPUT); }
  } else {
    pinMode(PUMP_PIN, OUTPUT);
    digitalWrite(PUMP_PIN, (on == RELAY_ACTIVE_LOW) ? LOW : HIGH);
  }
}

// ---- Settings ----
const long  SEND_INTERVAL_MS = 300000L;  // 5 min. Use 10000L while testing.
const int   SOIL_DRY = 3200;             // raw reading in dry air -> CALIBRATE
const int   SOIL_WET = 1400;             // raw reading in water   -> CALIBRATE
const float SOIL_THRESHOLD = 30;         // water when soil would drop below this (%)
const float VERY_DRY = SOIL_THRESHOLD - 5;   // auto mode waters right away below this
const float MAX_TDS = 1000;              // auto mode refuses saltier water (ppm) -> set for your plant
const unsigned long COOLDOWN_MS = 6UL * 3600UL * 1000UL;   // min time between auto waterings
#define PUMP_SECONDS 10                  // length of each watering
#define SOIL_MAX_STOP 80                 // never pump if soil is already this wet
const float PROFILE_ALPHA = 0.01;        // how fast the hourly profile adapts to your real readings
// Cairo time (UTC+2, summer time on). Change for other places.
const char* TZ_INFO = "EET-2EEST,M4.5.5/0,M10.5.4/24";

DHT dht(DHT_PIN, DHT11);
BlynkTimer timer;

bool pumpOn = false;
bool autoMode = false;
bool everWatered = false;
unsigned long lastWaterMs = 0;
int lastSoilPct = 0;
int lastNotifyHour = -1;

// ---------------------------------------------------------------- sensors
float readTDS(float tempC) {
  float v = analogRead(TDS_PIN) * 3.3 / 4095.0;
  v /= (1.0 + 0.02 * (tempC - 25.0));
  return (133.42 * v * v * v - 255.86 * v * v + 857.39 * v) * 0.5;   // ppm
}

// ---------------------------------------------------------------- pump
void stopPump() {
  relayWrite(false);
  pumpOn = false;
  Blynk.virtualWrite(V7, 0);
}

void startPump() {
  if (pumpOn || lastSoilPct >= SOIL_MAX_STOP) {
    Blynk.virtualWrite(V7, 0);
    return;
  }
  relayWrite(true);
  pumpOn = true;
  everWatered = true;
  lastWaterMs = millis();
  Blynk.virtualWrite(V7, 1);
  timer.setTimeout(PUMP_SECONDS * 1000L, stopPump);   // auto-stop = safety
}

BLYNK_WRITE(V7) {                   // manual pump button
  if (param.asInt() == 1) startPump();
  else if (pumpOn) stopPump();      // button off / released = stop right away
}

BLYNK_WRITE(V6) {                   // auto mode switch
  autoMode = param.asInt() == 1;
}

BLYNK_CONNECTED() {
  Blynk.syncVirtual(V6);
}

// ---------------------------------------------------------------- the AI part
void planAndAct(float temp, float hum, int light, int soil, float tds) {
  struct tm ti;
  if (!getLocalTime(&ti, 100)) {    // clock not synced yet
    Serial.println("Waiting for time...");
    return;
  }
  int h0 = ti.tm_hour;

  // Slowly adapt the hourly profile to your real conditions
  profTemp[h0]  += PROFILE_ALPHA * (temp  - profTemp[h0]);
  profHum[h0]   += PROFILE_ALPHA * (hum   - profHum[h0]);
  profLight[h0] += PROFILE_ALPHA * (light - profLight[h0]);

  // Simulate the next 24 hours of soil drying
  float drop[24];
  float s = soil;
  int deadline = -1;
  for (int k = 0; k < 24; k++) {
    int h = (h0 + k) % 24;
    // Right now (k = 0) use the LIVE sensor values; later hours use the typical profile
    float cT = (k == 0) ? temp : profTemp[h];
    float cH = (k == 0) ? hum : profHum[h];
    float cL = (k == 0) ? (float)light : profLight[h];
    float x[8] = {cT, cH, cL, s, cT, cL,
                  sinf(2 * PI * h / 24.0f), cosf(2 * PI * h / 24.0f)};
    float d = predictDrop(x);
    if (d < 0) d = 0;
    drop[k] = d;
    if (deadline < 0 && s - d < SOIL_THRESHOLD) deadline = k;
    s -= d;
  }

  if (deadline < 0) {
    Blynk.virtualWrite(V5, "No watering needed in the next 24 h");
    return;
  }

  // Best hour = lowest drying rate between now and the deadline
  int bestK = 0;
  for (int k = 1; k <= deadline; k++) {
    if (drop[k] < drop[bestK]) bestK = k;
  }
  int bestHour = (h0 + bestK) % 24;

  char msg[64];
  if (bestK == 0) snprintf(msg, sizeof(msg), "Water now (best time)");
  else snprintf(msg, sizeof(msg), "Best time to water: %02d:00 (in %d h)", bestHour, bestK);
  Blynk.virtualWrite(V5, msg);
  Serial.println(msg);

  // MANUAL: one notification when the best hour arrives
  if (bestK == 0 && lastNotifyHour != h0) {
    Blynk.logEvent("water_now", "Best time to water your plant is now");
    lastNotifyHour = h0;
  }

  // AUTO: start the pump
  bool cooledDown = !everWatered || (millis() - lastWaterMs > COOLDOWN_MS);
  if (autoMode && !pumpOn && cooledDown && tds <= MAX_TDS &&
      (bestK == 0 || soil < VERY_DRY)) {
    startPump();
    Blynk.virtualWrite(V5, "Auto-watering started");
  }
}

// ---------------------------------------------------------------- main loop
// ---------------------------------------------------------------- crop advice from water TDS
// Max water TDS (ppm, on this sensor's scale) for ~100% yield. Based on FAO Paper 29
// salt-tolerance values (ECw in dS/m x 500). Sorted from most sensitive to most tolerant.
// Check them for your own plants, and edit/add crops freely (keep the order ascending).
struct Crop { const char* name; int maxTds; };
const Crop CROPS[] = {
  {"Strawberry", 350}, {"Bean", 350}, {"Carrot", 350}, {"Onion", 400},
  {"Lettuce", 450}, {"Pepper", 500}, {"Corn", 550}, {"Potato", 550},
  {"Cabbage", 600}, {"Spinach", 650}, {"Cucumber", 850}, {"Tomato", 850},
  {"Broccoli", 950}, {"Date palm", 1350}, {"Zucchini", 1550},
  {"Wheat", 2000}, {"Barley", 2650}
};
const int N_CROPS = sizeof(CROPS) / sizeof(CROPS[0]);

// Lists up to 4 crops that tolerate this water, closest match first
void cropList(float tds, char* out, size_t len) {
  int n = snprintf(out, len, "TDS %.0f ppm. Good for: ", tds);
  int count = 0;
  for (int i = 0; i < N_CROPS && count < 4; i++) {
    if (CROPS[i].maxTds >= tds) {
      n += snprintf(out + n, len - n, "%s%s", count ? ", " : "", CROPS[i].name);
      count++;
    }
  }
  if (count == 0) snprintf(out, len, "TDS %.0f ppm: too salty for all listed crops", tds);
}

void cropAdvice(float tds) {
  char msg[128];
  cropList(tds, msg, sizeof(msg));
  Blynk.virtualWrite(V8, msg);       // string datastream V8 "crops"
  Serial.println(msg);
}

void sendData() {
  float temp = dht.readTemperature();
  float hum  = dht.readHumidity();
  if (isnan(temp) || isnan(hum)) {
    Serial.println("DHT11 read failed");
    return;
  }

  int lightPct = map(analogRead(LDR_PIN), 0, 4095, 0, 100);
  int soilPct  = constrain(map(analogRead(SOIL_PIN), SOIL_DRY, SOIL_WET, 0, 100), 0, 100);
  float tds    = readTDS(temp);
  lastSoilPct  = soilPct;

  Blynk.virtualWrite(V0, temp);
  Blynk.virtualWrite(V1, hum);
  Blynk.virtualWrite(V2, lightPct);
  Blynk.virtualWrite(V3, soilPct);
  Blynk.virtualWrite(V4, tds);
  cropAdvice(tds);

  Serial.printf("temp=%.1f hum=%.0f light=%d soil=%d tds=%.0f\n",
                temp, hum, lightPct, soilPct, tds);

  planAndAct(temp, hum, lightPct, soilPct, tds);
}

void setup() {
  Serial.begin(115200);
  relayWrite(false);   // sets the pin mode too
  dht.begin();
  Blynk.begin(BLYNK_AUTH_TOKEN, ssid, pass);
  configTzTime(TZ_INFO, "pool.ntp.org", "time.google.com");   // clock for hour of day
  timer.setTimeout(8000L, sendData);
  timer.setInterval(SEND_INTERVAL_MS, sendData);
}

void loop() {
  Blynk.run();
  timer.run();
}
