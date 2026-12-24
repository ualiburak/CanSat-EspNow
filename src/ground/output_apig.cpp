// =====================================================================
//  output_apig.cpp  -  ApigTech yer istasyonu arayuzunun (TURKSAT formati)
//  bekledigi satirlar.
//
//  Arayuz: ApigTech-Uydu-Yazilim/uydu_aras_duzeltilmis/uydu_aras
//    gs_app/serial_thread.py  -> satir turleri
//    gs_app/telemetry.py      -> 17 alanli resmi satir (parse_official_line)
//    gs_app/commands.py       -> CMD,<FIIL>,...  ve  ACK/NAK,<FIIL>,...
//
//  Arayuzun bekledigi satirlar:
//    <onek yok>  17 alanli telemetri:
//        PAKET_NO, UYDU_STATUSU, HATA_KODU, GONDERME_SAATI, BASINC, YUKSEKLIK,
//        INIS_HIZI, SICAKLIK, PIL, GPS_LAT, GPS_LON, GPS_ALT, PITCH, ROLL, YAW,
//        RHRHRH, TAKIM_NO
//    #...        bilgi (arayuz yok sayar)
//    #GS,...     baglanti durumu
//    ... |IMU,...  satir sonunda ham ivme/jiro/manyetometre (bizim eklememiz)
//    ACK,<FIIL>,<detay> / NAK,<FIIL>,<sebep>   komut cevabi
//
//  Bizim pakette OLMAYAN alanlar (GPS, pil, gercek saat) dogru bir sekilde
//  "yok" olarak gonderilir; uydurma deger yazilmaz.
// =====================================================================
#include "output.h"
#include "config.h"
#include <math.h>
#include <time.h>

// ---------------------------------------------------------------------
// Cihaz basina hesaplanan ek degerler
// ---------------------------------------------------------------------
struct Derived {
  bool     hasPrev = false;
  float    prevAlt = 0;
  uint32_t prevMs  = 0;
  float    descent = 0;        // m/s, POZITIF = alcalma (arayuzun sozlesmesi)
  uint32_t lastMissionMs = 0;
  uint8_t  lastState = 0;
};
static Derived derivedP, derivedC;
static Derived &derived(char role) { return role == 'C' ? derivedC : derivedP; }

// ---------------------------------------------------------------------
// Saat: ESP32'de pilli saat (RTC) yok. Arayuzdeki "saat kur" butonu
// CMD,TIME,YYYY,MM,DD,hh,mm,ss gonderir; o andan itibaren saati millis()
// ile biz ilerletiriz. Kurulmadiysa tarih 00/00/0000 gider ve arayuz
// "RTC kurulmamis" uyarisi gosterir (durust davranis).
// ---------------------------------------------------------------------
static bool     clockSet = false;
static time_t   clockBase = 0;
static uint32_t clockBaseMs = 0;

