// =====================================================================
//  log.h  -  Insan icin bilgi satirlari ("# ..." ile baslayanlar).
//
//  Normalde seri porta yazilir. Ama bazi yer istasyonu programlari
//  (Enes'in YerIstasyonu_Simulasyon'u) USB hattinda kendi protokol
//  satirlari disinda HICBIR SEY gormek istemez; tanimadigi her satiri
//  hata sayar. O ortamda platformio.ini su bayragi verir:
//
//      -D GS_PROTOCOL_ONLY
//
//  ve LOGF(...) hicbir sey yazmaz. Kod ayni kalir, sadece susar.
// =====================================================================
#pragma once
#include <Arduino.h>

#ifdef GS_PROTOCOL_ONLY
  #define LOGF(...) do { } while (0)
#else
  #define LOGF(...) Serial.printf(__VA_ARGS__)
#endif

// MAC adresini "AA:BB:CC:DD:EE:FF" bicimine cevirmek icin printf yardimcisi:
//   LOGF("# MAC: " MACSTR_FMT "\n", MACSTR_ARGS(mac));
#define MACSTR_FMT "%02X:%02X:%02X:%02X:%02X:%02X"
#define MACSTR_ARGS(m) (m)[0], (m)[1], (m)[2], (m)[3], (m)[4], (m)[5]
