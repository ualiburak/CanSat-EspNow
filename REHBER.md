# ESP-NOW Rehberi: CanSat 2027 Yer İstasyonu ve Uydu Haberleşmesi

Bu rehber, bu projedeki kodu satır satır anlayabilmen için yazıldı. Sırayla oku. Her bölümün sonunda
"Kendin dene" kısmı var; elinle yapınca çok daha iyi oturuyor.

---

## 0. Yarışmada senin işini doğrudan ilgilendiren kurallar

Kılavuzdan (CanSat Mission Guide 2027, *Communications Requirements*):

| Kural | Ne diyor | Bizim koddaki karşılığı |
|---|---|---|
| **X1** | ESP-NOW protokolü kullanılacak | Bütün proje ESP-NOW |
| **X2** | Her takıma bir kanal atanacak, sahaya gelmeden ayarlanmış olacak | `config.h` → `WIFI_CHANNEL` |
| **X3** | Konteyner ve PocketQube, **peer olarak yer istasyonunun MAC'ini** kullanacak | Uydu `espnowAddPeer(GROUND_STATION_MAC)` |
| **X4** | Yer istasyonu **sadece kendi takımının** telemetrisini alacak | Yer istasyonunda 3 filtre: MAC, boyut, başlık (takım no) |
| **X5** | Yer istasyonu **sadece kendi** uydusuna ve konteynerine komut verecek | Komutlar sadece listedeki MAC'lere unicast; uydu da sadece bizim istasyonun MAC'inden komut kabul ediyor |
| **X6** | Hiçbir radyo **broadcast** (FF:FF:FF:FF:FF:FF) adresini kullanmayacak | `espnowAddPeer` broadcast'i reddediyor |

Telemetriyle ilgili diğer önemli noktalar:

- Konteyner ve PocketQube telemetrisi **4 Hz** (saniyede 4 paket).
- Paket formatı (havada) **bize bırakılmış**: binary de olabilir, ASCII de. Ama yer istasyonunun kaydettiği
  dosya **CSV** olmalı: `Flight_<TAKIMNO>C.csv` ve `Flight_<TAKIMNO>P.csv`.
- `CMD_ECHO` alanında **virgül olmamalı** (CSV'yi bozar).
- Komutlar: `SIM`, `SIMP`, `CAL`, `ARM`, `MEC` en az. Simülasyon için **iki adım** şart: `SIM ENABLE` sonra `SIM ACTIVATE`.
  Yer istasyonu basınç dosyasını okuyup **1 Hz**'de `SIMP` göndermeli.
- Yedek radyo olarak XBee izinli ama zorunlu değil.

Yol haritasında (Bölüm 8.2) haberleşme "en büyük teknik risk" olarak geçiyor. Yani senin görevin takımın
en kritik işlerinden biri.

---

## 1. ESP-NOW nedir?

ESP-NOW, Espressif'in (ESP32'yi yapan firma) geliştirdiği bir protokol. ESP32'nin **Wi-Fi radyosunu**
kullanıyor ama **Wi-Fi ağı kurmuyor**:

| | Normal Wi-Fi | ESP-NOW |
|---|---|---|
| Router / modem | Gerekli | Yok |
| Bağlantı kurma (şifre, IP alma) | Saniyeler sürer | Yok, direkt gönderilir |
| Adresleme | IP adresi | MAC adresi |
| Paket boyutu | Büyük | En fazla **250 byte** |
| Gecikme | Değişken | Birkaç milisaniye |

Benzetme: Wi-Fi bir telefon görüşmesi gibi (önce aranır, bağlanılır, sonra konuşulur). ESP-NOW ise
**kartpostal** gibi: üstüne alıcının adresini (MAC) yazar, atarsın. Küçüktür ama hızlıdır.

Teknik olarak ESP-NOW, Wi-Fi'nin "vendor-specific action frame" denen özel bir çerçeve tipinin içine
senin verini koyar. Yani havada ESP-NOW paketi, aslında özel etiketli bir Wi-Fi çerçevesidir. Bu yüzden:

- Wi-Fi radyosu açık olmalı (`WiFi.mode(WIFI_STA)`),
- iki kart **aynı kanalda** olmalı,
- 2.4 GHz bandındaki diğer Wi-Fi trafiğinden etkilenir.

---

## 2. Bilmen gereken kavramlar

### 2.1 MAC adresi
Her ESP32'nin fabrikada yazılmış 6 byte'lık benzersiz kimliği. Örnek: `24:0A:C4:DC:7C:0C`.
Kodda şöyle tutulur:

```cpp
uint8_t mac[6] = {0x24, 0x0A, 0xC4, 0xDC, 0x7C, 0x0C};
```

`0x24` onaltılık (hex) yazımdır: `0x24` = 36. Öğrenmek için `mac_finder` ortamını yükle.

### 2.2 Kanal
2.4 GHz bandı 1–13 arası kanallara bölünmüş. Bir kart kanal 6'da dinlerken, kanal 1'den gelen paketi
**duyamaz**. Bu yüzden iki taraf da `esp_wifi_set_channel(6, ...)` yapıyor.
Yarışmada kanalı komite verecek (X2); kodda tek yerden (`config.h`) değiştiriyoruz.

### 2.3 Peer
"Konuşacağım karşı taraf" listesi. ESP-NOW'da birine paket göndermeden önce onu
`esp_now_add_peer()` ile listeye eklemen gerekir. En fazla 20 peer eklenebilir (şifreli en fazla 6).

### 2.4 Unicast ve broadcast
- **Unicast:** paket tek bir MAC'e gider. Alıcı radyo "aldım" diye **ACK** (onay) döner.
- **Broadcast:** `FF:FF:FF:FF:FF:FF` adresine gönderilir, kanaldaki herkes duyar, kimse ACK dönmez.

Yarışmada broadcast **yasak** (X6). Yani her zaman unicast kullanıyoruz. Bunun bize bir faydası da var:
ACK sayesinde paketin ulaşıp ulaşmadığını öğrenebiliyoruz.

### 2.5 ACK ve otomatik tekrar
Unicast gönderdiğinde radyo donanımı alıcıdan ACK bekler. Gelmezse **kendisi birkaç kez tekrar dener**,
sonunda gönderim callback'ine sonucu bildirir:

- `ESP_NOW_SEND_SUCCESS` → karşı radyo paketi aldı
- `ESP_NOW_SEND_FAIL` → birkaç denemeye rağmen ACK gelmedi

Dikkat: `SUCCESS`, paketin **karşı tarafın radyosuna ulaştığı** anlamına gelir. Karşı taraftaki programın
onu **işlediği** anlamına gelmez. (Bölüm 6'da bunu nasıl çözdüğümüzü göreceksin.)

### 2.6 Callback (geri çağırma fonksiyonu)
"Bir olay olunca şu fonksiyonumu çağır" demektir:

```cpp
esp_now_register_recv_cb(onDataRecv);  // paket gelince onDataRecv'i çağır
esp_now_register_send_cb(onDataSent);  // gönderim bitince onDataSent'i çağır
```

Sen `onDataRecv`'i hiçbir yerde kendin çağırmıyorsun; paket geldiğinde Wi-Fi sistemi çağırıyor.

### 2.7 RSSI
*Received Signal Strength Indicator*: alınan sinyalin gücü, dBm cinsinden, negatif bir sayı.

| RSSI | Anlamı |
|---|---|
| -30 … -50 | Çok iyi (masada yan yana) |
| -50 … -70 | İyi |
| -70 … -85 | Zayıf, kayıplar başlar |
| -90 ve altı | Bağlantının sınırı |

Menzil testlerinde (yol haritası, "menzil test merdiveni") **RSSI ve paket kaybını** kaydedeceğiz. CDR'deki
doğrulama slaytları bu verilerden çıkacak.

### 2.8 Anten (WROOM-32U'ya özel)
WROOM-32U'nun sonundaki **U**, kartta anten olmadığını, bunun yerine **U.FL (IPEX)** anten soketi
olduğunu söyler. Anten takmadan menzil birkaç santimetreye düşer. Anteni taktıktan sonra çalış.
Soket hassastır, çok kez takıp çıkarılmaya dayanıklı değil; bir kez tak, kabloyu bantla sabitle.

---

## 3. Bir ESP-NOW programının iskeleti

Her ESP-NOW programı şu 5 adımdan oluşur. Bunlar bizim `src/common/espnow_link.cpp` dosyasında:

```cpp
// 1) Radyoyu aç, hiçbir ağa bağlanma
WiFi.mode(WIFI_STA);
WiFi.disconnect();

// 2) Kanalı ayarla
esp_wifi_set_channel(6, WIFI_SECOND_CHAN_NONE);

// 3) ESP-NOW'u başlat
esp_now_init();

// 4) Karşı tarafı peer olarak ekle
esp_now_peer_info_t peer = {};
memcpy(peer.peer_addr, karsiMac, 6);
peer.channel = 6;
peer.encrypt = false;
esp_now_add_peer(&peer);

// 5) Callback'leri kaydet
esp_now_register_recv_cb(onDataRecv);
esp_now_register_send_cb(onDataSent);
```

Sonra istediğin zaman gönderirsin:

```cpp
esp_now_send(karsiMac, (const uint8_t*)&paket, sizeof(paket));
```

`esp_now_send` **beklemez**: paketi radyonun kuyruğuna bırakır ve hemen döner. Sonucu birkaç
milisaniye sonra `onDataSent` söyler.

Bir ek ayar: `esp_wifi_set_ps(WIFI_PS_NONE)`. Varsayılan güç tasarrufu modunda radyo ara ara uyuyor;
alıcı tarafta bu paket kaçırmaya yol açabilir. Kapatıyoruz.

### Kendin dene
`config.h`'de uydunun kanalını 6, yer istasyonununkini 1 yap. Ne oluyor? (Cevap: hiç paket gelmez,
uydunun `tx fail` sayacı artar.) Sonra geri al.

---

## 4. Callback'ler neden kısa olmalı? Kuyruk (Queue) kavramı

ESP32'de iki işlemci çekirdeği ve aynı anda çalışan birçok **görev (task)** var. Bu sistemi **FreeRTOS**
denen işletim sistemi yönetiyor. `loop()` fonksiyonun da aslında bir görev.

