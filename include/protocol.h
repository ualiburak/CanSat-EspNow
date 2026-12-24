// =====================================================================
//  protocol.h  -  Havada ucan paketlerin "sozlesmesi".
//
//  Uydu ve yer istasyonu bu dosyayi ORTAK kullanir. Bir alani degistirirsen
//  IKI KARTI DA yeniden yuklemelisin; yoksa iki taraf ayni byte'lari farkli
//  okur. Bunu yakalamak icin her pakette PROTOCOL_VERSION var.
//
//  ESP-NOW tek pakette en fazla 250 byte tasir (ESP_NOW_MAX_DATA_LEN).
// =====================================================================
#pragma once
#include <stdint.h>

#define PROTOCOL_MAGIC   0xCA   // "bu bizim paketimiz" isareti
#define PROTOCOL_VERSION 1      // paket yapisi degisince artir

enum MsgType : uint8_t {
  MSG_TELEMETRY = 1,   // uydu -> yer
  MSG_COMMAND   = 2,   // yer  -> uydu
};

// Her paketin basindaki ortak baslik (6 byte).
// __attribute__((packed)): derleyici alanlarin arasina bosluk (padding)
// koymasin; boylece byte dizilimi iki tarafta birebir ayni olur.
struct __attribute__((packed)) PacketHeader {
  uint8_t  magic;      // PROTOCOL_MAGIC
  uint8_t  version;    // PROTOCOL_VERSION
  uint8_t  type;       // MsgType
  uint8_t  source;     // 'P', 'C' veya 'G' (yer istasyonu)
  uint16_t team_id;    // TEAM_ID - baska takimin paketini elemek icin (X4)
};

// Sensor saglik bitleri (TelemetryPacket.sensor_ok)
enum SensorBits : uint8_t {
  SENSOR_BARO = 1 << 0,   // BMP388
  SENSOR_IMU  = 1 << 1,   // MPU-6050
  SENSOR_MAG  = 1 << 2,   // GY-271
};

// Uydu -> Yer istasyonu telemetri paketi
struct __attribute__((packed)) TelemetryPacket {
  PacketHeader hdr;
  uint32_t packet_count;      // her gonderimde +1
  uint32_t mission_time_ms;   // acilistan beri gecen sure (ms)
  uint16_t command_count;     // islenen komut sayisi
  uint16_t last_cmd_seq;      // en son ISLENEN komutun sira no'su (uygulama ACK'i)
  char     mode;              // 'F' ucus, 'S' simulasyon
  uint8_t  state;             // ucus durumu (ileride durum makinesi)
  uint8_t  sensor_ok;         // SensorBits
  uint8_t  mech_state;        // mekanizma bitleri (ileride)

  float altitude_m;           // kalibre edilmis irtifa (m)
  float pressure_pa;          // basinc (Pa)
  float temperature_c;        // sicaklik (C)

  float gyro_dps[3];          // donus hizi X,Y,Z (derece/s)
  float accel_ms2[3];         // ivme X,Y,Z (m/s^2)
  float mag_mgauss[3];        // manyetik alan X,Y,Z (miliGauss)

  char  cmd_echo[16];         // son komutun metni (virgulsuz)
};

// Yer istasyonu -> Uydu komut paketi
struct __attribute__((packed)) CommandPacket {
  PacketHeader hdr;
  uint16_t seq;               // her YENI komutta +1 (tekrar gonderimde ayni kalir)
  char     text[32];          // ornek: "CAL", "SIM ENABLE", "SIMP 101325"
};

// Derleme anindaki kontrol: paket 250 byte'i asarsa kod HIC derlenmez.
static_assert(sizeof(TelemetryPacket) <= 250, "Telemetri paketi ESP-NOW limitini asiyor");
static_assert(sizeof(CommandPacket)   <= 250, "Komut paketi ESP-NOW limitini asiyor");
