// =====================================================================
//  sensors.cpp
//
//  BMP388 icin Adafruit kutuphanesini kullaniyoruz (cihazin ham verisini
//  Pa'ya ceviren kalibrasyon formulu uzun ve hataya acik).
//  MPU-6050 ve GY-271'i ise kutuphanesiz, dogrudan registerlarina yazip
//  okuyarak suruyoruz: I2C'nin nasil calistigini gormek icin en iyi yol.
// =====================================================================
#include "sensors.h"
#include "config.h"
#include <Wire.h>
#include <Adafruit_BMP3XX.h>
#include <math.h>

// ---------------------------------------------------------------------
// Kucuk I2C yardimcilari
// ---------------------------------------------------------------------
static bool i2cPresent(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;   // 0 = cihaz "ACK" verdi, orada
}

static bool i2cWrite(uint8_t addr, uint8_t reg, uint8_t value) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

// 'reg' adresinden baslayarak 'len' byte oku.
static bool i2cRead(uint8_t addr, uint8_t reg, uint8_t *buf, uint8_t len) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;   // false = hatti birakma (repeated start)
  if (Wire.requestFrom(addr, len) != len) return false;
  for (uint8_t i = 0; i < len; i++) buf[i] = Wire.read();
  return true;
}

static void i2cScan() {
  Serial.print("# I2C taramasi:");
  int found = 0;
  for (uint8_t a = 1; a < 127; a++) {
    if (i2cPresent(a)) {
      Serial.printf(" 0x%02X", a);
      found++;
    }
  }
  Serial.printf("  (%d cihaz)\n", found);
}

// =====================================================================
//  BMP388 - basinc + sicaklik
// =====================================================================
static Adafruit_BMP3XX bmp;
static bool bmpReady = false;

static bool bmpBegin() {
  const uint8_t addrs[] = {0x77, 0x76};
  for (uint8_t a : addrs) {
    if (bmp.begin_I2C(a, &Wire)) {
      // Oversampling: ayni olcumu N kere alip ortalar -> gurultu azalir, sure uzar.
      bmp.setTemperatureOversampling(BMP3_OVERSAMPLING_2X);
      bmp.setPressureOversampling(BMP3_OVERSAMPLING_8X);
      // IIR filtre: ani sicramalari yumusatir (ruzgar, kapi acilmasi vb.).
      bmp.setIIRFilterCoeff(BMP3_IIR_FILTER_COEFF_3);
      bmp.setOutputDataRate(BMP3_ODR_50_HZ);
      Serial.printf("# BMP388 bulundu (0x%02X)\n", a);
      return true;
    }
  }
  Serial.println("# [UYARI] BMP388 bulunamadi");
  return false;
}

// =====================================================================
//  MPU-6050 - jiroskop + ivmeolcer (registerlar datasheet'ten)
// =====================================================================
static const uint8_t MPU_ADDR_A = 0x68, MPU_ADDR_B = 0x69;
static uint8_t mpuAddr = 0;

// Secilen olcek araliklari:
//   Jiroskop +-500 derece/s -> 65.5 LSB / (derece/s)
//   Ivme     +-4 g          -> 8192 LSB / g
// Aralik buyudukce doyma (saturation) zorlasir ama cozunurluk duser.
static const float GYRO_LSB_PER_DPS = 65.5f;
static const float ACCEL_LSB_PER_G  = 8192.0f;
static const float G_MS2            = 9.80665f;

static bool mpuBegin() {
  mpuAddr = i2cPresent(MPU_ADDR_A) ? MPU_ADDR_A : (i2cPresent(MPU_ADDR_B) ? MPU_ADDR_B : 0);
  if (!mpuAddr) {
    Serial.println("# [UYARI] MPU-6050 bulunamadi");
    return false;
  }
  uint8_t who = 0;
  i2cRead(mpuAddr, 0x75, &who, 1);           // WHO_AM_I
  if (who != 0x68) {
    // Klon cipler 0x70, 0x72, 0x98 gibi degerler doner; cogu yine calisir.
    Serial.printf("# [BILGI] MPU WHO_AM_I=0x%02X (orijinal 0x68). Muhtemelen klon.\n", who);
  }
  bool ok = true;
  ok &= i2cWrite(mpuAddr, 0x6B, 0x01);   // PWR_MGMT_1: uykudan uyan, saat = gyro X PLL
  delay(10);
  ok &= i2cWrite(mpuAddr, 0x1A, 0x03);   // CONFIG: dijital alcak geciren filtre ~44 Hz
  ok &= i2cWrite(mpuAddr, 0x1B, 0x08);   // GYRO_CONFIG: +-500 dps
  ok &= i2cWrite(mpuAddr, 0x1C, 0x08);   // ACCEL_CONFIG: +-4 g
  Serial.printf("# MPU-6050 %s (0x%02X)\n", ok ? "hazir" : "AYARLANAMADI", mpuAddr);
  return ok;
}

