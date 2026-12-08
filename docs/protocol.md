# Lapidary Home Protocol (LHP) v1

Lapidary Home düğümleri birbirleriyle painlessMesh üzerinden JSON mesajlarla
konuşur. painlessMesh mesajı gönderen düğümün kimliğini (`from`, 32 bit
düğüm kimliği) zaten taşır; LHP bunun üzerine küçük bir mesaj kümesi ekler.

Bu sürümde **her düğüm tek bir cihaz taşır** ve cihaz kimliği düğüm
kimliğidir. İleride bir düğüm birden çok cihaz taşırsa mesajlara `dev`
(cihaz sırası) alanı eklenecek; bu alanı tanımayan v1 düğümleri onu yok sayar.

## Ortak alanlar

Her mesajda:

| Alan   | Tür    | Açıklama |
|--------|--------|----------|
| `lhp`  | sayı   | Protokol sürümü. Şu an `1`. Farklı sürümdeki mesajlar yok sayılır. |
| `t`    | metin  | Mesaj türü: `announce`, `state`, `query`, `cmd`, `result`. |
| `from` | sayı   | Gönderen düğüm kimliği (bilgi amaçlı; alıcı painlessMesh'in `from` değerine güvenir). |

Bilinmeyen alanlar yok sayılır; yeni alan eklemek geriye uyumludur.

## `announce` — tanıtım ve nabız

Her düğüm 15 sn'de bir, yeni bir bağlantı kurulduğunda ve adı değiştiğinde
**yayın** (broadcast) olarak gönderir. Bir `query` mesajına yanıt olarak da
yalnızca soran düğüme gönderilir.

```json
{
  "lhp": 1, "t": "announce", "from": 2731456789,
  "id": 2731456789,
  "type": "curtain",
  "name": "Salon perdesi",
  "fw": "1.0.0",
  "state": { "...": "cihaz türüne göre, aşağıya bakın" },
  "node": {
    "bridge": false, "bridgeSsid": "", "bridgeUp": false,
    "ap": "10.123.45.1", "sta": "", "host": "lapidary-2d15",
    "channel": 6, "meshChannel": 6, "meshSsid": "LapidaryHome",
    "peers": 2, "uptime": 3600, "heap": 21000,
    "origin": "", "home": "", "cloud": "off"
  }
}
```

`node` nesnesi düğümün ağ durumudur (adresler, köprü, kanal, boş bellek) ve
cihaz türünden bağımsızdır.

## `state` — durum değişikliği

Cihazın durumu değiştiğinde (hareket başladı/bitti, ayar değişti) yayınlanır.
Motor hareket ederken en fazla saniyede bir gönderilir.

```json
{ "lhp": 1, "t": "state", "from": 2731456789, "id": 2731456789,
  "state": { "...": "..." } }
```

Alıcı bu cihazı tablosunda bulamazsa `query` yayınlar.

## `query` — tanıtım isteği

```json
{ "lhp": 1, "t": "query", "from": 1234 }
```

Alan her düğüm, soran düğüme `announce` ile yanıt verir. Düğümler açılışta ve
mesh topolojisi değiştiğinde `query` yayınlar.

## `cmd` — komut

```json
{ "lhp": 1, "t": "cmd", "from": 1234, "to": 2731456789, "seq": 17,
  "cmd": "move", "args": { "percent": 40 } }
```

| Alan   | Açıklama |
|--------|----------|
| `to`   | Hedef düğüm. `0` = tüm düğümler (yayın); yayın komutlarına `result` dönmez. |
| `seq`  | Gönderenin verdiği sıra numarası; `result` ile eşleştirmek için. |
| `cmd`  | Komut adı. |
| `args` | Komut argümanları (nesne; gerekmiyorsa boş olabilir). |

Hedef dışındaki düğümler komutu yok sayar.

### Düğüm komutları (her cihaz türünde geçerli)

| `cmd`     | `args`                                   | Etki |
|-----------|------------------------------------------|------|
| `rename`  | `name` (1–32 bayt UTF-8)                 | Cihaz adını kalıcı olarak değiştirir. |
| `bridge`  | `ssid`, `password`, `origin`?, `home`?, `key`? | Ev Wi-Fi köprüsünü ve isteğe bağlı origin bağlantısını ayarlar (bkz. `cloud.md` §1); boş `ssid` köprüyü kapatır. Düğüm 2 sn sonra yeniden başlar. |
| `mesh`    | `ssid`?, `password`? (8–63), `channel`? (1–13) | Mesh ayarlarını değiştirir; düğüm 3 sn sonra yeniden başlar. Genelde `to: 0` ile gönderilir. |
| `restart` | –                                        | Düğümü yeniden başlatır. |

### Perde (`type: "curtain"`) komutları

| `cmd`        | `args`                      | Etki |
|--------------|-----------------------------|------|
| `open`       | –                           | Tam aç. |
| `close`      | –                           | Tam kapat. |
| `stop`       | –                           | Yavaşlayarak dur. |
| `toggle`     | –                           | Fiziksel düğmeyle aynı: hareket ediyorsa dur, duruyorsa son hareketin tersine git (o uçtaysa diğer yöne). |
| `move`       | `percent` (0–100)           | Yüzde konumuna git (0 = kapalı, 100 = açık). |
| `jog`        | `steps` (±20000)            | Hedefe göre adım kaydır; uç sınırlarına takılmaz (kalibrasyon için). |
| `set_closed` | –                           | Bulunduğu yeri kapalı uç (0) say. Açık uç fiziksel yerinde kalır. |
| `set_open`   | –                           | Bulunduğu yeri açık uç say. Kapalı ucun pozitif tarafında olmalı. |
| `settings`   | `speed`?, `accel`?, `invert`? | Hız (100–1200 yarım adım/sn), ivme (100–3000), yön. Yön değişirse kalibrasyon sıfırlanır. |

`open`, `close`, `move`, `jog` ve `toggle` “son hareket yönünü” günceller;
fiziksel düğme bir sonraki basışta bunun tersine gider.

Perde durumu (`state`):

```json
{ "position": 5120, "target": 5120, "travel": 10240, "percent": 50,
  "moving": false, "calibrated": true, "lastDirection": 1,
  "speed": 800, "accel": 600, "invert": false }
```

`percent` kalibrasyon yoksa `-1`'dir. `lastDirection`: `1` açılma, `-1` kapanma.

## `result` — komut sonucu

Tekil (`to` ≠ 0) her komuta hedef düğüm yanıt verir:

```json
{ "lhp": 1, "t": "result", "from": 2731456789, "to": 1234, "seq": 17,
  "ok": false, "error": "not_calibrated" }
```

Hata kodları:

| Kod                 | Anlamı |
|---------------------|--------|
| `bad_args`          | Eksik ya da geçersiz argüman. |
| `unknown_cmd`       | Cihaz bu komutu tanımıyor. |
| `not_calibrated`    | Perde kalibre edilmemiş. |
| `busy`              | Motor hareket ederken yapılamaz. |
| `open_not_positive` | Açık uç, kapalı ucun negatif tarafında; yön ters çevrilmeli. |
| `timeout`           | (Yalnız HTTP API) Hedef 10 sn içinde yanıt vermedi. |

## Cihaz tablosu

Her düğüm `announce` ve `state` mesajlarından bir tablo tutar (en çok 16
cihaz). Bir cihaz 40 sn boyunca mesaj göndermezse ya da mesh düğüm listesinde
yoksa **çevrimdışı** gösterilir; 10 dk sessiz kalırsa tablodan silinir.

## HTTP API (her düğümde)

Web arayüzü bu uçları kullanır; başka istemciler de kullanabilir.

| Yöntem ve yol              | Açıklama |
|----------------------------|----------|
| `GET /`                    | Web arayüzü. |
| `GET /api/devices`         | `{ "self": id, "devices": [ ... ] }`. Her öğe `id`, `type`, `name`, `fw`, `online`, `local`, `state`, `node` içerir. |
| `GET /api/cloud`           | Bu düğümün köprü/origin ayarı ve bağlantı durumu; `key` yalnız düğümün kendi AP'sinden gelen isteklere (bkz. `cloud.md` §1). |
| `POST /api/cmd`            | Form alanları: `id`, `cmd` ve argümanlar (`percent`, `steps`, `speed`, `accel`, `invert`, `name`, `ssid`, `password`, `channel`, `origin`, `home`, `key`). Yerel cihazda sonuç hemen döner (`200`/`409`); uzak cihazda `202 {"pending": true, "seq": n}`. `id=0` tüm düğümlere gönderir. |
| `GET /api/result?seq=n`    | Uzak komutun sonucu: `{ "done": bool, "ok": bool, "error": "..." }`. |
| `POST /api/update`         | Bu düğüme `firmware.bin` yükler (multipart form), sonra yeniden başlar. |

## Yeni cihaz türü eklemek

1. `src/device.h` içindeki `Device` arayüzünü uygulayan bir sınıf yazın
   (`type()`, `command()`, `fillState()` ...).
2. `src/main.cpp` içinde `Curtain curtain;` yerine bu sınıfı kullanın
   (ya da derleme bayrağıyla seçin).
3. Web arayüzünde (`src/web_ui.html`) bu tür için bir `<template>` ekleyin.
   Eklenmezse cihaz genel kartla (ad, durum JSON'u) görünür ve diğer düğümler
   onu yine de tablolarında tutar.
