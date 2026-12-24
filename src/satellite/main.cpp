// =====================================================================
//  UYDU (PocketQube) - main.cpp
//
//  Gorevi:
//   1) Sensorleri oku (BMP388, MPU-6050, GY-271)
//   2) Her 250 ms'de (4 Hz) bir telemetri paketini yer istasyonuna yolla
//   3) Yer istasyonundan gelen komutlari al ve isle
//
//  Akis:
//      [ESP-NOW alim callback'i] --(kuyruk)--> [loop: komutu isle]
//      [loop: sensor oku] --> [paket doldur] --> esp_now_send --> [gonderim callback'i]
// =====================================================================
#include <Arduino.h>
#include "config.h"
#include "protocol.h"
#include "espnow_link.h"
#include "sensors.h"
#include <WiFi.h>

// ---------------------------------------------------------------------
// Durum degiskenleri
// ---------------------------------------------------------------------
static uint32_t packetCount   = 0;
static uint16_t commandCount  = 0;
static uint16_t lastCmdSeq    = 0;
static bool     anyCmdYet     = false;
static char     cmdEcho[16]   = "NONE";

static float referencePa      = 101325.0f;   // CAL komutuyla guncellenir
static bool  simEnabled       = false;       // SIM ENABLE geldi mi
static bool  simActive        = false;       // SIM ACTIVATE de geldi mi
static float simPressurePa    = NAN;         // son SIMP degeri

static SensorData sensors;

// ---------------------------------------------------------------------
// Callback -> loop arasi kopru: FreeRTOS kuyrugu
//
// ESP-NOW callback'leri Wi-Fi gorevinin (task) icinde calisir. Orada uzun
// is yapmak (Serial.print, I2C, delay...) radyoyu bekletir ve paket
// kaybettirir. Bu yuzden callback sadece veriyi KOPYALAYIP kuyruga atar,
// asil isi loop() yapar.
// ---------------------------------------------------------------------
static QueueHandle_t cmdQueue;

// Gonderim sonucu istatistikleri (callback yazar, loop okur -> volatile)
static volatile uint32_t txOk = 0, txFail = 0;
// Art arda kac paket onay alamadi? (basarili bir gonderim sifirlar)
static volatile uint32_t consecutiveFail = 0;

static void onDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  // 1) Sadece BIZIM yer istasyonumuzdan gelen paketleri kabul et (X5)
  if (!macEquals(info->src_addr, GROUND_STATION_MAC)) return;
  // 2) Boyut dogru mu?
  if (len != sizeof(CommandPacket)) return;

  CommandPacket cmd;
  memcpy(&cmd, data, sizeof(cmd));   // ham byte'lari struct'a kopyala
  // 3) Baslik bizim takimin komutu mu?
  if (!headerIsValid(cmd.hdr, MSG_COMMAND)) return;

  cmd.text[sizeof(cmd.text) - 1] = '\0';     // metin her zaman bitsin
  xQueueSend(cmdQueue, &cmd, 0);              // 0 = kuyruk doluysa bekleme
}

static void onDataSent(const esp_now_send_info_t *info, esp_now_send_status_t status) {
  // SUCCESS = karsi taraf paketi aldigini radyo seviyesinde onayladi (ACK).
  // Bu sadece "ulasti" demek; "islendi" demek DEGIL.
  if (status == ESP_NOW_SEND_SUCCESS) {
    txOk = txOk + 1;   // volatile degiskende ++ yerine bu yazim
    consecutiveFail = 0;
  } else {
    txFail = txFail + 1;
    consecutiveFail = consecutiveFail + 1;
  }
}

// ---------------------------------------------------------------------
// Komut isleme
// ---------------------------------------------------------------------
// "SIM ENABLE" -> "SIMENABLE": CMD_ECHO icinde virgul/bosluk olmasin
static void makeEcho(const char *text) {
  size_t j = 0;
  for (size_t i = 0; text[i] && j < sizeof(cmdEcho) - 1; i++) {
    if (text[i] != ',' && text[i] != ' ') cmdEcho[j++] = toupper(text[i]);   // "cal" -> "CAL"
  }
  cmdEcho[j] = '\0';
}