// Jiroskop sifir kaymasi (bias): kart dururken bile birkac derece/s gosterir.
// sensorsCalibrateGyro() ile olculup cikarilir.
static float gyroBias[3] = {0, 0, 0};

static bool mpuRead(SensorData &d) {
  uint8_t b[14];
  // 0x3B'den itibaren 14 byte: AX AY AZ TEMP GX GY GZ (her biri 2 byte, ONCE yuksek byte)
  if (!i2cRead(mpuAddr, 0x3B, b, sizeof(b))) return false;
  auto s16 = [&](int i) { return (int16_t)((b[i] << 8) | b[i + 1]); };
  for (int k = 0; k < 3; k++) {
    d.accelMs2[k] = s16(k * 2) / ACCEL_LSB_PER_G * G_MS2;
    d.gyroDps[k]  = s16(8 + k * 2) / GYRO_LSB_PER_DPS - gyroBias[k];
  }
  return true;
}

// =====================================================================
//  GY-271 - manyetometre. Bu modul piyasada 3 farkli ciple satiliyor,
//  hangisi takiliysa onu buluyoruz.
// =====================================================================
enum MagChip { MAG_NONE, MAG_QMC5883L, MAG_HMC5883L, MAG_QMC5883P };
static MagChip magChip = MAG_NONE;

// Okuma sonucu: veri iyi / I2C hatasi (kablo) / cip "olcum tasti" kodu verdi
enum MagResult { MAG_RD_OK, MAG_RD_I2C_FAIL, MAG_RD_OVERFLOW };

// HMC5883L kazanc (olcum araligi) tablosu - datasheet, CRB register'i.
// Aralik buyudukce tasma zorlasir ama cozunurluk duser.
struct HmcGain { uint8_t crb; float lsbPerMg; const char *name; };
static const HmcGain HMC_GAINS[] = {
  {0x20, 1.09f, "+-1.3 G"},   // 0.92 mG/LSB (PQ30: 1 mG sarti saglanir)
  {0x40, 0.82f, "+-1.9 G"},
  {0x60, 0.66f, "+-2.5 G"},
  {0x80, 0.44f, "+-4.0 G"},
  {0xA0, 0.39f, "+-4.7 G"},
  {0xC0, 0.33f, "+-5.6 G"},
  {0xE0, 0.23f, "+-8.1 G"},
};
static const uint8_t HMC_GAIN_COUNT = sizeof(HMC_GAINS) / sizeof(HMC_GAINS[0]);
static uint8_t  hmcGainIdx = 0;
static uint16_t magOverflowCount = 0;

