# Lapidary Home

ESP8266 (NodeMCU) kartlarından oluşan, buluta, Raspberry Pi'ye ya da Home
Assistant'a ihtiyaç duymayan küçük bir ev otomasyonu sistemi. Kartlar kendi
aralarında bir **mesh** ağı kurar; telefon herhangi bir karta bağlanıp tek bir
sayfadan **bütün** cihazları görür ve yönetir. İlk cihaz türü motorlu perdedir.

- Tek bir kart da tek başına çalışır: modem ya da başka kart gerekmez.
- Kartların sunduğu, telefona uygun bir web sayfası var; ayrıca **Lapidary
  Home** Android uygulaması (`lapidary-home-android`) evi internetten yönetir.
- İstenirse bir kart ev Wi-Fi'ına **köprü** olur; o zaman evdeki telefonlar
  da sisteme ev ağından ulaşır. Köprüye bir **origin** sunucusu verilirse
  bütün cihazlar internet üzerinden de yönetilir (bkz. *İnternetten yönetim*).
- Mesajlaşma, yeni cihaz türleri eklenebilsin diye küçük bir JSON protokolüyle
  yapılır: [docs/protocol.md](docs/protocol.md).

## Malzemeler (perde düğümü başına)

- NodeMCU v2 (ESP8266, ESP-12E/F)
- 28BYJ-48 5 V step motor + ULN2003 sürücü kartı
- 5 V adaptör (en az 1 A önerilir)
- Basmalı düğme (normalde açık)
- İsteğe bağlı: 470 µF / 10 V (veya üstü) elektrolitik kondansatör

## Bağlantılar

```
5 V adaptör (+) ──┬──────────────► ULN2003  "+" (5–12V)
                  └──────────────► NodeMCU  VIN
5 V adaptör (−) ──┬──────────────► ULN2003  "−"
                  └──────────────► NodeMCU  GND      ← ortak toprak şart

NodeMCU D1 (GPIO5)  ──► ULN2003 IN1
NodeMCU D2 (GPIO4)  ──► ULN2003 IN2
NodeMCU D5 (GPIO14) ──► ULN2003 IN3
NodeMCU D6 (GPIO12) ──► ULN2003 IN4

NodeMCU D7 (GPIO13) ──► düğme ──► GND
```

- **Ortak GND:** Adaptörün eksi ucu hem ULN2003'e hem NodeMCU'nun GND'sine
  gitmeli. Toprak ortak değilse motor düzgün dönmez.
- **Motor:** 28BYJ-48'in beyaz soketi ULN2003 kartına doğrudan takılır.
- **Düğme:** Bir ucu D7'ye, diğeri GND'ye. Dahili pull-up kullanılır, dış
  direnç gerekmez; yazılım 40 ms parazit süzmesi (debounce) yapar.
- **Kondansatör (isteğe bağlı):** 470 µF'ı ULN2003 kartının "+" ve "−"
  uçlarına, kartın yakınına bağlayın (uzun bacak / işaretsiz taraf "+").
  Motor kalkışlarında 5 V hattındaki çökmeyi ve ESP'nin yeniden başlamasını
  önler.
- **USB ile birlikte:** Kart adaptöre bağlıyken USB'yi de takacaksanız,
  NodeMCU'nuzun USB 5 V hattında diyot olduğundan emin olun; emin değilseniz
  yükleme sırasında adaptörü ayırın.
- Motor dururken bobinlerin akımı kesilir (redüktör perdeyi tutar), böylece
  motor ve sürücü ısınmaz.

## Derleme ve ilk yükleme

PlatformIO gerekir.

```sh
pio run -e nodemcuv2                 # derle
pio run -e nodemcuv2 -t upload       # USB ile yükle (ilk sefer)
pio device monitor                   # seri çıktı, 115200 baud
```

Seri çıktıda düğüm kimliği, mesh adresi (`AP 10.x.y.1`) ve mDNS adı görünür.

Varsayılan mesh ayarları `include/config.h` içindedir:

| Ayar          | Varsayılan       |
|---------------|------------------|
| Ağ adı (SSID) | `LapidaryHome`   |
| Şifre         | `lapidary-home`  |
| Kanal         | `6`              |

Bunlar sonradan web arayüzünden değiştirilebilir.

## İlk kurulum

1. Kartı adaptörle çalıştırın.
2. Telefonda Wi-Fi listesinden **LapidaryHome** ağına bağlanın
   (şifre `lapidary-home`). Android "Bu ağda internet yok" derse
   **bağlı kal**ı seçin.
3. Çoğu telefonda bağlanınca sayfa kendiliğinden açılır. Açılmazsa tarayıcıya
   herhangi bir adres yazın (ör. `http://perde.ev`) ya da seri çıktıdaki
   `http://10.x.y.1/` adresini kullanın.
