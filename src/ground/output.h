// =====================================================================
//  output.h  -  Yer istasyonunun bilgisayara yazdigi satirlarin "lehcesi".
//
//  Cekirdek kod (main.cpp) ESP-NOW tarafini yonetir ve olaylari bu
//  fonksiyonlarla bildirir. Satirlarin NASIL yazilacagi ayri dosyada:
//
//    output_native.cpp -> bizim GCS'imiz (gcs/main.py):  TLM,... / LNK,... / ACK,<seq>,...
//    output_apig.cpp   -> ApigTech TURKSAT arayuzu:     17 alanli satir / #GS,... / ACK,<FIIL>,...
//    output_enes.cpp   -> Enes'in YerIstasyonu_Simulasyon'u: RX,P,<rssi>,<TLM-P> / TXR / BR
//
//  Hangisinin derlenecegini platformio.ini'deki ortam secer:
//    pio run -e ground_station        (native)
//    pio run -e ground_station_apig   (ApigTech arayuzu)
//    pio run -e ground_station_enes   (Enes'in yer istasyonu)
// =====================================================================
#pragma once
#include <Arduino.h>
#include "protocol.h"

// Acilista bir kez (sutun basligi, kullanim bilgisi)
void outBanner();

// Bir telemetri paketi geldi (role: 'P' / 'C')
void outTelemetry(char role, const TelemetryPacket &p, int rssi);

// 2 sn'de bir baglanti istatistigi
void outLinkStats(char role, uint32_t received, uint32_t lost, float lossPct,
                  int rssi, long agoMs, uint32_t rejected);

// Komut yasam dongusu. 'text' uyduya giden metin (orn. "SEP ARM").
void outCmdSent(uint16_t seq, char role, const char *text);
void outCmdDelivered(uint16_t seq, const char *text, uint8_t attempts);
void outCmdExecuted(uint16_t seq, const char *text);
void outCmdFailed(uint16_t seq, const char *text, const char *reason);
void outCmdBusy(const char *text);
void outUnknownTarget(char role, const char *text);

// Uyduya gitmeden yer istasyonunda cevaplanacak bir komutsa isler ve true doner.
bool outHandleLocal(const char *text);

// Bilgisayardan gelen ham satiri, cekirdegin anladigi "P:KOMUT ARG" bicimine
// cevirir (yerinde degistirir). false donerse satir yok sayilir.
bool outPreprocessInput(String &line);

// Her loop() turunda cagrilir: zamanlanmis satirlar icin (or. durum satiri).
void outTick();