static bool magBegin() {
  bool ok = false;
  if (i2cPresent(0x0D)) {
    magChip = MAG_QMC5883L;
    ok  = i2cWrite(0x0D, 0x0B, 0x01);   // SET/RESET periyodu (datasheet onerisi)
    // CONTROL1 = 0x1D -> OSR 512 | aralik 8 G | 200 Hz | surekli mod
    ok &= i2cWrite(0x0D, 0x09, 0x1D);
    Serial.println("# GY-271: QMC5883L bulundu (0x0D)");
  } else if (i2cPresent(0x1E)) {
    magChip = MAG_HMC5883L;
    // Kimlik register'lari (0x0A-0x0C): orijinal cipte "H43" yazar.
    // Farkli bir sey cikiyorsa modul klon / farkli bir cip.
    uint8_t id[3] = {0, 0, 0};
    i2cRead(0x1E, 0x0A, id, 3);
    hmcGainIdx = 0;
    magOverflowCount = 0;
    ok  = i2cWrite(0x1E, 0x00, 0x70);   // 8 ornek ortalama, 15 Hz
    ok &= i2cWrite(0x1E, 0x01, HMC_GAINS[hmcGainIdx].crb);
    ok &= i2cWrite(0x1E, 0x02, 0x00);   // surekli mod
    delay(10);                          // ilk olcumun hazir olmasini bekle
    Serial.printf("# GY-271: HMC5883L bulundu (0x1E), kimlik='%c%c%c' (orijinal 'H43') %s\n",
                  isprint(id[0]) ? id[0] : '?', isprint(id[1]) ? id[1] : '?', isprint(id[2]) ? id[2] : '?',
                  (id[0] == 'H' && id[1] == '4' && id[2] == '3') ? "" : "-> KLON / FARKLI CIP");
  } else if (i2cPresent(0x2C)) {
    magChip = MAG_QMC5883P;
    ok  = i2cWrite(0x2C, 0x29, 0x06);   // eksen isaret tanimi
    ok &= i2cWrite(0x2C, 0x0B, 0x08);   // aralik 8 G, set/reset acik
    ok &= i2cWrite(0x2C, 0x0A, 0xCD);   // normal mod, 200 Hz
    Serial.println("# GY-271: QMC5883P bulundu (0x2C) - bu cip icin degerleri test edin");
  } else {
    magChip = MAG_NONE;
    Serial.println("# [UYARI] GY-271 manyetometre bulunamadi");
  }
  return ok;
}

static MagResult magRead(SensorData &d) {
  uint8_t b[6];
  int16_t x, y, z;
  float lsbPerMg;

  switch (magChip) {
    case MAG_QMC5883L:   // 0x00'dan: XL XH YL YH ZL ZH (once dusuk byte)
      if (!i2cRead(0x0D, 0x00, b, 6)) return MAG_RD_I2C_FAIL;
      x = (int16_t)(b[1] << 8 | b[0]);
      y = (int16_t)(b[3] << 8 | b[2]);
      z = (int16_t)(b[5] << 8 | b[4]);
      lsbPerMg = 3.0f;          // 8 G araliginda 3000 LSB/G
      break;
    case MAG_HMC5883L:   // 0x03'ten: XH XL ZH ZL YH YL (DIKKAT: sira X, Z, Y)
      if (!i2cRead(0x1E, 0x03, b, 6)) return MAG_RD_I2C_FAIL;
      x = (int16_t)(b[0] << 8 | b[1]);
      z = (int16_t)(b[2] << 8 | b[3]);
      y = (int16_t)(b[4] << 8 | b[5]);
      // -4096 = HMC5883L'nin "tasma / olcum yok" kodu (datasheet). Bu bir olcum
      // DEGIL; eskiden -4096/1.09 = -3758 mG diye gonderiliyordu.
      if (x == -4096 || y == -4096 || z == -4096) {
        magOverflowCount++;
        if (hmcGainIdx + 1 < HMC_GAIN_COUNT) {
          // Alan araliga sigmadi: bir sonraki (daha genis) araliga gec
          hmcGainIdx++;
          i2cWrite(0x1E, 0x01, HMC_GAINS[hmcGainIdx].crb);
          Serial.printf("# [MAG] Tasma -> aralik %s yapildi\n", HMC_GAINS[hmcGainIdx].name);
        } else if (magOverflowCount % 40 == 1) {
          // En genis aralikta bile tasiyor: dunya alani (~0.5 G) bunu yapamaz.
          Serial.println("# [MAG] +-8.1 G'de bile -4096: cip olcum yapmiyor. Miknatis/hoparlor yakin mi, "
                         "besleme 3V3 mu, modul klon mu? (rehber bolum 8.3)");
        }
        return MAG_RD_OVERFLOW;
      }
      lsbPerMg = HMC_GAINS[hmcGainIdx].lsbPerMg;
      break;
    case MAG_QMC5883P:   // 0x01'den: XL XH YL YH ZL ZH
      if (!i2cRead(0x2C, 0x01, b, 6)) return MAG_RD_I2C_FAIL;
      x = (int16_t)(b[1] << 8 | b[0]);
      y = (int16_t)(b[3] << 8 | b[2]);
      z = (int16_t)(b[5] << 8 | b[4]);
      lsbPerMg = 3.75f;         // 8 G araliginda 3750 LSB/G
      break;
    default:
      return MAG_RD_I2C_FAIL;
  }
  // Ham sayi -> miliGauss, sonra sert demir ofsetini cikar
  d.magMgauss[0] = x / lsbPerMg - MAG_OFFSET_X_MG;
  d.magMgauss[1] = y / lsbPerMg - MAG_OFFSET_Y_MG;
  d.magMgauss[2] = z / lsbPerMg - MAG_OFFSET_Z_MG;
  return MAG_RD_OK;
}