4. Perde kartında **Kalibrasyon ve ayarlar**ı açın:
   - **Ad:** ör. "Salon perdesi" yazıp **Adı kaydet**.
   - Kalibrasyonu aşağıdaki gibi yapın.

## Kalibrasyon

1. ◀ / ◀◀ / ▶ / ▶▶ düğmeleriyle perdeyi **tam kapalı** konuma getirin
   (◀ 256, ◀◀ 2048 yarım adım). Gerekirse **Dur**.
2. **Burası kapalı**ya basın.
3. **▶** yönünde perdeyi **tam açık** konuma götürün.
4. **Burası açık**a basın. Artık kaydırıcı, **Aç / Kapat / Dur** ve düğme çalışır.

▶ perdeyi kapatıyorsa: **Yönü ters çevir**i işaretleyip **Motor ayarlarını
kaydet**e basın (kalibrasyon sıfırlanır) ve baştan başlayın.

Uçlardan biri sonradan biraz kayarsa yalnızca o ucu yeniden ayarlamak
yeterli: perdeyi o uca getirip ilgili düğmeye basın. "Burası kapalı" açık ucu
fiziksel yerinde bırakır.

Hız 100–1200 yarım adım/sn (varsayılan 800), ivme 100–3000 (varsayılan 600).
1200'ün üstünde 28BYJ-48 5 V'ta adım kaçırır.

Kalibrasyon başka bir düğümün sayfasından da yapılabilir: komutlar mesh
üzerinden ilgili düğüme gider.

## Fiziksel düğme

- Perde hareket ediyorsa: **durur**.
- Duruyorsa: **son hareketin tersine** gider. O uçta zaten duruyorsa diğer
  yöne gider.

Yani art arda basışlar: aç → dur → kapat → dur → aç … Web'den ya da başka
düğümden verilen komutlar da "son yön"ü günceller. Kalibrasyon yapılmamışsa
düğme hiçbir şey yapmaz.

## Yeni düğüm eklemek

1. Yeni karta aynı yazılımı USB ile yükleyin.
2. Mesh ayarlarını değiştirdiyseniz yeni kart varsayılanlarla açılacağı için
   önce kendi ağına (`LapidaryHome`) bağlanıp **Mesh ağı** bölümünden aynı ağ
   adı / şifre / kanalı girin; ya da `include/config.h` içindeki varsayılanları
   kendi ayarlarınızla değiştirip öyle derleyin.
3. Kartı çalıştırın. Birkaç saniye içinde diğer düğümlere bağlanır ve tüm
   sayfalarda yeni bir kart olarak görünür.

Düğümler birbirlerinin menziline girdikçe zincir kurar; telefon hangisine
bağlıysa ondan hepsini yönetir. ESP8266 her düğümde en fazla 4 bağlantı
kabul eder (telefonlar ve alt düğümler birlikte sayılır).

Mesh'i bulamayan, yalnız kalmış bir düğüm (ör. köprü mesh'i başka kanala
taşırken kapalıydı) birkaç dakikada bir tüm kanalları tarar ve kendi mesh'ini
bulursa o kanala geçer.

## Ev Wi-Fi köprüsü (isteğe bağlı)

1. Modeme en yakın düğümün kartında **Ev Wi-Fi köprüsü**ne modem ağ adını ve
   şifresini girip **Köprüyü kaydet**e basın. Düğüm yeniden başlar.
2. Modemin kanalı mesh kanalından farklıysa köprü, ~20 sn sonra tüm düğümlere
   yeni kanalı bildirir; hepsi yeniden başlar ve modemin kanalına geçer.
3. Evdeki telefon/bilgisayardan `http://lapidary-home.local/` adresine ya da
   modemin köprüye verdiği IP'ye (kartta "Köprü: … bağlı · 192.168.x.y")
   girin. Modeminizde köprüye sabit IP vermek, mDNS desteklemeyen telefonlar
   için kolaylık sağlar.

Notlar:

- Evde **tek** köprü yeterli.
- Modem kanalını değiştirirse (otomatik kanal), köprü yeniden başladığında
  mesh'i yeni kanala taşır.
- Köprüyü kapatmak için ağ adını boş bırakıp kaydedin.
- Köprü modemin internetini mesh'e taşımaz; yalnızca sayfaya ev ağından
  erişim sağlar.

## İnternetten yönetim (origin)

Köprü düğümü, ayarlanan **origin** sunucusuna (varsayılan
`https://home.lapidary.me`; `origin/` klasöründeki sunucu herkes tarafından
kurulabilir) sürekli açık bir WebSocket bağlantısı kurar. Uygulama evi bu
sunucu üzerinden görür ve yönetir. Ayrıntılar: [docs/cloud.md](docs/cloud.md).

**Uygulamayla (önerilen):** Lapidary Home → *Ev kur*. Uygulama telefonu
`LapidaryHome` ağına bağlar, köprü olacak düğümü, ev Wi-Fi'ını, şifresini ve
origin'i sorar, evin kimliğini ve anahtarını üretip karta yazar, sonra evi
origin'e kaydeder.

