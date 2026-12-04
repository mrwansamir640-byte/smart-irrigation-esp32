// Sensor test + Blynk: prints RAW values in the Serial Monitor (for calibration)
// and sends the converted values to Blynk so you can see them in the app.
// No pump, no AI. Datastreams used: V0 temp, V1 hum, V2 light, V3 soil, V4 tds.

#define BLYNK_TEMPLATE_ID   "PASTE_FROM_BLYNK"
#define BLYNK_TEMPLATE_NAME "PASTE_FROM_BLYNK"
#define BLYNK_AUTH_TOKEN    "PASTE_FROM_BLYNK"

#include <WiFi.h>
#include <BlynkSimpleEsp32.h>
#include <DHT.h>

char ssid[] = "YOUR_WIFI_NAME";
char pass[] = "YOUR_WIFI_PASSWORD";

#define DHT_PIN   4
#define LDR_PIN   34
#define TDS_PIN   35
#define SOIL_PIN  32

const int SOIL_DRY = 3200;   // raw reading in dry air -> change after calibration
const int SOIL_WET = 1400;   // raw reading in water   -> change after calibration

DHT dht(DHT_PIN, DHT11);
BlynkTimer timer;

float readTDS(float tempC) {
  float v = analogRead(TDS_PIN) * 3.3 / 4095.0;
  v /= (1.0 + 0.02 * (tempC - 25.0));
  return (133.42 * v * v * v - 255.86 * v * v + 857.39 * v) * 0.5;   // ppm
}

void sendData() {
  float temp = dht.readTemperature();
  float hum  = dht.readHumidity();
  bool dhtOk = !(isnan(temp) || isnan(hum));

  int ldrRaw  = analogRead(LDR_PIN);
  int tdsRaw  = analogRead(TDS_PIN);
  int soilRaw = analogRead(SOIL_PIN);

  int lightPct = map(ldrRaw, 0, 4095, 0, 100);
  int soilPct  = constrain(map(soilRaw, SOIL_DRY, SOIL_WET, 0, 100), 0, 100);
  float tds    = readTDS(dhtOk ? temp : 25.0);

  Serial.printf("RAW ldr=%d tds=%d soil=%d | temp=%.1f hum=%.0f | light=%d%% soil=%d%% tds=%.0f ppm\n",
                ldrRaw, tdsRaw, soilRaw, dhtOk ? temp : -1, dhtOk ? hum : -1,
                lightPct, soilPct, tds);
  if (!dhtOk) Serial.println("DHT11 read failed (check wiring on GPIO 4)");

  if (dhtOk) {
    Blynk.virtualWrite(V0, temp);
    Blynk.virtualWrite(V1, hum);
  }
  Blynk.virtualWrite(V2, lightPct);
  Blynk.virtualWrite(V3, soilPct);
  Blynk.virtualWrite(V4, tds);
}

void setup() {
  Serial.begin(115200);
  dht.begin();
  Blynk.begin(BLYNK_AUTH_TOKEN, ssid, pass);
  timer.setInterval(5000L, sendData);   // every 5 seconds
}

void loop() {
  Blynk.run();
  timer.run();
}