static void formatClock(char *out, size_t n, uint32_t missionMs) {
  if (clockSet) {
    time_t now = clockBase + (millis() - clockBaseMs) / 1000;
    struct tm t;
    gmtime_r(&now, &t);   // taban zaman da "UTC gibi" kuruldu, kayma olmaz
    strftime(out, n, "%d/%m/%Y %H:%M:%S", &t);
  } else {
    uint32_t s = missionMs / 1000;
    snprintf(out, n, "00/00/0000 %02lu:%02lu:%02lu",
             (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
  }
}

// "SEP ARM" -> fiil "SEP", arguman "ARM"
static void splitVerb(const char *text, char *verb, size_t vn, const char **arg) {
  size_t i = 0;
  while (text[i] && text[i] != ' ' && i < vn - 1) {
    verb[i] = toupper(text[i]);
    i++;
  }
  verb[i] = '\0';
  const char *rest = text + i;
  while (*rest == ' ') rest++;
  if (arg) *arg = rest;
}

// ---------------------------------------------------------------------
void outBanner() {
  Serial.println("# ApigTech arayuz modu (TURKSAT 17 alanli satir)");
  Serial.println("# GPS, pil gerilimi ve hata kodu bu donanimda yok: 0 / ---- gonderilir");
}

void outTelemetry(char role, const TelemetryPacket &p, int rssi) {
  Derived &d = derived(role);

  // Inis hizi: irtifanin zamana gore degisimi, yumusatilmis (alcak geciren filtre).
  uint32_t nowMs = p.mission_time_ms;
  if (d.hasPrev && nowMs > d.prevMs) {
    float dt = (nowMs - d.prevMs) / 1000.0f;
    float v  = (d.prevAlt - p.altitude_m) / dt;        // alcaliyorsa pozitif
    d.descent = 0.7f * d.descent + 0.3f * v;
  } else {
    d.descent = 0;    // ilk paket ya da uydu resetlendi
  }
  d.hasPrev = true;
  d.prevAlt = p.altitude_m;
  d.prevMs  = nowMs;
  d.lastMissionMs = p.mission_time_ms;
  d.lastState = p.state;

  // Durus acilari: ivmeden pitch/roll (yercekimi yonu), manyetometreden yaw.
  // Not: sadece kart dururken dogru; hareket ivmesi acilari bozar.
  // packed struct icindeki diziye dogrudan pointer almak hizasiz (unaligned)
  // erisime yol acabilir; once hizali yerel kopyaya aliyoruz.
  float a[3], m[3];
  memcpy(a, p.accel_ms2, sizeof(a));
  memcpy(m, p.mag_mgauss, sizeof(m));
  float roll  = atan2f(a[1], a[2]) * 180.0f / PI;
  float pitch = atan2f(-a[0], sqrtf(a[1] * a[1] + a[2] * a[2])) * 180.0f / PI;
  float yaw   = atan2f(m[1], m[0]) * 180.0f / PI;
  if (yaw < 0) yaw += 360.0f;

  char clock[24];
  formatClock(clock, sizeof(clock), p.mission_time_ms);

  // HATA_KODU "----": bu donanim ARAS alarmlarini (inis hizi, GPS, ayrilma,
  // APAM) uretmiyor. Arayuz bu yer tutucuyu "uydu kod gondermedi" diye
  // anlar ve lambalari kendi hesabiyla yakar.
  Serial.printf("%lu, %u, ----, %s, %.2f, %.2f, %.2f, %.2f, %.2f, "
                "%.6f, %.6f, %.2f, %.2f, %.2f, %.2f, ------, %d",
                (unsigned long)p.packet_count, p.state, clock,
                p.pressure_pa, p.altitude_m, d.descent, p.temperature_c, 0.0f,
                0.0, 0.0, 0.0f, pitch, roll, yaw, TEAM_ID);

  // IMU uzantisi: resmi 17 alandan SONRA, '|' ile ayrilmis ham sensor verisi.
  // Arayuz (gs_app/telemetry.py) '|' oncesini resmi satir sayar; CSV'ye
  // yalnizca o kisim yazilir, uzanti sadece ekranda gosterilir.
  //   |IMU,ax,ay,az,gx,gy,gz,mx,my,mz,sensor_ok,rssi
  //   ivme m/s^2 | jiro deg/s | manyetik mG | sensor bitleri | RSSI dBm
  float g[3];
  memcpy(g, p.gyro_dps, sizeof(g));
  Serial.printf(" |IMU,%.3f,%.3f,%.3f,%.1f,%.1f,%.1f,%.0f,%.0f,%.0f,%u,%d\n",
                a[0], a[1], a[2], g[0], g[1], g[2], m[0], m[1], m[2],
                p.sensor_ok, rssi);
}

void outLinkStats(char role, uint32_t received, uint32_t lost, float lossPct,
                  int rssi, long agoMs, uint32_t rejected) {
  Serial.printf("#GS,%d%c,RX=%lu,LOST=%lu,LOSS=%.1f%%,RSSI=%d,AGO_MS=%ld,REJ=%lu\n",
                TEAM_ID, role, (unsigned long)received, (unsigned long)lost, lossPct,
                rssi, agoMs, (unsigned long)rejected);
}

void outCmdSent(uint16_t seq, char role, const char *text) {
  Serial.printf("# CMD #%u -> %c: %s\n", seq, role, text);
}

void outCmdDelivered(uint16_t seq, const char *, uint8_t attempts) {
  Serial.printf("# CMD #%u uyduya ulasti (%u. deneme)\n", seq, attempts);
}

void outCmdExecuted(uint16_t seq, const char *text) {
  char verb[16];
  const char *arg;
  splitVerb(text, verb, sizeof(verb), &arg);
  Derived &d = derivedP;

  // Arayuz her fiil icin belirli bir cevap bicimi bekliyor (commands.py).
  if (strcmp(verb, "PING") == 0) {
    Serial.printf("ACK,PING,%lu\n", (unsigned long)(d.lastMissionMs / 1000));
  } else if (strcmp(verb, "STATUS") == 0) {
    // <durum>,<SEP>,<APAM>,<esc_arm>,<motor>,<gaz>,<rpm>,<sd>
    // Bu kartta mekanizma/motor/SD yok -> NONE / 0
    Serial.printf("ACK,STATUS,%u,NONE,NONE,0,0,0,NO_RPM,0\n", d.lastState);
  } else if (strcmp(arg, "ARM") == 0) {
    Serial.printf("ACK,%s,ARMED\n", verb);
  } else {
    // Uydu komutu aldi, saydi ve CMD_ECHO'ya yazdi. Mekanizma henuz yok.
    Serial.printf("ACK,%s,OK\n", verb);
  }
  (void)seq;
}

void outCmdFailed(uint16_t seq, const char *text, const char *reason) {
  char verb[16];
  splitVerb(text, verb, sizeof(verb), nullptr);
  Serial.printf("NAK,%s,%s\n", verb, reason);
  (void)seq;
}

void outCmdBusy(const char *text) {
  char verb[16];
  splitVerb(text, verb, sizeof(verb), nullptr);
  Serial.printf("NAK,%s,BUSY\n", verb);
}

void outUnknownTarget(char role, const char *text) {
  char verb[16];
  splitVerb(text, verb, sizeof(verb), nullptr);
  Serial.printf("NAK,%s,UNKNOWN_TARGET_%c\n", verb, role);
}

// ---------------------------------------------------------------------
// Uyduya gitmeden yer istasyonunda cevaplanan komutlar.
// TIME: saat bizde tutuluyor (uyduda RTC yok).
// ---------------------------------------------------------------------
bool outHandleLocal(const char *text) {
  char verb[16];
  const char *arg;
  splitVerb(text, verb, sizeof(verb), &arg);
  if (strcmp(verb, "TIME") != 0) return false;

  int Y, M, D, h, mi, s;
  if (sscanf(arg, "%d %d %d %d %d %d", &Y, &M, &D, &h, &mi, &s) != 6) {
    Serial.println("NAK,TIME,BAD_FORMAT");
    return true;
  }
  struct tm t = {};
  t.tm_year = Y - 1900;
  t.tm_mon  = M - 1;
  t.tm_mday = D;
  t.tm_hour = h;
  t.tm_min  = mi;
  t.tm_sec  = s;
  // mktime yerel saat dilimini kullanir; ESP32'de TZ ayarli degil -> UTC.
  clockBase   = mktime(&t);
  clockBaseMs = millis();
  clockSet    = true;
  Serial.println("ACK,TIME,SET");
  return true;
}

// Bu bicimde girdi zaten cekirdegin anladigi sekilde; periyodik is yok.
bool outPreprocessInput(String &) { return true; }
void outTick() {}