ESP-NOW callback'leri **Wi-Fi görevinin içinde** çalışır. Sen orada uzun bir iş yaparsan
(`Serial.print`, I2C okuma, `delay`, flash'a yazma) Wi-Fi görevi bekler, o sırada gelen paketler kaybolur.

Çözüm: callback sadece veriyi **kopyalar ve kuyruğa atar**. Asıl işi `loop()` yapar:

```
[Wi-Fi görevi]                         [loop görevi]
onDataRecv()                            loop()
  ├─ kontrol et (MAC, boyut)              ├─ xQueueReceive(...)  ← kuyruktan al
  └─ xQueueSend(kuyruk, &veri, 0) ──────► └─ ekrana bas, işle
```

Kuyruk (`QueueHandle_t`), iki görev arasında **güvenli** veri taşıyan bir borudur. Biri bir uçtan koyar,
diğeri öbür uçtan alır; aynı anda yazma-okuma karışıklığı olmaz.

```cpp
rxQueue = xQueueCreate(32, sizeof(RxItem));  // 32 elemanlık boru
xQueueSend(rxQueue, &item, 0);               // koy (0 = doluysa bekleme, at)
xQueueReceive(rxQueue, &item, 0);            // al (0 = boşsa bekleme)
```

### `volatile` nedir?
Gönderim callback'i `txOk++` yapıyor, `loop()` ise `txOk`'u okuyor. İki farklı görev aynı değişkene
dokunuyor. `volatile` derleyiciye "bu değişken senin görmediğin bir yerden değişebilir, her seferinde
bellekten tekrar oku" der. Basit sayaç ve bayraklar için yeterli; büyük veri için kuyruk kullanıyoruz.

---

## 5. Paket tasarımı (`include/protocol.h`)

### 5.1 Neden `struct`?
Veriyi metin (`"1000P,12.5,101325..."`) olarak da gönderebilirdik. Ama binary `struct` gönderiyoruz çünkü:

- Daha küçük (bizim telemetri paketimiz **86 byte**; aynı veri metin olarak ~170 byte olurdu)
- Ayrıştırma (parse) yok: alan tarafta tek `memcpy` ile struct'a döner
- Sayılar kaybolmadan, aynen gider

CSV'ye dönüştürme işi yer istasyonunda yapılıyor (`printTelemetry`).

### 5.2 `__attribute__((packed))`
Derleyici normalde hız için struct alanlarının arasına boşluk (padding) koyabilir. Örneğin `uint8_t`'den
sonra gelen `uint32_t`'yi 4'ün katı bir adrese hizalamak için 3 byte boşluk bırakır. İki taraf aynı
derleyiciyi kullandığı sürece sorun olmaz, ama **packed** diyerek bunu garanti altına alıyoruz:
byte dizilimi tam yazdığımız gibi olur.

### 5.3 Başlık (header)
Her paketin başında 6 byte'lık ortak başlık var:

```cpp
struct PacketHeader {
  uint8_t  magic;      // 0xCA  -> "bizim paketimiz"
  uint8_t  version;    // 1     -> paket yapısının sürümü
  uint8_t  type;       // telemetri mi, komut mu
  uint8_t  source;     // 'P', 'C', 'G'
  uint16_t team_id;    // 1000  -> takım numarası
};
```

- **magic + team_id**: başka bir takımın (ya da rastgele bir cihazın) paketi yanlışlıkla gelirse elemek için (X4).
- **version**: `protocol.h`'yi değiştirip sadece bir kartı güncellersen, diğer kart eski yapıyla okur ve
  saçma sayılar görürsün. Sürüm numarası farklıysa paket reddedilir ve hata hemen anlaşılır.
  **Kural: `protocol.h`'de bir alan değiştirirsen `PROTOCOL_VERSION`'ı artır ve iki kartı da yükle.**

### 5.4 `static_assert`
```cpp
static_assert(sizeof(TelemetryPacket) <= 250, "...");
```
Derleme sırasında çalışır. Pakete alan eklerken 250 byte'ı aşarsan kod **hiç derlenmez**. Hatayı uçuşta
değil, masada yakalarsın.

### 5.5 Çözünürlük
Kılavuz "irtifa 0,1 m, basınç 1 Pa, ivme 0,001 m/s² çözünürlükte" diyor. `float` 7 basamak hassasiyet
taşıdığı için bu şartları rahatça karşılar. Yer istasyonu CSV'ye yazarken basamak sayısını ayarlıyor
(`%.1f` = virgülden sonra 1 basamak).

---

## 6. Güvenilirlik: sıra numarası, tekrar deneme, iki seviyeli onay

Komutlar telemetriden daha önemli. Telemetri paketi kaybolursa 250 ms sonra yenisi gelir. Ama hakem
"CAL" dediğinde gönderdiğin komut kaybolursa puan kaybedersin. O yüzden komutlar için ekstra mekanizma var.

### 6.1 Sorun 1: Komut kaybolabilir
Yer istasyonu gönderim callback'inde `FAIL` görürse aynı komutu tekrar yollar (en fazla 4 deneme).

### 6.2 Sorun 2: Aynı komut iki kez işlenebilir
Şu senaryo gerçekten olur: uydu komutu aldı, ACK gönderdi ama ACK yolda kayboldu. Yer istasyonu
"ulaşmadı" sanıp tekrar yollar. Önlem almazsak uydu `CAL`'ı iki kez yapar (ya da ileride bir mekanizmayı
iki kez tetikler!).

Çözüm: her yeni komuta bir **sıra numarası (seq)** veriyoruz. Tekrar gönderimde seq **aynı** kalıyor.
Uydu, son işlediği seq ile aynı numarayı görürse komutu yok sayıyor:

```cpp
if (anyCmdYet && cmd.seq == lastCmdSeq) return;  // bunu zaten yaptım
```

Yer istasyonu açılışta seq'i rastgele bir sayıdan başlatıyor. Böylece istasyon resetlenirse yeni komutu
uydunun hatırladığı eski numarayla karıştırma ihtimali pratikte sıfır oluyor.

### 6.3 Sorun 3: "Ulaştı" ile "yapıldı" farklı şeyler
Uydu her telemetri paketinde `last_cmd_seq` alanını gönderiyor: "en son şu numaralı komutu işledim".
Yer istasyonu böylece iki ayrı onay görüyor:

```
ACK,4711,SENT,P,CAL        ← bilgisayardan komut geldi, gönderildi
ACK,4711,DELIVERED,1       ← uydunun radyosu aldı (1. denemede)
ACK,4711,EXECUTED          ← uydu işledi (telemetride seq=4711 göründü)
```

Bu, yer istasyonu ekranında hakem önünde "komut gitti mi?" sorusunun kesin cevabı.
Hata durumları: `FAILED,NO_RADIO_ACK` (4 denemede ulaşmadı), `FAILED,NOT_EXECUTED`
(ulaştı ama 2 saniyede işlendiği görülmedi), `BUSY` (önceki komut hâlâ bekliyor).

### 6.4 Paket kaybını ölçmek
Uydu her pakette `packet_count`'u 1 artırıyor. Yer istasyonu art arda gelen sayılara bakıyor:
10, 11, 14 geldiyse 12 ve 13 kaybolmuştur. Sonuç her 2 saniyede bir `LNK` satırında:

```
LNK,1000P,480,3,0.6,-52,180,0
     │     │   │  │    │   │   └ filtreye takılan yabancı paket sayısı
     │     │   │  │    │   └ son paketten bu yana geçen ms
     │     │   │  │    └ son RSSI (dBm)
     │     │   │  └ kayıp yüzdesi
     │     │   └ kayıp paket
     │     └ alınan paket
     └ cihaz
```

