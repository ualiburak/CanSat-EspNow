// =====================================================================
//  YER ISTASYONU (ESP-NOW koprusu) - main.cpp
//
//  Bu ESP32 antenin arkasinda durur ve USB ile bilgisayara (RPi/Jetson/
//  dizustu) baglanir. Gorevi bir "kopru" olmaktir:
//
//     Uydu --ESP-NOW--> [BU KART] --USB seri--> Bilgisayar (GUI, CSV)
//     Uydu <--ESP-NOW-- [BU KART] <--USB seri-- Bilgisayar (komutlar)
//
//  Bilgisayara giden satirlar (115200 baud), ilk kelime satirin turu:
//     TLM,...   telemetri (bkz. output_native.cpp)
//     LNK,...   baglanti istatistigi (2 sn'de bir)
//     ACK,...   komut durumu: SENT / DELIVERED / EXECUTED / FAILED / BUSY
//     # ...     insan icin bilgi satiri, program yok sayabilir
//
//  Bilgisayardan gelen satirlar:
//     CAL                -> PocketQube'a "CAL" yolla (varsayilan hedef P)
//     P:CAL  /  C:CAL    -> hedefi acikca sec
// =====================================================================
#include <Arduino.h>
#include "config.h"
#include "log.h"
#include "protocol.h"
#include "espnow_link.h"
#include "output.h"

// ---------------------------------------------------------------------
// Tanidigimiz cihazlar (X4: sadece bunlardan gelen telemetriyi kabul et)
// ---------------------------------------------------------------------
// Bir cihaza gonderilmekte olan komut. Her cihazin KENDI bekleyen komutu var:
// konteynere CAL giderken PocketQube'a BOOM gonderilebilsin diye.
struct PendingCmd {
  bool          active = false;
  CommandPacket pkt;
  uint8_t       attempts = 0;
  bool          delivered = false;
  uint32_t      lastTryMs = 0;
};

struct Device {
  char           role;       // 'P' veya 'C'
  const uint8_t *mac;
  bool           enabled;    // MAC'i girildiyse true
  // Istatistikler
  uint32_t received   = 0;
  uint32_t lost       = 0;
  uint32_t lastCount  = 0;
  int      lastRssi   = 0;
  uint32_t lastSeenMs = 0;
  // Komut takibi
  PendingCmd cmd;
  // send callback sonucu: 0 = bekleniyor, 1 = basarili, 2 = basarisiz
  volatile uint8_t sendResult = 0;
};

static Device devices[] = {
  {'P', POCKETQUBE_MAC, true},
  {'C', CONTAINER_MAC,  false},   // setup'ta MAC sifir degilse acilir
};
static const int DEVICE_COUNT = sizeof(devices) / sizeof(devices[0]);

static Device *findByMac(const uint8_t *mac) {
  for (auto &d : devices)
    if (d.enabled && macEquals(d.mac, mac)) return &d;
  return nullptr;
}
static Device *findByRole(char role) {
  for (auto &d : devices)
    if (d.enabled && d.role == role) return &d;
  return nullptr;
}

// ---------------------------------------------------------------------
// Callback -> loop kuyrugu. Paketle birlikte sinyal gucunu (RSSI) ve
// kimden geldigini de tasiyoruz.
// ---------------------------------------------------------------------
struct RxItem {
  TelemetryPacket pkt;
  int8_t          rssi;
  uint8_t         srcMac[6];
};
static QueueHandle_t rxQueue;
static volatile uint32_t rxRejected = 0;   // filtreye takilan yabanci paketler

static void onDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  // Filtre 1: tanidigimiz bir MAC mi?
  if (!findByMac(info->src_addr)) { rxRejected = rxRejected + 1; return; }
  // Filtre 2: boyut
  if (len != sizeof(TelemetryPacket)) { rxRejected = rxRejected + 1; return; }

  RxItem item;
  memcpy(&item.pkt, data, sizeof(TelemetryPacket));
  // Filtre 3: baslik (sihirli sayi, surum, tur, takim no)
  if (!headerIsValid(item.pkt.hdr, MSG_TELEMETRY)) { rxRejected = rxRejected + 1; return; }

  item.rssi = info->rx_ctrl->rssi;   // dBm, ornek: -45 (iyi) ... -90 (sinirda)
  memcpy(item.srcMac, info->src_addr, 6);
  xQueueSend(rxQueue, &item, 0);
}