static void handleCommand(const CommandPacket &cmd) {
  // Ayni komut tekrar geldiyse (yer istasyonu ACK alamayip yeniden yolladiysa)
  // ikinci kez ISLEME. Sira numarasi bunu anlamamizi saglar.
  if (anyCmdYet && cmd.seq == lastCmdSeq) {
    Serial.printf("# Tekrar komut #%u yok sayildi\n", cmd.seq);
    return;
  }
  anyCmdYet  = true;
  lastCmdSeq = cmd.seq;
  commandCount++;
  makeEcho(cmd.text);

  String t = String(cmd.text);
  t.trim();
  t.toUpperCase();
  Serial.printf("# KOMUT #%u: %s\n", cmd.seq, t.c_str());

  if (t == "CAL") {
    // Su anki basinc = 0 m kabul edilir
    if (sensors.baroOk) referencePa = sensors.pressurePa;
    Serial.printf("# Kalibrasyon: referans %.1f Pa\n", referencePa);
    sensorsCalibrateGyro();   // rampada kart dururken jiroskop sifirlanir
  } else if (t == "SIM ENABLE" || t == "SIMULATION ENABLE") {
    simEnabled = true;
  } else if (t == "SIM ACTIVATE" || t == "SIMULATION ACTIVATE") {
    if (simEnabled) simActive = true;   // iki adimli guvenlik: once ENABLE sart
  } else if (t == "SIM DISABLE" || t == "SIMULATION DISABLE") {
    simEnabled = simActive = false;
    simPressurePa = NAN;
  } else if (t.startsWith("SIMP")) {
    if (simActive) simPressurePa = t.substring(4).toFloat();
  }
  // Bilinmeyen komutlar da sayilir ve yankilanir (test icin faydali)
}

// ---------------------------------------------------------------------
// Telemetri
// ---------------------------------------------------------------------
static void sendTelemetry() {
  TelemetryPacket p = {};
  fillHeader(p.hdr, MSG_TELEMETRY, DEVICE_ROLE);

  p.packet_count    = ++packetCount;
  p.mission_time_ms = millis();
  p.command_count   = commandCount;
  p.last_cmd_seq    = lastCmdSeq;
  p.mode            = simActive ? 'S' : 'F';
  p.state           = 0;   // ileride: LAUNCH_PAD, ASCENT ...
  p.mech_state      = 0;
  p.sensor_ok       = (sensors.baroOk ? SENSOR_BARO : 0) |
                      (sensors.imuOk  ? SENSOR_IMU  : 0) |
                      (sensors.magOk  ? SENSOR_MAG  : 0);

  // Simulasyon modunda basinc yerine yer istasyonunun yolladigi deger kullanilir
  float pressure = (simActive && !isnan(simPressurePa)) ? simPressurePa : sensors.pressurePa;
  p.pressure_pa   = pressure;
  p.temperature_c = sensors.temperatureC;
  p.altitude_m    = pressure > 0 ? pressureToAltitude(pressure, referencePa) : 0;

  memcpy(p.gyro_dps,   sensors.gyroDps,   sizeof(p.gyro_dps));
  memcpy(p.accel_ms2,  sensors.accelMs2,  sizeof(p.accel_ms2));
  memcpy(p.mag_mgauss, sensors.magMgauss, sizeof(p.mag_mgauss));
  strncpy(p.cmd_echo, cmdEcho, sizeof(p.cmd_echo) - 1);

  // UNICAST gonderim: hedef = yer istasyonu MAC'i (X3). Broadcast YOK (X6).
  esp_err_t err = esp_now_send(GROUND_STATION_MAC, (const uint8_t *)&p, sizeof(p));
  if (err != ESP_OK) {
    Serial.printf("# [HATA] esp_now_send: %s\n", espErrName(err));
  }

  // Her saniye bir ozet satiri (her pakette basmak seri portu bogar)
  if (packetCount % 4 == 0) {
    Serial.printf("# #%lu  P=%.0fPa  h=%.1fm  T=%.1fC  sens=%c%c%c  tx ok/fail=%lu/%lu\n",
                  (unsigned long)packetCount, pressure, p.altitude_m, p.temperature_c,
                  sensors.baroOk ? 'B' : '-', sensors.imuOk ? 'I' : '-', sensors.magOk ? 'M' : '-',
                  (unsigned long)txOk, (unsigned long)txFail);
  }
}

