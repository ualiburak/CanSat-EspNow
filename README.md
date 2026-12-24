# CanSat-EspNow

İki ESP32 (ESP32-WROOM-32U) arasında ESP-NOW ile telemetri ve komut haberleşmesi.
Uydu tarafı BMP388, MPU-6050 ve GY-271'den veri okur.

ESP-NOW'u ve kodu adım adım anlatan rehber: **[REHBER.md](REHBER.md)**

## Hızlı başlangıç

1. **Antenleri tak.** WROOM-32U'da kart üstü anten yok, U.FL sokete 2.4 GHz anten takılmalı.
2. **MAC adreslerini öğren.** Her karta sırayla yükle:
   ```
   pio run -e mac_finder -t upload -t monitor
   ```
   Çıkan `{0x.., ...}` satırını [include/config.h](include/config.h) içinde doğru satıra yapıştır.
3. **Sensörleri bağla** (hepsi aynı I2C hattına):

   | Modül pini | ESP32 pini |
   |---|---|
   | VCC | 3V3 |
   | GND | GND |
   | SDA | GPIO 21 |
   | SCL | GPIO 22 |

4. **Yükle:**
   ```
   pio run -e satellite -t upload --upload-port COM6
   pio run -e ground_station -t upload --upload-port COM5
   ```
5. **Yer istasyonunu izle:** `pio device monitor -p COM5`, sonra `CAL` yazıp Enter'a bas.

## Bilgisayar tarafı (Python yer istasyonu)

```
cd gcs
pip install -r requirements.txt
python main.py           # gerçek ESP32 ile: portu seç, "Bağlan"
python main.py --demo    # donanımsız, sahte uçuşla dene
```

Grafikler, cihaz durumları, komut butonları, 1 Hz SIMP simülasyonu ve
`Flight_<TAKIM>P.csv` / `Flight_<TAKIM>C.csv` üretimi. Her oturum otomatik olarak
`gcs/kayitlar/<tarih>/` klasörüne de yazılır. Ayrıntılar: [REHBER.md](REHBER.md) bölüm 14.

## ApigTech arayüzü ile (TÜRKSAT 17 alanlı format)

Yer istasyonu kartına `ground_station` yerine `ground_station_apig` yükle, sonra
`ApigTech-Uydu-Yazilim/uydu_aras_duzeltilmis/uydu_aras` içinde `python ground_station.py`
(Ayarlar: baud 115200, takım no = TEAM_ID). Ayrıntılar: [REHBER.md](REHBER.md) bölüm 15.

```
pio run -e ground_station_apig -t upload --upload-port COM5
```

## Dosyalar

| Dosya | Ne yapar |
|---|---|
| `include/config.h` | Takım no, kanal, MAC adresleri, pinler |
| `include/protocol.h` | Havadaki paketlerin yapısı (iki tarafın ortak sözleşmesi) |
| `include/espnow_link.h`, `src/common/espnow_link.cpp` | Ortak ESP-NOW kurulum fonksiyonları |
| `src/satellite/` | Uydu: sensörler + 4 Hz telemetri + komut işleme |
| `src/ground/main.cpp` | Yer istasyonu köprüsü: ESP-NOW ↔ USB seri |
| `src/ground/output_native.cpp` | Bizim GCS için satır biçimi |
| `src/ground/output_apig.cpp` | ApigTech arayüzü için satır biçimi (17 alan, CMD/ACK/NAK) |
| `src/tools/mac_finder.cpp` | Kartın MAC adresini yazdırır |
| `gcs/main.py` | Python yer istasyonu arayüzü |
| `gcs/link.py` | Seri port bağlantısı + demo (sahte uydu) |
| `gcs/telemetry.py` | Satır ayrıştırma, resmi CSV sütunları, kayıt |
| `gcs/config.py` | Takım no, baud, arayüz ayarları |
