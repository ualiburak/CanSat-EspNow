// =====================================================================
//  config.h  -  Takima ozel ayarlar. Kartlari degistirdiginizde SADECE
//  bu dosyayi duzenlemeniz yeterli olmali.
// =====================================================================
#pragma once
#include <Arduino.h>

// ---------------------------------------------------------------------
// Takim numarasi (yarisma atayacak). Telemetride "1000P" gibi gorunur.
// ---------------------------------------------------------------------
#define TEAM_ID 1000

// ---------------------------------------------------------------------
// Wi-Fi kanali (X2). Yarisma her takima bir kanal atayacak.
// ESP-NOW'da haberlesen IKI TARAF DA AYNI KANALDA olmak ZORUNDA.
// 2.4 GHz'de 1, 6, 11 birbiriyle cakismayan kanallardir; testte 6 iyi.
// ---------------------------------------------------------------------
#define WIFI_CHANNEL 6

// ---------------------------------------------------------------------
// MAC adresleri. "mac_finder" ortamini her karta yukleyip ogrenin.
// X3: Uydu ve konteyner, PEER olarak yer istasyonunun MAC'ini kullanir.
// X6: Yayin (broadcast, FF:FF:FF:FF:FF:FF) adresi YASAK.
// ---------------------------------------------------------------------
static const uint8_t GROUND_STATION_MAC[6] = {0xA8, 0x03, 0x2A, 0x61, 0x7F, 0xBC};
static const uint8_t POCKETQUBE_MAC[6]     = {0x24, 0x0A, 0xC4, 0xDC, 0x7C, 0x0C};
// Konteyner karti (COM8, ESP32-D0WD-V3). Kart yoksa 6 sifir yazin: yer istasyonu onu atlar.
static const uint8_t CONTAINER_MAC[6]      = {0xB4, 0xBF, 0xE9, 0x0F, 0x41, 0x6C};

// ---------------------------------------------------------------------
// Bu derlenen kart kim? Rol derleme ortamindan gelir:
//   pio run -e satellite  -> 'P' (PocketQube)
//   pio run -e container  -> 'C' (Container; platformio.ini'de -D ROLE_CONTAINER)
// Kod ayni, sadece kimlik farkli.
// ---------------------------------------------------------------------
#ifdef ROLE_CONTAINER
  #define DEVICE_ROLE 'C'   // Container
#else
  #define DEVICE_ROLE 'P'   // PocketQube
#endif

// ---------------------------------------------------------------------
// Zamanlama
// ---------------------------------------------------------------------
#define TELEMETRY_PERIOD_MS 250   // 4 Hz (PQ24 / CTR23)

// ---------------------------------------------------------------------
// I2C pinleri (ESP32-WROOM klasik varsayilanlari)
// ESP32-S3'e gecince yol haritasindaki gibi 8/9 ve 17/18 olacak.
// ---------------------------------------------------------------------
#define I2C_SDA_PIN 21
#define I2C_SCL_PIN 22
#define I2C_FREQ_HZ 400000        // 400 kHz "fast mode"

// ---------------------------------------------------------------------
// Manyetometre sert demir (hard-iron) kalibrasyon ofsetleri, mG cinsinden.
// Kalibrasyon yapana kadar 0 kalsin (rehberde nasil yapilacagi var).
// ---------------------------------------------------------------------
#define MAG_OFFSET_X_MG 0.0f
#define MAG_OFFSET_Y_MG 0.0f
#define MAG_OFFSET_Z_MG 0.0f
