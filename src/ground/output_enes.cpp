// =====================================================================
//  output_enes.cpp  -  Enes'in yer istasyonu (YerIstasyonu_Simulasyon:
//  gs_gui.py / gs_console.py) ile konusan cikis bicimi.
//
//  Enes'in sisteminde yer istasyonu ESP32'si bir "kopru"dur ve USB'de
//  SADECE su satirlari konusur (docs/02_Mesaj_Katalogu.md bolum 5,
//  cansat_gs/protocol.py):
//
//    Kopru -> PC :  RX,<C|P>,<RSSI>,<telemetri satiri>   radyodan gelen paket
//                   TXR,<sira>,<OK|FAIL>                 komutun radyo sonucu
//                   BR,<sure s>,<kanal>,<alinan>,<iletilen>,<iletilemeyen>   1 Hz
//    PC -> Kopru :  TX,<sira>,<C|P>,CMD,1000P,<KOMUT>[,<ARG>...]
//
//  Tanimadigi HER satiri hata sayar. Bu yuzden bu ortam -D GS_PROTOCOL_ONLY
//  ile derlenir ve "# ..." bilgi satirlari basilmaz (bkz. include/log.h).
//
//  FARK: Enes'in tasariminda uydular telemetriyi ASCII satir olarak
//  yollar, kopru sadece basina "RX,P,<rssi>," ekler. Bizim uydumuz ise
//  86 baytlik binary paket yolluyor. Bu dosya o paketi Enes'in TLM-P /
//  TLM-C satirina CEVIRIR; uydunun koduna dokunmak gerekmez.
//
//  Pakette karsiligi olmayan alanlar (GNSS, pil, gunes paneli, kamera
//  stabilizasyonu) uydurulmaz: kilavuzdaki "yok" degerleriyle (0,
//  00:00:00) gonderilir.
// =====================================================================
#include "output.h"
#include "config.h"
#include <math.h>

// ---------------------------------------------------------------------
// Eksen donusumu: sensor ekseni -> kilavuzun govde ekseni
//
// Kilavuz (ve Enes'in yer istasyonu): +X dogu, +Y guney, +Z ASAGI (nadir).
// Bu yuzden kart dururken ACCEL_Z ~ -9.81 olmali.
// Masadaki kartimizda MPU-6050 / GY-271 duz duruyor ve ACCEL_Z ~ +9.81
// okuyor, yani sensorun +Z'si YUKARI bakiyor. X ekseni etrafinda 180 derece
// cevirmek (x, -y, -z) bunu kilavuzun eksenine getirir.
//
// Sensorler PocketQube'a monte edilince bu isaretler montaja gore
// yeniden belirlenmeli (PDR'de "eksen hizalama" slayti).
// ---------------------------------------------------------------------
static const float AXIS_SIGN[3] = {+1.0f, -1.0f, -1.0f};

static const char *STATE_NAMES[] = {"LAUNCH_PAD", "ASCENT", "APOGEE", "PQ_RELEASE"};

// BR satiri icin sayaclar
static uint32_t rxCount = 0, txOkCount = 0, txFailCount = 0;

// Komut sira numaralari: Enes'in yer istasyonunun TX sira no'su ile
// bizim cekirdegin kendi seq'i farkli seyler. Cekirdek her cihaz icin ayri
// bir komut yurutebildigi icin (konteyner + PocketQube ayni anda) kucuk bir
// eslestirme tablosu tutuyoruz.
static long lastInputSeq = -1;       // en son okunan TX satirinin sira no'su

struct SeqMap {
  bool     used = false;
  uint16_t ourSeq = 0;               // cekirdegin seq'i
  long     extSeq = -1;              // Enes'in TX sira no'su
};
static SeqMap seqMap[4];

static SeqMap *findMap(uint16_t ourSeq) {
  for (auto &m : seqMap)
    if (m.used && m.ourSeq == ourSeq) return &m;
  return nullptr;
}

