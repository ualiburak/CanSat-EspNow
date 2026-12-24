// =====================================================================
//  sensors.h  -  BMP388 (basinc), MPU-6050 (IMU), GY-271 (manyetometre)
//
//  Hepsi ayni I2C hattina (SDA=21, SCL=22) baglanir. I2C'de her cihazin
//  bir ADRESI vardir; ayni kabloda adresleri farkli oldugu surece cok
//  cihaz yan yana yasar:
//      BMP388   0x77 (veya 0x76)
//      MPU-6050 0x68 (veya 0x69)
//      GY-271   0x0D (QMC5883L) / 0x1E (HMC5883L) / 0x2C (QMC5883P)
// =====================================================================
#pragma once
#include <Arduino.h>

struct SensorData {
  bool  baroOk = false, imuOk = false, magOk = false;
  float pressurePa = 0, temperatureC = 0;
  float gyroDps[3]   = {0, 0, 0};
  float accelMs2[3]  = {0, 0, 0};
  float magMgauss[3] = {0, 0, 0};
};

// I2C hattini baslatir, hattaki cihazlari tarar ve sensorleri kurar.
void sensorsBegin();

// Tum sensorleri bir kez okur. Okunamayan sensorun *Ok bayragi false olur.
void sensorsRead(SensorData &out);

// Jiroskobun sifir kaymasini olcer (kart hareketsizken). CAL komutu cagirir.
bool sensorsCalibrateGyro();

// Basinctan irtifa (m). referencePa = "sifir irtifa" basinci (CAL ile alinir).
float pressureToAltitude(float pressurePa, float referencePa);
