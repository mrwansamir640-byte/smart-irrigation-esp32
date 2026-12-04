// Upload this FIRST to check that every sensor works (no Wi-Fi, no Blynk).
// Open Serial Monitor at 115200 baud.
#include <DHT.h>
DHT dht(4, DHT11);          // DHT11 data pin -> GPIO 4

void setup() {
  Serial.begin(115200);
  dht.begin();
}

void loop() {
  Serial.printf("temp=%.1f  hum=%.0f  ldr_raw=%d  tds_raw=%d  soil_raw=%d\n",
                dht.readTemperature(), dht.readHumidity(),
                analogRead(34),   // LDR
                analogRead(35),   // TDS
                analogRead(32));  // soil moisture
  delay(2000);
}
