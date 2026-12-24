// =====================================================================
//  espnow_link.cpp
// =====================================================================
#include "espnow_link.h"
#include "config.h"
#include "log.h"
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_mac.h>

bool espnowBegin(uint8_t channel) {
  // 1) ESP-NOW, Wi-Fi radyosunun ustunde calisir. Radyoyu "istasyon" (STA)
  //    modunda aciyoruz ama HICBIR aga baglanmiyoruz.
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();

  // 2) Guc tasarrufunu kapat: aksi halde radyo arada uyur ve paket kacirir.
  esp_wifi_set_ps(WIFI_PS_NONE);

  // 3) Kanali sabitle. Iki tarafin kanali farkliysa paketler ASLA ulasmaz.
  //    (Bir router'a baglansaydik kanal router'in kanali olurdu; baglanmadigimiz
  //    icin kanali biz seciyoruz.)
  esp_err_t err = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
  if (err != ESP_OK) {
    LOGF("# [HATA] Kanal ayarlanamadi: %s\n", espErrName(err));
    return false;
  }

  // 4) ESP-NOW'u baslat.
  err = esp_now_init();
  if (err != ESP_OK) {
    LOGF("# [HATA] esp_now_init: %s\n", espErrName(err));
    return false;
  }

  uint8_t primary;
  wifi_second_chan_t second;
  esp_wifi_get_channel(&primary, &second);
  LOGF("# ESP-NOW hazir. Kanal=%u\n", primary);
  return true;
}

bool espnowAddPeer(const uint8_t mac[6], uint8_t channel) {
  static const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  if (macEquals(mac, BROADCAST)) {
    LOGF("# [HATA] Broadcast adresi peer yapilamaz (kural X6)!\n");
    return false;
  }

  esp_now_peer_info_t peer = {};     // = {} -> tum alanlar sifirlanir
  memcpy(peer.peer_addr, mac, 6);
  peer.channel = channel;            // 0 da olabilir (= su anki kanal), biz acik yaziyoruz
  peer.ifidx   = WIFI_IF_STA;
  peer.encrypt = false;              // sifreleme: rehberde anlatiliyor

  esp_err_t err = esp_now_add_peer(&peer);
  if (err != ESP_OK) {
    LOGF("# [HATA] Peer eklenemedi: %s\n", espErrName(err));
    return false;
  }
  LOGF("# Peer eklendi: " MACSTR_FMT "\n", MACSTR_ARGS(mac));
  return true;
}

void fillHeader(PacketHeader &h, MsgType type, char source) {
  h.magic   = PROTOCOL_MAGIC;
  h.version = PROTOCOL_VERSION;
  h.type    = type;
  h.source  = (uint8_t)source;
  h.team_id = TEAM_ID;
}

bool headerIsValid(const PacketHeader &h, MsgType expectedType) {
  return h.magic == PROTOCOL_MAGIC &&
         h.version == PROTOCOL_VERSION &&
         h.type == expectedType &&
         h.team_id == TEAM_ID;
}

bool macEquals(const uint8_t a[6], const uint8_t b[6]) {
  return memcmp(a, b, 6) == 0;
}

void printMac(const uint8_t mac[6]) {
  Serial.printf("%02X:%02X:%02X:%02X:%02X:%02X",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

void readOwnMac(uint8_t out[6]) {
  // WiFi baslamamis olsa bile eFuse'dan dogru STA MAC'ini verir.
  esp_read_mac(out, ESP_MAC_WIFI_STA);
}

const char *espErrName(esp_err_t err) {
  return esp_err_to_name(err);
}