// ---------------------------------------------------------------------
// Komut gonderimi + yeniden deneme
//
// Iki seviyeli onay var, ikisi farkli seyler:
//   DELIVERED : karsi radyo paketi aldi (ESP-NOW'un kendi ACK'i, send callback)
//   EXECUTED  : uydu komutu ISLEDI (telemetrideki last_cmd_seq bizim seq'e esit)
// ---------------------------------------------------------------------
static const uint8_t  MAX_ATTEMPTS     = 4;
static const uint32_t EXEC_TIMEOUT_MS  = 2000;

static uint16_t nextSeq;   // butun cihazlar icin ortak, her yeni komutta +1

static void onDataSent(const esp_now_send_info_t *info, esp_now_send_status_t status) {
  // Hangi cihaza gonderdigimizi hedef MAC'ten bul; sonucu o cihaza yaz.
  Device *dev = findByMac(info->des_addr);
  if (dev) dev->sendResult = (status == ESP_NOW_SEND_SUCCESS) ? 1 : 2;
}

static void transmitPending(Device &dev) {
  PendingCmd &c = dev.cmd;
  c.attempts++;
  c.lastTryMs = millis();
  dev.sendResult = 0;
  esp_err_t err = esp_now_send(dev.mac, (const uint8_t *)&c.pkt, sizeof(c.pkt));
  if (err != ESP_OK) {
    LOGF("# [HATA] esp_now_send: %s\n", espErrName(err));
    dev.sendResult = 2;
  }
}

static void queueCommand(char role, const String &text) {
  Device *dev = findByRole(role);
  if (!dev) {
    outUnknownTarget(role, text.c_str());
    return;
  }
  PendingCmd &c = dev->cmd;
  if (c.active) {               // AYNI cihaza onceki komut hala suruyor
    outCmdBusy(text.c_str());
    return;
  }
  c = PendingCmd();
  c.active = true;
  fillHeader(c.pkt.hdr, MSG_COMMAND, 'G');
  c.pkt.seq = nextSeq++;
  if (nextSeq == 0) nextSeq = 1;
  strncpy(c.pkt.text, text.c_str(), sizeof(c.pkt.text) - 1);

  outCmdSent(c.pkt.seq, role, c.pkt.text);
  transmitPending(*dev);
}

static void serviceCommand(Device &dev) {
  PendingCmd &c = dev.cmd;
  if (!c.active) return;

  if (!c.delivered) {
    if (dev.sendResult == 1) {
      c.delivered = true;
      outCmdDelivered(c.pkt.seq, c.pkt.text, c.attempts);
    } else if (dev.sendResult == 2 && millis() - c.lastTryMs > 30) {
      if (c.attempts < MAX_ATTEMPTS) {
        transmitPending(dev);   // ayni seq ile tekrar -> uydu cift islemez
      } else {
        outCmdFailed(c.pkt.seq, c.pkt.text, "NO_RADIO_ACK");
        c.active = false;
      }
    }
  } else if (millis() - c.lastTryMs > EXEC_TIMEOUT_MS) {
    // Ulasti ama telemetride islendigini goremedik
    outCmdFailed(c.pkt.seq, c.pkt.text, "NOT_EXECUTED");
    c.active = false;
  }
}

// ---------------------------------------------------------------------
// Telemetri isleme
// ---------------------------------------------------------------------
static void handleTelemetry(const RxItem &item) {
  const TelemetryPacket &p = item.pkt;
  Device *dev = findByMac(item.srcMac);
  if (!dev) return;

  // Kayip paket sayimi: packet_count ardisik olmali.
  // 10, 11, 14 geldiyse 12 ve 13 kaybolmustur.
  if (dev->received > 0) {
    if (p.packet_count > dev->lastCount + 1) {
      dev->lost += p.packet_count - dev->lastCount - 1;
    } else if (p.packet_count <= dev->lastCount) {
      // Sayac geri gitti -> uydu yeniden basladi (reset). Kayit dusulur.
      LOGF("# [UYARI] %c sayaci geri gitti (%lu -> %lu): uydu resetlendi mi?\n",
                    dev->role, (unsigned long)dev->lastCount, (unsigned long)p.packet_count);
    }
  }
  dev->received++;
  dev->lastCount  = p.packet_count;
  dev->lastRssi   = item.rssi;
  dev->lastSeenMs = millis();

  outTelemetry(dev->role, p, item.rssi);

  // Bekleyen komutun islendigini telemetriden anla
  if (dev->cmd.active && p.last_cmd_seq == dev->cmd.pkt.seq) {
    outCmdExecuted(dev->cmd.pkt.seq, dev->cmd.pkt.text);
    dev->cmd.active = false;
  }
}