// ---------------------------------------------------------------------
// ESP-NOW baglantisini kur. Hem acilista hem toparlanmada kullanilir.
// ---------------------------------------------------------------------
static bool linkStart() {
  if (!espnowBegin(WIFI_CHANNEL) || !espnowAddPeer(GROUND_STATION_MAC, WIFI_CHANNEL)) return false;
  esp_now_register_recv_cb(onDataRecv);
  esp_now_register_send_cb(onDataSent);
  return true;
}

// Kendini toparlama: art arda LINK_RECOVER_FAILS paket onay alamazsa
// (4 Hz'de ~5 sn) radyoyu tamamen kapatip ESP-NOW'u sifirdan kurar.
// Masada gorduk ki yer istasyonu yeniden yuklendikten sonra uydu, kendisi
// resetlenene kadar baglanti kuramayabiliyor. Ucusta karti elle
// resetleyemeyecegimiz icin bunu yazilim yapiyor. Yer istasyonu gercekten
// kapaliysa da zarari yok: 5 sn'de bir ~0.1 sn'lik yeniden kurulum.
static const uint32_t LINK_RECOVER_FAILS = 20;
static uint32_t linkRecoveries = 0;

static void checkLinkHealth() {
  static uint32_t lastRecoverMs = 0;
  if (consecutiveFail < LINK_RECOVER_FAILS || millis() - lastRecoverMs < 5000) return;
  lastRecoverMs = millis();
  linkRecoveries++;
  Serial.printf("# [LINK] %lu paket ust uste onaysiz -> ESP-NOW yeniden kuruluyor (%lu. kez)\n",
                (unsigned long)consecutiveFail, (unsigned long)linkRecoveries);
  esp_now_deinit();
  WiFi.mode(WIFI_OFF);    // radyoyu tamamen kapat
  delay(50);
  consecutiveFail = 0;
  if (!linkStart()) Serial.println("# [LINK] Yeniden kurulum basarisiz, 5 sn sonra tekrar denenecek");
}

// ---------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.printf("\n# ===== UYDU (%c) - Takim %d =====\n", DEVICE_ROLE, TEAM_ID);

  uint8_t mac[6];
  readOwnMac(mac);
  Serial.print("# Benim MAC adresim: ");
  printMac(mac);
  Serial.println();

  sensorsBegin();

  cmdQueue = xQueueCreate(8, sizeof(CommandPacket));

  if (!linkStart()) {
    Serial.println("# [KRITIK] ESP-NOW kurulamadi, 3 sn sonra yeniden baslatiliyor");
    delay(3000);
    ESP.restart();
  }
  Serial.println("# Telemetri basliyor (4 Hz)");
}

void loop() {
  // 1) Bekleyen komut varsa isle (bloklamadan)
  CommandPacket cmd;
  while (xQueueReceive(cmdQueue, &cmd, 0) == pdTRUE) {
    handleCommand(cmd);
  }

  // 2) Zamani gelince sensor oku + telemetri yolla.
  //    delay(250) KULLANMIYORUZ: delay sirasinda komutlara cevap veremeyiz.
  //    "nextSendMs += periyot" yontemi kaymayi (drift) da onler.
  static uint32_t nextSendMs = millis();
  if ((int32_t)(millis() - nextSendMs) >= 0) {
    nextSendMs += TELEMETRY_PERIOD_MS;
    sensorsRead(sensors);
    sendTelemetry();
  }

  // 3) Baglanti saglikli mi? Uzun sure onay yoksa ESP-NOW'u yeniden kur.
  checkLinkHealth();
}