// =====================================================================
//  Disariya acik fonksiyonlar
// =====================================================================
static bool imuReady = false, magReady = false;
static uint32_t lastRetryMs = 0;

void sensorsBegin() {
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQ_HZ);
  Wire.setTimeOut(20);   // bir sensor kilitlenirse tum dongu donmasin (ms)
  i2cScan();
  bmpReady = bmpBegin();
  imuReady = mpuBegin();
  magReady = magBegin();
}

void sensorsRead(SensorData &d) {
  // Bozuk/kopuk sensoru 2 saniyede bir yeniden kurmayi dene.
  // Ucusta bir kablo gevserse sistem kendini toparlayabilsin.
  if ((!bmpReady || !imuReady || !magReady) && millis() - lastRetryMs > 2000) {
    lastRetryMs = millis();
    if (!bmpReady) bmpReady = bmpBegin();
    if (!imuReady) imuReady = mpuBegin();
    if (!magReady) magReady = magBegin();
  }

  d.baroOk = bmpReady && bmp.performReading();
  if (d.baroOk) {
    d.pressurePa   = bmp.pressure;      // Pa
    d.temperatureC = bmp.temperature;   // C
  }

  d.imuOk = imuReady && mpuRead(d);
  MagResult mr = magReady ? magRead(d) : MAG_RD_I2C_FAIL;
  d.magOk = (mr == MAG_RD_OK);
  if (!d.magOk) {
    // Gecersiz olcumu gonderme: 0 yaz, SENSOR_OK'taki MAG biti zaten 0
    d.magMgauss[0] = d.magMgauss[1] = d.magMgauss[2] = 0;
  }

  // Okuma basarisizsa bir sonraki turda yeniden kurulsun
  if (!d.baroOk) bmpReady = false;
  if (!d.imuOk)  imuReady = false;
  // Tasma bir kablo sorunu degil; cipi yeniden kurmak araligi sifirlar.
  if (mr == MAG_RD_I2C_FAIL) magReady = false;
}

float pressureToAltitude(float pressurePa, float referencePa) {
  // Uluslararasi standart atmosfer (barometrik) formulu.
  // referencePa = yerdeki basinc -> sonuc "yerden yukseklik" olur.
  return 44330.0f * (1.0f - powf(pressurePa / referencePa, 0.1903f));
}

bool sensorsCalibrateGyro() {
  // Kart HAREKETSIZ olmali. ~0.2 sn boyunca 100 olcumun ortalamasi = sifir kaymasi.
  if (!imuReady) return false;
  float sum[3] = {0, 0, 0};
  float saved[3] = {gyroBias[0], gyroBias[1], gyroBias[2]};
  gyroBias[0] = gyroBias[1] = gyroBias[2] = 0;
  SensorData tmp;
  int n = 0;
  for (int i = 0; i < 100; i++) {
    if (mpuRead(tmp)) {
      for (int k = 0; k < 3; k++) sum[k] += tmp.gyroDps[k];
      n++;
    }
    delay(2);
  }
  if (n < 50) {                       // cok fazla okuma hatasi: eskiyi koru
    memcpy(gyroBias, saved, sizeof(gyroBias));
    return false;
  }
  for (int k = 0; k < 3; k++) gyroBias[k] = sum[k] / n;
  Serial.printf("# Jiroskop sifir kaymasi: X=%.2f Y=%.2f Z=%.2f deg/s\n", gyroBias[0], gyroBias[1], gyroBias[2]);
  return true;
}