Sayaç geriye giderse (14'ten sonra 1 gelirse) bu, uydunun resetlendiği anlamına gelir; istasyon uyarı basar.

---

## 7. Yer istasyonu ↔ bilgisayar arasındaki seri protokol

Yer istasyonu ESP32'si sadece bir **köprü**. Grafik, CSV dosyası ve buton paneli bilgisayardaki programın
(Raspberry Pi / Jetson / dizüstü) işi. Aralarında USB seri hat var (115200 baud). Her satırın ilk kelimesi
satırın türünü söylüyor:

| Satır | Anlamı |
|---|---|
| `TLM,1000P,F,12.250,49,1,0.3,24.1,101290,...` | Telemetri. Sütunların sırası açılışta `# TLM,ID,MODE,...` satırında yazıyor |
| `LNK,...` | Bağlantı istatistiği |
| `ACK,...` | Komut durumu |
| `# ...` | İnsan için bilgi; program yok sayabilir |

Bilgisayardan yer istasyonuna komut göndermek için satır yazıp Enter'a basman yeterli:

```
CAL           → PocketQube'a gider
P:CAL         → PocketQube'a gider
C:CAL         → Konteynere gider (MAC'i config.h'ye girildiğinde)
SIM ENABLE
SIM ACTIVATE
SIMP 101250
```

Bilgisayar tarafındaki program (ileride Python ile yazılacak) bu satırları okuyup `TLM` satırlarından
`Flight_1000P.csv` dosyasını üretecek.

> Not: Yer istasyonunda `Serial.readStringUntil()` yerine karakterleri tek tek topluyoruz.
> `readStringUntil` satır sonu gelmezse **1 saniyeye kadar bekler**; o sürede telemetri işlenmez.

---

## 8. Sensörler ve I2C

### 8.1 I2C nedir?
Sadece **iki kabloyla** (SDA = veri, SCL = saat) birçok cihazla konuşmaya yarayan bir veri yolu.
Her cihazın bir **adresi** var. ESP32 "0x68, sen orada mısın?" diye sorar, o adresteki cihaz cevap verir.

| Modül | Çip | I2C adresi |
|---|---|---|
| BMP388 | Bosch BMP388 | 0x77 (veya 0x76) |
| GY-521 | MPU-6050 | 0x68 (AD0 pini 3V3'e bağlıysa 0x69) |
| GY-271 | QMC5883L / HMC5883L / QMC5883P | 0x0D / 0x1E / 0x2C |

Adresler farklı olduğu için üçü de aynı iki kabloya bağlanıyor. Uydu açılışta hattı **tarar** ve bulduğu
adresleri yazar:

```
# I2C taraması: 0x0D 0x68 0x77  (3 cihaz)
```

Bu satır, kablolamanın doğru olup olmadığını anlamanın en hızlı yolu.

### 8.2 Register (yazmaç) kavramı
Sensör çipinin içinde numaralı küçük hafıza hücreleri var. Ayar yapmak için bir hücreye değer yazarsın,
ölçüm okumak için hücreden değer okursun. Hangi hücrenin ne işe yaradığı çipin **datasheet**'inde yazar.

MPU-6050 örneği (`sensors.cpp`):

```cpp
i2cWrite(0x68, 0x6B, 0x01);  // 0x6B (PWR_MGMT_1) hücresine 1 yaz -> uykudan uyan
i2cWrite(0x68, 0x1B, 0x08);  // 0x1B (GYRO_CONFIG) -> ±500 °/s aralığı
i2cRead (0x68, 0x3B, b, 14); // 0x3B'den başlayıp 14 byte oku -> ivme, sıcaklık, jiroskop
```

Okunan değer ham bir sayıdır (-32768 … +32767). Fiziksel birime çevirmek için datasheet'teki ölçek
katsayısına bölüyoruz: ±500 °/s aralığında 65,5 ham birim = 1 °/s.

### 8.3 Sensör notları
- **BMP388**: Ham değeri Pa'ya çevirmek için çipteki kalibrasyon sabitleriyle uzun bir formül gerekiyor.
  Bu yüzden Adafruit kütüphanesini kullanıyoruz. İrtifayı ise kendimiz hesaplıyoruz:
  `h = 44330 × (1 − (P / P0)^0,1903)`. `P0` = yerdeki basınç; `CAL` komutu bunu o anki basınçla değiştirir,
  yani "şu an bulunduğum yer = 0 m" der. Yarışmada rampada hakem isteyince `CAL` gönderilecek.
- **MPU-6050**: Yol haritası haklı olarak uyarıyor: GY-521 modüllerinin çoğu klon. Kod WHO_AM_I'ya bakıp
  0x68 değilse uyarıyor ama çalışmaya devam ediyor. ±4 g aralığı seçtik; çarpma/ayrılma anlarında 4 g
  aşılabilir, uçuş için aralık PDR'de gerekçelendirilmeli.
- **GY-271**: Aynı isimle 3 farklı çip satılıyor. Kod hangisi takılıysa onu buluyor ve yazıyor. QMC5883P
  desteği datasheet'e göre yazıldı ama elimizde test edilmedi; o çip çıkarsa değerleri kontrol et.
  Manyetometre servo, pil ve mıknatıslardan etkilenir; yarışmada bumun ucunda olacak.

### 8.4 Bağlantı
Hepsini **3V3**'e bağla (5V'a değil). Modüllerdeki pull-up dirençleri besleme gerilimine bağlı; 5V ile
beslersen SDA/SCL hattına 5V gelebilir, ESP32'nin pinleri 3,3V'luk.

```
ESP32         BMP388   GY-521   GY-271
3V3   ──────── VCC ──── VCC ──── VCC
GND   ──────── GND ──── GND ──── GND
GPIO21 (SDA) ─ SDA ──── SDA ──── SDA
GPIO22 (SCL) ─ SCL ──── SCL ──── SCL
```

### 8.5 Kendini toparlayan sensör kodu
Bir sensör okunamazsa (kablo gevşedi, sarsıntı) kod onu "bozuk" işaretliyor, telemetrideki `SENSOR_OK`
bitlerinde gösteriyor ve 2 saniyede bir yeniden kurmayı deniyor. Uydu donmuyor, diğer sensörler ve
telemetri devam ediyor. `Wire.setTimeOut(20)` ise kilitlenen bir sensörün tüm döngüyü durdurmasını engelliyor.
Yer istasyonunda `SENSOR_OK` sütunu: 7 = hepsi çalışıyor (1 baro + 2 IMU + 4 manyetometre).

---

## 9. Eski kodun (CamSat1) değerlendirmesi

İyi fikirler vardı, korundu:
- Callback'te veriyi kuyruğa atmak
- `packed` struct
- Reset sonrası durumu koruma fikri (`RTC_NOINIT` + `Preferences`): yarışmada zorunlu (F1, F2, F8),
  ileride uçuş yazılımına bu yeni yapıyla eklenecek.

Düzeltilenler:

| Eski kod | Sorun | Yeni kod |
|---|---|---|
| Yer istasyonu her MAC'ten gelen paketi kabul ediyordu | X4 ihlali, başka takımın paketi karışabilir | MAC + boyut + başlık filtresi |
| Uydu her MAC'ten komut kabul ediyordu | Başkası uydumuza komut gönderebilir | Sadece istasyon MAC'i |
| Komut metninin sonunda `\0` olduğu garanti değildi | `strcmp` bellekte taşabilir | Son byte her zaman `\0` yapılıyor |
| Komut işleme callback içinde | Wi-Fi görevini meşgul eder | Kuyruk + `loop()` |
| `readStringUntil` | 1 sn'ye kadar bloklar | Bloklamayan satır okuma |
| Tekrar deneme yok, tekrarlanan komut koruması yok | Komut kaybolur ya da iki kez işlenir | seq + retry + DELIVERED/EXECUTED |
| Paket kaybı ölçülmüyordu | Menzil testinde veri yok | `LNK` satırı |
| Sensör verisi sabit sayılardı | | Gerçek sensörler |
| İki program tek dosyada `#ifdef` ile | Okuması zor | Ayrı klasörler, ortak kod `common/` |
| `while(true);` ile takılma | Kart sessizce ölür | 3 sn sonra yeniden başlatma |

---

## 10. Test adımları (sırayla)

1. **MAC'ler.** Her iki karta `mac_finder` yükle, `config.h`'ye yaz.
2. **Sadece haberleşme.** Sensörler takılı değilken uyduyu ve istasyonu yükle. İstasyonda `TLM` satırları
   gelmeli (sensör değerleri 0, `SENSOR_OK` = 0). Bu, ESP-NOW'un kendi başına çalıştığını kanıtlar.
3. **Komut.** İstasyon monitöründe `CAL` yaz. `SENT → DELIVERED → EXECUTED` sırasını gör. `TLM`'deki
   `COMMAND_COUNT` 1 artmalı, `CMD_ECHO` = `CAL` olmalı.
4. **Kayıp testi.** Uyduyu birkaç saniye kapat, aç. `LNK`'de "sayaç geri gitti" uyarısını gör.
   Kapalıyken `CAL` gönder: `FAILED,NO_RADIO_ACK` görmelisin.
5. **Sensörleri tek tek ekle.** Her eklemeden sonra I2C taramasına bak.
6. **Değerleri doğrula.** Kart masada dururken ivmenin bir ekseni ≈ 9,8 m/s², jiroskop ≈ 0 olmalı.
   Kartı 1 m kaldırınca irtifa ≈ 1 m artmalı (önce `CAL`). Manyetometreyi döndürünce X/Y değişmeli.
7. **Simülasyon.** `SIM ENABLE`, `SIM ACTIVATE`, `SIMP 100000` → `MODE` = `S`, basınç 100000 olmalı.
   Sadece `SIM ACTIVATE` (ENABLE olmadan) gönderirsen mod değişmemeli.
8. **Menzil.** Koridor/bahçe: 10 m, 50 m, 100 m... her noktada 1 dakika bekle, `LNK` satırlarını kaydet.

---

## 11. Sorun giderme

| Belirti | Olası sebep |
|---|---|
| Hiç `TLM` gelmiyor, uydu `tx fail` artıyor | MAC yanlış yazılmış · kanallar farklı · anten takılı değil |
| Uydu `tx ok` artıyor ama istasyon basmıyor | İstasyonda `POCKETQUBE_MAC` yanlış · `TEAM_ID`/`PROTOCOL_VERSION` iki kartta farklı (`LNK`'nin son sütunu artıyor mu bak) |
| `Peer eklenemedi: ESP_ERR_ESPNOW_EXIST` | Aynı MAC iki kez eklenmiş |
| `esp_now_send: ESP_ERR_ESPNOW_NOT_FOUND` | Göndermeden önce peer eklenmemiş |
| I2C taramasında 0 cihaz | SDA/SCL ters · GND ortak değil · besleme yok |
| BMP388 bulunamadı ama taramada 0x77 var | Modül BMP280 olabilir (adresi aynı, kütüphane farklı) |
| Yükleme sırasında "Failed to connect" | BOOT tuşuna basılı tutarak yükle · USB kablosu sadece şarj kablosu olabilir |
| Rastgele resetler | USB portu yeterli akım vermiyor (radyo gönderirken akım çeker) |

---

## 12. Sonraki adımlar (yol haritasına göre)

1. ~~**Bilgisayar tarafı (Python)**~~ → yazıldı, bkz. Bölüm 14.
2. **Konteyner (üçüncü kart):** `config.h`'ye `CONTAINER_MAC` gir, uydu kodunu `DEVICE_ROLE 'C'` ile derle.
   İstasyon iki cihazı ayrı ayrı sayıyor zaten. Konteynerin kendi telemetri paketi (`BATT_V`, `BATT_I`, `STATE`) ayrı struct olacak.
3. **ESP32-S3'e geçiş:** `board = esp32-s3-devkitc-1`, I2C pinleri 8/9, ikinci hat `Wire1` 17/18. ESP-NOW kodu aynen çalışır.
4. **Reset dayanımı:** `packet_count`, `command_count`, kalibrasyon basıncı ve durum `RTC_NOINIT` + FRAM'de saklanacak.
5. **Long Range (LR) modu:** `esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_LR)` menzili artırabilir.
   Ama yol haritası uyarıyor: FRR'de hakem standart radyoyla test ediyor. İki modu da test et, LR için komiteye yazılı sor.
6. **Şifreleme (isteğe bağlı):** ESP-NOW, PMK/LMK anahtarlarıyla paketleri şifreleyebilir
   (`peer.encrypt = true`, `peer.lmk = ...`). Kurallar istemiyor; ama başka takımın yanlışlıkla bizim
   uyduya komut göndermesine karşı ek bir koruma olur.

---

## 13. Bu kodda geçen C++ kavramları (hızlı başvuru)

| Kavram | Örnek | Açıklama |
|---|---|---|
| `#pragma once` | başlık dosyalarının başı | Dosya iki kez dahil edilirse ikinciyi yok say |
| `static` (dosya seviyesinde) | `static uint32_t packetCount` | Değişken sadece bu `.cpp` dosyasından görünür |
| `static` (fonksiyon içinde) | `static uint32_t nextSendMs` | Fonksiyon bittiğinde silinmez, değerini korur |
| `const uint8_t mac[6]` | | Değiştirilemeyen dizi |
| `struct X x = {};` | | Tüm alanları sıfırla |
| `memcpy(&a, &b, n)` | | n byte'ı olduğu gibi kopyala |
| `(const uint8_t*)&p` | | "p'nin adresini byte dizisi gibi gör": struct'ı radyoya byte olarak verir |
| `sizeof(p)` | | p'nin byte cinsinden boyutu |
| `enum : uint8_t` | `MsgType` | Sayılara isim ver, 1 byte'ta tut |
| `1 << 2` | `SENSOR_MAG` | Bit kaydırma = 4; bayrakları tek byte'ta toplamak için |
| `a \| b`, `a & b` | `sensor_ok` | Bitleri birleştir / kontrol et |
| `millis()` | | Açılıştan beri geçen ms. `delay` yerine zamanlama için |
| `(int32_t)(millis() - t) >= 0` | | `millis()` 49 günde sıfıra döner; bu yazım o anda bile doğru çalışır |
| `Serial.printf("%.1f", x)` | | `%d` tam sayı, `%lu` unsigned long, `%.1f` 1 basamaklı ondalık, `%s` metin, `%c` karakter |

---

## 14. Python yer istasyonu (`gcs/`)

ESP32 sadece köprü; ekrandaki her şeyi bilgisayardaki bu program yapıyor.

### 14.1 Çalıştırma
```
cd gcs
pip install -r requirements.txt
python main.py --demo     # önce böyle dene: donanım gerekmez
python main.py            # gerçek ESP32: portu seç -> Bağlan
```
**Dikkat:** Bir seri portu aynı anda tek program açabilir. PlatformIO'nun seri monitörü açıksa
GCS bağlanamaz ("erişim reddedildi"). Önce monitörü kapat.

### 14.2 Dosyalar ve görevleri
```
link.py       SerialLink : COM portu okuyan arka plan thread'i -> satır kuyruğu
              DemoLink   : aynı satırları üreten sahte uydu (10 s rampa, 670 m tepe, 4 m/s iniş)
telemetry.py  parse_line : "TLM,..." -> sözlük
              FlightRecorder : resmi CSV + ham kayıt
main.py       pencere, grafikler, butonlar
config.py     TEAM_ID, baud, yazı boyutu
```

Mimari firmware'dekinin aynısı: **okuyan thread → kuyruk → arayüz zamanlayıcısı**.
Seri porttan okumak beklemeli bir iş; arayüzle aynı thread'de yapılsa pencere donardı.
Arayüz 50 ms'de bir kuyruğu boşaltıyor, 250 ms'de bir grafikleri yeniliyor.

### 14.3 Arayüzde ne var?
- **Durum kutuları (PocketQube / Konteyner):** bağlantı (1,5 s paket gelmezse KOPUK), RSSI (yeşil/turuncu/kırmızı),
  alınan/kayıp paket, mod, durum, irtifa, komut sayısı, son komut, sensör sağlığı.
- **Grafikler:** PQ için irtifa, sıcaklık, basınç, dönüş hızı, ivme, manyetometre; konteyner için ilk üçü.
- **Komutlar:** hedef seç, CAL / ARM / SIM ENABLE / SIM ACTIVATE / SIM DISABLE / MEC veya serbest komut.
  Komut geçmişi her komutun durumunu renkle gösterir: gri gönderildi → turuncu ulaştı → **yeşil İŞLENDİ** /
  kırmızı başarısız (Bölüm 6'daki iki seviyeli onay).
- **Simülasyon (GS8):** "Basınç dosyası" ile profili yükle, önce SIM ENABLE + SIM ACTIVATE gönder,
  sonra "SIMP başlat": her saniye bir `SIMP <değer>` gider. Dosyadaki her satırın son sayısı basınç kabul edilir,
  `#` ile başlayan satırlar atlanır; yarışmanın vereceği dosya biçimi kesinleşince `load_pressure_profile` kontrol edilmeli.
- **CSV'leri USB'ye kaydet:** USB belleği seç, `Flight_1000C.csv` ve `Flight_1000P.csv` yazılır (GS13).

### 14.4 CSV dosyaları
Sütunlar kılavuzdaki **resmi sırada**. Henüz ölçmediğimiz alanlar (GNSS, gerilim, akım, güneş paneli,
IMAGE_STABILIZATION, SCIENCE_EXP) şimdilik **boş** ama sütun başlıkları dosyada var; puan kâğıdı doğru başlıkları ayrıca puanlıyor.
Yeni sensör eklendiğinde üç yer değişecek: `protocol.h` (paket), firmware `printTelemetry` (TLM satırı),
`telemetry.py` (`TLM_FIELDS` ve `to_csv_row`).

Program açık olduğu sürece her şey **anında** `gcs/kayitlar/<tarih_saat>/` klasörüne de yazılıyor:
- `Flight_1000P.csv`, `Flight_1000C.csv`
- `ham_seri_kayit.txt`: ESP32'den gelen **her satır** zaman damgasıyla (kara kutu; PFR ve hata ayıklama için)

Program çökse bile o ana kadarki veri kaybolmaz.

### 14.5 Bilinen sınırlar / sıradaki işler
- Firmware aynı anda tek bekleyen komut tutuyor. Simülasyonda SIMP'yi sadece seçili hedefe yolluyoruz;
  PQ ve konteynere aynı anda SIMP gerekiyorsa firmware'de cihaz başına ayrı bekleyen komut yapılmalı.
- Mark Walker çantasında klavye/fare yasak: butonlar ileride Teensy kokpit panelinden gelecek
  (Teensy USB ile satır gönderebilir, aynı `send_command` yolu kullanılır).
- 3B yönelim ve GPS haritası GNSS/yönelim verisi gelince eklenecek.

---

## 15. ApigTech yer istasyonu arayüzü ile kullanım (`ground_station_apig`)

Takımın `ApigTech-Uydu-Yazilim/uydu_aras_duzeltilmis/uydu_aras` arayüzü, TEKNOFEST/TÜRKSAT formatında
**17 alanlı** telemetri satırı bekliyor ve komutları `CMD,PING` gibi yolluyor. Bizim yer istasyonu
firmware'inin bu "lehçeyi" konuşan ikinci bir sürümü var. ESP-NOW tarafı, uydu kodu ve paketler
**aynı**; değişen tek şey ESP32'nin USB'den bilgisayara yazdığı satırların biçimi.

```
src/ground/main.cpp          ESP-NOW çekirdeği (iki sürümde ortak)
src/ground/output.h          "olay oldu" fonksiyonları (outTelemetry, outCmdExecuted, ...)
src/ground/output_native.cpp bizim GCS için:     TLM,... / LNK,... / ACK,<seq>,...
src/ground/output_apig.cpp   ApigTech için:      17 alan / #GS,... / ACK,<FİİL>,...
```
Hangi dosyanın derleneceğini `platformio.ini`'deki `build_src_filter` seçiyor. Bu, yazılımda sık kullanılan
bir desen: **çekirdeği değiştirmeden çıkış biçimini değiştirmek** (adapter).

### 15.1 Adımlar
1. Uyduya her zamanki kodu yükle:
   ```
   pio run -e satellite -t upload --upload-port COM6
   ```
2. Yer istasyonu kartına **apig** sürümünü yükle:
   ```
   pio run -e ground_station_apig -t upload --upload-port COM5
   ```
3. PlatformIO seri monitörü açıksa **kapat** (port tek programa açılır).
4. Arayüzü başlat:
   ```
   cd ApigTech-Uydu-Yazilim/uydu_aras_duzeltilmis/uydu_aras
   python ground_station.py
   ```
5. **Ayarlar**: port = yer istasyonu kartının COM'u, baud = **115200**, takım no = `config.h`'deki `TEAM_ID`.
   Sonra **Bağlan**.
6. **SAATİ KUR**'a bas (aşağıda neden), sonra **PING** ve **STATUS** ile haberleşmeyi dene.
7. **Simülasyon** sekmesi: mavi silindir uydunun duruşunu gösterir. Uyduyu (MPU-6050 + GY-271 takılıyken)
   elinde eğip döndürünce silindir de döner.

### 15.2 Alanlar nereden geliyor?

| Arayüz alanı | Kaynak |
|---|---|
| PAKET_NUMARASI | uydunun `packet_count`'u |
| UYDU_STATUSU | uydunun `state` alanı (durum makinesi henüz yok → hep 0 "UÇUŞA HAZIR") |
| HATA_KODU | `----` → bu donanım ARAS alarmlarını üretmiyor; arayüz lambaları kendi hesaplıyor ("ekran") |
| GONDERME_SAATI | yer istasyonu ESP32'sinin saati (SAATİ KUR ile kurulur). Kurulmadıysa `00/00/0000` + görev süresi; arayüz "RTC kurulmamış" der |
| BASINC, YUKSEKLIK, SICAKLIK | BMP388 (yükseklik CAL ile sıfırlanır) |
| INIS_HIZI | yer istasyonu irtifa değişiminden hesaplıyor (pozitif = alçalma), yumuşatılmış |
| PIL, GPS (enlem/boylam/irtifa) | **0** – bu donanımda yok. GPS lambası bu yüzden kırmızı |
| PITCH, ROLL | MPU-6050 ivmesinden (yer çekiminin yönü). Sadece kart sabitken doğru |
| YAW | GY-271 manyetometreden (kalibrasyonsuz, yaklaşık) |
| RHRHRH | `------` |
| TAKIM_NO | `TEAM_ID` |
| `#GS,...` | bağlantı istatistiği (alınan, kayıp, RSSI); arayüzün Teşhis sekmesinde görünür |
| `\|IMU,...` (satır sonu) | ham ivme / jiro / manyetometre, sensör bitleri, RSSI. Resmi pakette olmadığı için 17 alandan sonra `\|` ile eklenir; arayüz bunu "Anlık telemetri" tablosunda gösterir, **CSV'ye yazmaz** |

### 15.3 Komutlar
Arayüz `CMD,FİİL,...` gönderir. Yer istasyonu `CMD,` önekini atar, virgülleri boşluğa çevirir ve komutu
ESP-NOW ile uyduya yollar (`CMD,SEP,ARM` → `SEP ARM`). Uydu komutu işleyince (telemetrideki
`last_cmd_seq`) arayüzün beklediği cevap basılır:

| Arayüz gönderir | Cevap |
|---|---|
| `CMD,PING` | `ACK,PING,<uydunun çalışma süresi sn>` |
| `CMD,STATUS` | `ACK,STATUS,<durum>,NONE,NONE,0,0,0,NO_RPM,0` (mekanizma/motor/SD yok) |
| `CMD,SEP,ARM` / `CMD,APAM,ARM` | `ACK,SEP,ARMED` / `ACK,APAM,ARMED` |
| diğerleri (`SEP,EXEC`, `MOTOR,...`) | `ACK,<FİİL>,OK` → uydu aldı, saydı, CMD_ECHO'ya yazdı; **mekanizma yok** |
| `CMD,TIME,...` | yer istasyonu **kendisi** cevaplar: `ACK,TIME,SET` (uyduya gitmez) |
| uyduya ulaşmazsa | `NAK,<FİİL>,NO_RADIO_ACK` veya `NAK,<FİİL>,NOT_EXECUTED` |
| önceki komut bekliyorsa | `NAK,<FİİL>,BUSY` |

Uydu kodunda ayrılma, APAM ve motor mekanizmaları olmadığı için o butonlar şimdilik sadece
**haberleşme testidir**: komutun gidip işlendiğini gösterir, bir şey hareket ettirmez.

### 15.4 Dikkat
- ApigTech arayüzünün bu sürümünde varsayılan hedef "UÇUŞ" firmware'i (`CMD,SEP,ARM` → `CMD,SEP,EXEC`).
  Bizim kod iki aşamayı da kabul ediyor.
- Arayüz CSV'ye **ESP32'den gelen satırı aynen** yazıyor. O yüzden CSV'de GPS/pil sütunları 0 olacak.
- Bizim GCS'e (`gcs/main.py`) geri dönmek için yer istasyonuna tekrar `ground_station` ortamını yükle.

---

## 16. Enes'in yer istasyonu ile kullanım (`ground_station_enes`)

Enes'in `ApigTech-Uydu-Yazilim/YerIstasyonu_Simulasyon` yer istasyonu (`gs_gui.py`, `gs_console.py`),
yer istasyonu ESP32'sini bir **köprü** olarak görür. USB'de yalnızca şu satırları konuşur
(`docs/02_Mesaj_Katalogu.md` bölüm 5):

| Yön | Satır | Bizim karşılığımız |
|---|---|---|
| ESP32 → PC | `RX,P,<RSSI>,<TLM-P satırı>` | Uydunun binary paketi Enes'in 32 alanlı TLM-P satırına çevrilir |
| ESP32 → PC | `TXR,<sıra>,OK\|FAIL` | Komut uydunun radyosuna ulaştı mı (ESP-NOW onayı) |
| ESP32 → PC | `BR,<süre>,<kanal>,<alınan>,<iletilen>,<iletilemeyen>` | Saniyede bir köprü durumu |
| PC → ESP32 | `TX,<sıra>,P,CMD,1000P,<KOMUT>,...` | `CMD,1000P,` atılır, komut uyduya gider |

Enes'in yer istasyonu bunların dışındaki **her satırı hata** sayar. Bu yüzden bu ortam
`-D GS_PROTOCOL_ONLY` ile derlenir ve `# ...` bilgi satırları (`include/log.h` → `LOGF`) basılmaz.

**Tasarım farkı:** Enes'in planında uydular telemetriyi doğrudan ASCII satır olarak yollar, köprü sadece
`RX,P,<rssi>,` ekler. Bizim uydumuz 86 baytlık binary paket yolluyor; çeviriyi yer istasyonu ESP32'si
(`src/ground/output_enes.cpp`) yapıyor. Uydu koduna dokunulmadı.

### 16.1 Alanlar

| TLM-P alanı | Kaynak |
|---|---|
| MODE, MISSION_TIME, PACKET_COUNT, COMMAND_COUNT, CMD_ECHO | uydu paketi |
| ALTITUDE, TEMPERATURE, PRESSURE | BMP388 |
| ROT_RATE, ACCEL, MAG (X/Y/Z) | MPU-6050, GY-271 — **kılavuz eksenine çevrilmiş** (aşağıda) |
| MECH_STATE | uydu paketi (şimdilik `00`) |
| VOLTAGE, CURRENT, GNSS_*, SOLAR_1/2, IMAGE_STABILIZATION_*, SCIENCE_EXP | donanım yok: `0` / `00:00:00` |

**Eksen çevirisi:** Kılavuz +Z'yi aşağı (nadir) tanımlıyor; kart dururken `ACCEL_Z ≈ −9,81` olmalı.
Masadaki kartta sensörün +Z'si yukarı baktığı için (x, −y, −z) çevirisi yapılıyor (`AXIS_SIGN`).
Sensörler PocketQube'a monte edilince montaja göre güncellenmeli.

### 16.2 Komutlar
Enes'in yer istasyonu komutları gönderilmeden önce doğruluyor. PocketQube'a (P) gidebilenler:
`CAL`, `ST`, `SIM`, `SIMP`, `MEC` (SP1/SP2/BOOM), `CAM`, `REC`. `ARM` yalnız konteynere.

CAL ve ST'nin PocketQube'a gitmesi için Enes'in klasöründe şunlar değiştirildi (takımla paylaşılmalı):
- `cansat_gs/protocol.py`: CAL ve ST hedefi `"C"` → `"CP"`
- `gs_console.py`: `cal p`, `st p` yazılabiliyor (hedef verilmezse eskisi gibi konteyner)
- `cansat_gs/dashboard.py`: "ST PQ" ve "CAL PQ" düğmeleri
- `tests/test_protocol.py`: "PQ'ya CAL gönderilemez" testi, "PQ'ya ARM gönderilemez" olarak güncellendi

ST PocketQube'da sadece komut yolunu sınar: uyduda saat yok ve TLM-P'deki tek saat alanı GNSS_TIME.

### 16.3 Yönelim sekmesi
`cansat_gs/yonelim_widget.py` (yeni) sağ sütuna **Yönelim** sekmesi ekler:
pusula (PQ yönü + kamera hedef yönü), basit 3B duruş (turuncu yüz −Y / PQ yönü, koyu yüz +Z / kamera)
ve dönme, ivme, manyetometre grafikleri. "Büyük pencerede aç" aynı görünümü ayrı pencerede açar.
Pitch/roll ivmeölçerden, yaw manyetometreden (Enes'in `dashboard_model.py` hesabı).

### 16.4 Bilinen sınırlar
- Uydu resetlenince PACKET_COUNT sıfırlanır; Enes'in yer istasyonu bunu "F1 HATA" olarak gösterir (doğru tespit:
  reset dayanımı henüz eklenmedi).
- GNSS / pil 0 olduğu için ilgili uyarılar (ör. pil düşük) bir kez çıkar.

---

## 17. Üçüncü kart: konteyner

| Kart | Port | MAC | Ortam |
|---|---|---|---|
| Uydu (PocketQube) | COM5 | 24:0A:C4:DC:7C:0C | `satellite` |
| Konteyner | COM8 | B4:BF:E9:0F:41:6C | `container` |
| Yer istasyonu | COM7 | A8:03:2A:61:7F:BC | `ground_station` / `_apig` / `_enes` |

- Konteyner, uydu ile **aynı programı** çalıştırır; tek fark kimliğinin `'C'` olması
  (`platformio.ini` → `-D ROLE_CONTAINER`, `config.h` → `DEVICE_ROLE`). Sensör takılı değilse değerler 0 gelir.
- Yer istasyonu `config.h`'deki `CONTAINER_MAC` sıfır değilse konteyneri peer olarak ekler (X3/X4/X5).
- Yer istasyonu her cihazın komutunu **ayrı** takip eder: konteynere CAL giderken PocketQube'a BOOM gönderilebilir.
  Aynı cihaza önceki komut bitmeden ikincisi gelirse "meşgul" (BUSY) cevabı döner.
- Konteynerin uçuş durum makinesi (ASCENT, APOGEE, PQ_RELEASE) ve bırakma mekanizması henüz yok:
  STATE hep `LAUNCH_PAD`, MECH_STATE `00`. ARM, CAL, ST, MEC REL komutları alınır, sayılır ve yankılanır.