**Web sayfasından:** Modeme en yakın düğümün kartında *Ev Wi-Fi ve internet*
bölümüne modem adını, şifresini ve origin'i girip **Köprüyü kaydet**e basın.
Sayfa bir **eşleştirme kodu** (`lhome:1:…`) gösterir; uygulamada *Ev ekle →
Kod ile* bu kodu girin. Kod, düğümün kendi ağına bağlıyken o düğümün sayfasında
her zaman görünür. Kodu bilen evi yönetebilir; paylaşırken dikkat edin.

Notlar:

- Origin'e yalnızca köprü bağlanır; diğer düğümler mesh üzerinden ulaşır.
- Bağlantı durumu kartın düğüm bilgisinde görünür: *modem bekleniyor*,
  *bağlanıyor*, *bağlı* ya da *origin reddetti* (ev henüz uygulamaya
  eklenmedi veya anahtar yanlış; köprü 30 sn'de bir yeniden dener).
- Köprü origin'e TLS'siz, düz WebSocket ile (80 portu) bağlanır: TLS,
  mesh ve web sunucusunun yanında ESP8266'nın belleğine sığmıyor. Güvenliği
  protokol kendisi sağlar: iki taraf evin anahtarıyla HMAC el sıkışması
  yapar, sonraki her mesaj bağlantıya özel anahtarla ChaCha20 ile şifrelenip
  HMAC ile mühürlenir. Araya giren mesajları okuyamaz, değiştiremez, tekrar
  oynatamaz. Anahtar ağdan hiç geçmez.
- İnternetten gelen komutlar cihaz komutları, `rename` ve `restart` ile
  sınırlıdır; köprü, mesh ve origin ayarları yalnız yerelden değişir.
- Motor dönerken köprü yeni bağlantı başlatmaz (bağlanma işlemciyi kısa
  süre bloke eder). Kart 160 MHz'te çalışır.
- Origin'i kapatmak için alanı boş bırakıp köprüyü kaydedin.

## Mesh ayarlarını değiştirmek

Sayfanın altındaki **Mesh ağı (tüm düğümler)** bölümünden ağ adı, şifre ve
kanal değiştirilebilir. Değişiklik o an çevrimiçi olan tüm düğümlere gider ve
hepsi yeniden başlar. O sırada kapalı olan bir düğüm yeni ad/şifreyi
öğrenemez; onu kendi (eski) ağına bağlanarak ayrıca ayarlamanız gerekir.
Varsayılan şifreyi değiştirmeniz önerilir: ağa bağlanan herkes cihazları
yönetebilir.

## Yazılım güncelleme

- **Web'den:** `pio run -e nodemcuv2` ile derleyin; sayfanın altındaki
  **Yazılım güncelleme (bu düğüm)** bölümünden
  `.pio/build/nodemcuv2/firmware.bin` dosyasını seçip yükleyin. Yalnızca
  sayfasını açtığınız düğüm güncellenir.
- **ArduinoOTA:** Bilgisayar düğümün mesh ağına ya da köprü üzerinden ev
  ağına bağlıyken:

  ```sh
  pio run -e ota -t upload --upload-port 10.x.y.1    # veya lapidary-xxxx.local
  ```

  OTA şifresi mesh şifresidir. Mesh şifresini değiştirdiyseniz
  `platformio.ini` içindeki `--auth=` değerini de güncelleyin.

Güncelleme başlarken motor durur.

## Proje yapısı

| Dosya | İçerik |
|-------|--------|
| `include/config.h` | Pinler, mesh varsayılanları, zamanlamalar |
| `src/main.cpp` | Mesh, köprü, kanal eşitleme, LHP mesajları, ana döngü |
| `src/protocol.*` | LHP sabitleri, cihaz tablosu, komut sonuçları |
| `src/device.h` | Tüm cihaz türlerinin uyguladığı arayüz |
| `src/curtain.*` | Step motor, kalibrasyon, fiziksel düğme |
| `src/settings.*` | EEPROM'da kalıcı ayarlar (1.0.x ayarları otomatik taşınır) |
| `src/cloud.*` | Köprünün origin bağlantısı (WebSocket, ChaCha20 + HMAC mühürlü) |
| `src/web.*`, `src/web_ui.html` | HTTP API ve web arayüzü |
| `docs/protocol.md` | Lapidary Home Protocol |
| `docs/cloud.md` | Köprü ↔ origin ↔ uygulama protokolü |
| `origin/` | Origin sunucusu (Go), sunucu paketi ve `fake-bridge` simülatörü |

Flaş aşınmasını azaltmak için ayarlar yalnızca motor durduğunda ya da bir ayar
değiştiğinde, ve gerçekten değişen bir şey varsa yazılır.