static void writeTxr(long seq, bool ok) {
  if (seq < 0) return;
  if (ok) txOkCount++; else txFailCount++;
  Serial.printf("TXR,%ld,%s\n", seq, ok ? "OK" : "FAIL");
}

// ---------------------------------------------------------------------
void outBanner() {
  // Enes'in yer istasyonu baslik satiri istemez; kopru varligini BR'den anlar.
}

void outTick() {
  static uint32_t nextBrMs = 0;
  if ((int32_t)(millis() - nextBrMs) < 0) return;
  nextBrMs = millis() + 1000;
  Serial.printf("BR,%lu,%d,%lu,%lu,%lu\n", (unsigned long)(millis() / 1000), WIFI_CHANNEL,
                (unsigned long)rxCount, (unsigned long)txOkCount, (unsigned long)txFailCount);
}

void outTelemetry(char role, const TelemetryPacket &p, int rssi) {
  // Kalibrasyon ve eksen donusumu: packed struct'tan hizali kopyaya al
  float a[3], g[3], m[3];
  memcpy(a, p.accel_ms2, sizeof(a));
  memcpy(g, p.gyro_dps, sizeof(g));
  memcpy(m, p.mag_mgauss, sizeof(m));
  for (int k = 0; k < 3; k++) {
    a[k] *= AXIS_SIGN[k];
    g[k] *= AXIS_SIGN[k];
    m[k] *= AXIS_SIGN[k];
  }

  // CMD_ECHO icinde virgul olamaz (uydu zaten temizliyor; yine de garanti)
  char echo[sizeof(p.cmd_echo) + 1];
  memcpy(echo, p.cmd_echo, sizeof(p.cmd_echo));
  echo[sizeof(p.cmd_echo)] = '\0';
  for (char *c = echo; *c; c++) if (*c == ',') *c = '_';
  if (!echo[0]) strcpy(echo, "NONE");

  char mode = (p.mode == 'S') ? 'S' : 'F';
  long pressure = lroundf(p.pressure_pa);
  rxCount++;

  if (role == 'C') {
    // TLM-C: 13 alan (kilavuz "Container Telemetry Format")
    const char *state = p.state < 4 ? STATE_NAMES[p.state] : "LAUNCH_PAD";
    Serial.printf("RX,C,%d,%dC,%.3f,%lu,%u,%c,%.1f,%ld,%.1f,%.2f,%d,%02X,%s,%s\n",
                  rssi, TEAM_ID, p.mission_time_ms / 1000.0, (unsigned long)p.packet_count,
                  p.command_count, mode, p.altitude_m, pressure, p.temperature_c,
                  0.0f /*BATT_V: olcmuyoruz*/, 0 /*BATT_I*/, p.mech_state, state, echo);
    return;
  }

  // TLM-P: 32 alan (kilavuz "PocketQube Telemetry Format" + Enes'in
  // stabilizasyon/deney secimi). Satir ~170 bayt; 250 sinirinin altinda.
  Serial.printf("RX,P,%d,%dP,%c,%.3f,%lu,%u,%.1f,%.1f,%ld,"   // ID..PRESSURE
                "%.2f,%d,00:00:00,%.1f,%.6f,%.6f,%d,"         // VOLTAGE..GNSS_SATS
                "%.1f,%.1f,%.1f,%.3f,%.3f,%.3f,%ld,%ld,%ld,"  // ROT, ACCEL, MAG
                "%.2f,%.2f,%02X,%s,%.1f,%.1f,%.1f,%s\n",      // SOLAR..SCIENCE_EXP
                rssi, TEAM_ID, mode, p.mission_time_ms / 1000.0,
                (unsigned long)p.packet_count, p.command_count,
                p.altitude_m, p.temperature_c, pressure,
                0.0f /*VOLTAGE*/, 0 /*CURRENT*/, 0.0f /*GNSS_ALT*/, 0.0, 0.0, 0 /*SATS*/,
                g[0], g[1], g[2], a[0], a[1], a[2],
                lroundf(m[0]), lroundf(m[1]), lroundf(m[2]),
                0.0f, 0.0f /*SOLAR_1/2*/, p.mech_state, echo,
                0.0f, 0.0f, 0.0f /*IMAGE_STABILIZATION_TARGET/ERROR/MOTOR*/, "0" /*SCIENCE_EXP*/);
}

