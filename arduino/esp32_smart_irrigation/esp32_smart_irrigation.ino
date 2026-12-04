// Smart irrigation: ESP32 + DHT11 + LDR + TDS + soil moisture + relay pump + Blynk
// 1) Paste your 3 Blynk lines below   2) Fill in Wi-Fi   3) Upload

#define BLYNK_TEMPLATE_ID   "PASTE_FROM_BLYNK"
#define BLYNK_TEMPLATE_NAME "PASTE_FROM_BLYNK"
#define BLYNK_AUTH_TOKEN    "PASTE_FROM_BLYNK"

#include <WiFi.h>
#include <BlynkSimpleEsp32.h>
#include <DHT.h>

char ssid[] = "YOUR_WIFI_NAME";
char pass[] = "YOUR_WIFI_PASSWORD";

// ---- Pins (all ADC1, so they work with Wi-Fi on) ----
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
const long SEND_INTERVAL_MS = 300000L;   // 5 min. Use 10000L (10 s) while testing.
const int SOIL_DRY = 3200;               // raw reading in dry air  -> CALIBRATE
const int SOIL_WET = 1400;               // raw reading in water    -> CALIBRATE
#define PUMP_SECONDS 10                  // how long each watering runs
#define SOIL_MAX_STOP 80                 // never pump if soil is already this wet

DHT dht(DHT_PIN, DHT11);
BlynkTimer timer;

bool pumpOn = false;
int lastSoilPct = 0;

float readTDS(float tempC) {
  float v = analogRead(TDS_PIN) * 3.3 / 4095.0;
  v /= (1.0 + 0.02 * (tempC - 25.0));                        // temperature compensation
  return (133.42 * v * v * v - 255.86 * v * v + 857.39 * v) * 0.5;   // ppm
}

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
}

void stopPump() {
  relayWrite(false);
  pumpOn = false;
  Blynk.virtualWrite(V7, 0);
}

// Pump command from deploy.py or from the V7 button in the app
BLYNK_WRITE(V7) {
  if (param.asInt() == 1 && !pumpOn && lastSoilPct < SOIL_MAX_STOP) {
    relayWrite(true);
    pumpOn = true;
    timer.setTimeout(PUMP_SECONDS * 1000L, stopPump);   // auto-stop = safety
  } else if (param.asInt() == 1) {
    Blynk.virtualWrite(V7, 0);     // refused: reset the button
  } else if (pumpOn) {
    stopPump();                    // button off / released = stop right away
  }
}

void setup() {
  Serial.begin(115200);
  relayWrite(false);   // sets the pin mode too
  dht.begin();
  Blynk.begin(BLYNK_AUTH_TOKEN, ssid, pass);
  timer.setTimeout(3000L, sendData);              // first reading right after start
  timer.setInterval(SEND_INTERVAL_MS, sendData);
}

void loop() {
  Blynk.run();
  timer.run();
}