static void printLinkStats() {
  for (auto &d : devices) {
    if (!d.enabled) continue;
    uint32_t total = d.received + d.lost;
    float lossPct = total ? 100.0f * d.lost / total : 0;
    long agoMs = d.lastSeenMs ? (long)(millis() - d.lastSeenMs) : -1;
    outLinkStats(d.role, d.received, d.lost, lossPct, d.lastRssi, agoMs, rxRejected);
  }
}

// ---------------------------------------------------------------------
// Bilgisayardan gelen satirlari BLOKLAMADAN oku.
// (Serial.readStringUntil 1 sn'ye kadar bekleyebilir; o surede gelen
//  telemetri kuyrukta birikir. Biz karakter karakter topluyoruz.)
// ---------------------------------------------------------------------
static void pollSerial() {
  static String line;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c != '\n') {
      if (line.length() < 80) line += c;
      continue;
    }
    line.trim();
    // Arayuzun kendi bicimini (or. Enes'in "TX,<sira>,P,CMD,...") bizim
    // "P:KOMUT" bicimimize cevir. false = bu satiri yok say.
    if (line.length() && !outPreprocessInput(line)) line = "";
    if (line.length()) {
      // ApigTech arayuzu komutlari "CMD,SEP,ARM" biciminde yollar: oneki at
      if (line.startsWith("CMD,")) line = line.substring(4);
      char role = 'P';
      String text = line;
      if (line.length() > 2 && line[1] == ':') {   // "C:CAL" bicimi
        role = toupper(line[0]);
        text = line.substring(2);
      }
      text.trim();
      text.replace(",", " ");   // virgul CSV'yi bozar
      // Bazi komutlari (or. saat kurma) yer istasyonu kendisi cevaplar
      if (text.length() && !outHandleLocal(text.c_str())) queueCommand(role, text);
    }
    line = "";
  }
}

// ---------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(300);
  LOGF("\n# ===== YER ISTASYONU - Takim %d =====\n", TEAM_ID);

  uint8_t mac[6];
  readOwnMac(mac);
  LOGF("# Benim MAC adresim (uydularin config.h'sine bu yazilmali): " MACSTR_FMT "\n", MACSTR_ARGS(mac));

  rxQueue = xQueueCreate(32, sizeof(RxItem));
  // Sira no'yu rastgele baslat: istasyon resetlenirse uydu eski seq ile
  // karistirip yeni komutu "tekrar" sanmasin.
  nextSeq = (uint16_t)(esp_random() % 60000) + 1;

  if (!espnowBegin(WIFI_CHANNEL)) {
    LOGF("# [KRITIK] ESP-NOW kurulamadi, yeniden baslatiliyor\n");
    delay(3000);
    ESP.restart();
  }

  static const uint8_t ZERO[6] = {0};
  for (auto &d : devices) {
    if (macEquals(d.mac, ZERO)) { d.enabled = false; continue; }
    d.enabled = espnowAddPeer(d.mac, WIFI_CHANNEL);
  }

  esp_now_register_recv_cb(onDataRecv);
  esp_now_register_send_cb(onDataSent);

  outBanner();   // bilgisayar programi icin baslik (secilen lehceye gore)
}

void loop() {
  RxItem item;
  while (xQueueReceive(rxQueue, &item, 0) == pdTRUE) {
    handleTelemetry(item);
  }

  pollSerial();
  for (auto &d : devices) serviceCommand(d);
  outTick();   // cikis bicimine ozel periyodik isler (or. Enes'in 1 Hz BR satiri)

  static uint32_t lastStatsMs = 0;
  if (millis() - lastStatsMs >= 2000) {
    lastStatsMs = millis();
    printLinkStats();
  }
}