void outLinkStats(char, uint32_t, uint32_t, float, int, long, uint32_t) {
  // Enes'in yer istasyonu kaybi PACKET_COUNT'tan kendisi hesapliyor, RSSI'yi
  // RX satirindan aliyor. Ayrica istatistik satiri istemez (BR yeterli).
}

// ---------------------------------------------------------------------
// Girdi: "TX,<sira>,<C|P>,CMD,1000P,MEC,BOOM,ON"  ->  "P:MEC,BOOM,ON"
// (Cekirdek sonra virgulleri bosluga cevirir: uyduya "MEC BOOM ON" gider,
//  uydu CMD_ECHO'ya "MECBOOMON" yazar; Enes'in beklentisiyle ayni.)
// ---------------------------------------------------------------------
bool outPreprocessInput(String &line) {
  lastInputSeq = -1;
  if (!line.startsWith("TX,")) return false;          // Enes'in koprusu gibi: yok say

  int c1 = line.indexOf(',', 3);
  if (c1 < 0) return false;                            // sira no yok: cevap verecek yer yok
  long seq = line.substring(3, c1).toInt();
  lastInputSeq = seq;

  if (line.length() < (unsigned)c1 + 3 || line[c1 + 2] != ',') { writeTxr(seq, false); return false; }
  char target = line[c1 + 1];
  String payload = line.substring(c1 + 3);             // "CMD,1000P,MEC,BOOM,ON"

  // Komut bizim takimin bu hedefine mi? (X5)
  String prefix = String("CMD,") + TEAM_ID + target + ",";
  if ((target != 'C' && target != 'P') || !payload.startsWith(prefix)) {
    writeTxr(seq, false);
    return false;
  }
  line = String(target) + ":" + payload.substring(prefix.length());
  return true;
}

bool outHandleLocal(const char *) { return false; }   // her komut uyduya gider

void outCmdSent(uint16_t seq, char, const char *) {
  for (auto &m : seqMap) {
    if (!m.used) {
      m.used = true;
      m.ourSeq = seq;
      m.extSeq = lastInputSeq;
      return;
    }
  }
  // Tablo dolu olmamali (cihaz basina tek komut). Olursa en azindan cevap ver.
  writeTxr(lastInputSeq, false);
}

void outCmdDelivered(uint16_t seq, const char *, uint8_t) {
  SeqMap *m = findMap(seq);
  if (!m) return;
  writeTxr(m->extSeq, true);          // radyo karsiya ulastirdi
  m->used = false;                    // TXR verildi; gerisini Enes'in YI'si CMD_ECHO'dan izler
}

void outCmdExecuted(uint16_t, const char *) {
  // Enes'in yer istasyonu "islendi"yi telemetrideki CMD_ECHO'dan kendisi anliyor.
}

void outCmdFailed(uint16_t seq, const char *, const char *) {
  // Sadece radyo sonucu bildirilir. NOT_EXECUTED (ulasti ama islendigi
  // gorulmedi) durumunda TXR zaten OK gitti ve kayit silindi; gerisini
  // Enes'in YI'si CMD_ECHO bekleyerek kendisi yonetir.
  SeqMap *m = findMap(seq);
  if (!m) return;
  writeTxr(m->extSeq, false);
  m->used = false;
}

void outCmdBusy(const char *) {
  writeTxr(lastInputSeq, false);      // onceki komut hala surerken gelen komut
}

void outUnknownTarget(char, const char *) {
  writeTxr(lastInputSeq, false);      // or. konteyner karti tanimli degil
}
