// =====================================================================
//  espnow_link.h  -  Uydu ve yer istasyonunun ORTAK kullandigi
//  ESP-NOW yardimci fonksiyonlari.
// =====================================================================
#pragma once
#include <Arduino.h>
#include <esp_now.h>
#include "protocol.h"

// Wi-Fi'yi ESP-NOW icin hazirlar, kanali ayarlar, ESP-NOW'u baslatir.
// Basarisiz olursa false doner.
bool espnowBegin(uint8_t channel);

// Listeye bir peer (konusulacak karsi taraf) ekler. Yayin adresini reddeder (X6).
bool espnowAddPeer(const uint8_t mac[6], uint8_t channel);

// Paket basligini doldurur.
void fillHeader(PacketHeader &h, MsgType type, char source);

// Gelen bir paketin basligi bizim takima ve bu surume mi ait?
bool headerIsValid(const PacketHeader &h, MsgType expectedType);

// MAC adreslerini karsilastir / yazdir
bool macEquals(const uint8_t a[6], const uint8_t b[6]);
void printMac(const uint8_t mac[6]);

// Bu kartin kendi STA MAC adresini oku
void readOwnMac(uint8_t out[6]);

// ESP-NOW hata kodunu okunur metne cevir
const char *espErrName(esp_err_t err);
