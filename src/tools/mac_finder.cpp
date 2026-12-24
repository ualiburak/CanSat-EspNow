// =====================================================================
//  mac_finder.cpp  -  Kartin MAC adresini her 2 saniyede bir yazdirir.
//  Kullanim:  pio run -e mac_finder -t upload -t monitor
//  Cikan satiri config.h'ye kopyala.
// =====================================================================
#include <Arduino.h>
#include <esp_mac.h>

void setup() {
  Serial.begin(115200);
  delay(500);
}

void loop() {
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  Serial.printf("MAC: %02X:%02X:%02X:%02X:%02X:%02X   ->   {0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X}\n",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  delay(2000);
}
