#include <Arduino.h>
#include <WiFi.h>

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_AP);
  WiFi.softAP("ESP32-TEST-OK", "12345678");
}

void loop() {
  Serial.printf("Chip: %s | Flash: %d MB | PSRAM: %d bytes\n",
                ESP.getChipModel(),
                ESP.getFlashChipSize() / (1024 * 1024),
                ESP.getPsramSize());
  delay(2000);
}
