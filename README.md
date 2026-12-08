# Pixel Desk Pet

Asztali pixel-háziállat ESP32-re, 0,96"-os OLED kijelzővel és 3D-nyomtatható házzal.
Az állatka a kijelzőn mutatja, mit csinál éppen egy AI kódoló asszisztens (gondolkodik, kódol, olvas, kész, engedélyre vár…),
és közben él: simogatni lehet, csipog, hobbizik, mutatja a hőmérsékletet.

> ⚠️ **Nem hivatalos rajongói projekt.** Lásd lent a [Jogi nyilatkozat](#jogi-nyilatkozat--legal-disclaimer) részt.

## Két változat

| Mappa | Mi van benne | Doboz (karokkal, lábakkal) |
|---|---|---|
| [`kicsi/`](kicsi/) | **Kicsi**: nincs benne hőmérő, mikrofon és IR vevő. A hőmérsékletet az internetről kérdezi le (Open-Meteo). | 113,6 × 67,6 × 64,8 mm |
| [`nagy/`](nagy/) | **Nagy (eredeti)**: DHT11 hőmérő, tapsérzékelő mikrofon, IR távirányító. | 137,6 × 67,6 × 83,8 mm |

Mindkét mappában:
- `firmware/` – az Arduino sketch (`.ino`)
- `enclosure/` – nyomtatható STL-ek, a Blender-fájl, a házat generáló Python-szkript és előnézeti képek

## Hardver

| Alkatrész | Kicsi | Nagy | ESP32 láb |
|---|:-:|:-:|---|
| ESP32 DevKit (30 tűs, 51,8 × 28,2 mm) | ✔ | ✔ | – |
| OLED SSD1306 128×64, I2C | ✔ | ✔ | SDA 21, SCL 22 |
| TTP223 érintőmodul | ✔ | ✔ | 27 |
| Passzív csipogó modul | ✔ | ✔ | 25 |
| DHT11 hőmérő | – | ✔ | 4 |
| Hangérzékelő (KY-037/038, DO) | – | ✔ | 34 |
| IR vevő (VS1838B / KY-022) | – | ✔ | 26 |

## Firmware feltöltése

1. Arduino IDE (vagy `arduino-cli`), ESP32 core telepítve, alaplap: **ESP32 Dev Module**.
2. Könyvtárak: **Adafruit SSD1306** (+ Adafruit GFX), a nagyhoz még **DHT sensor library** (Adafruit).
3. Nyisd meg a `firmware/<név>/<név>.ino` fájlt, és töltsd fel.

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32 kicsi/firmware/ClaudePet_kicsi
arduino-cli upload  --fqbn esp32:esp32:esp32 -p COM7 kicsi/firmware/ClaudePet_kicsi
```

### WiFi beállítás
A kódban **nincs** WiFi jelszó. Első indításkor az eszköz saját WiFit nyit (`ClaudePet-Setup`):
csatlakozz rá telefonnal, nyisd meg a `http://10.0.0.1` címet, válaszd ki a hálózatot és add meg a jelszót.
Utána a `http://claudepet.local` címen éred el.

### Fontosabb végpontok
- `/` – weboldal (állapot, hőmérséklet, kapcsolók)
- `/state?s=idle|thinking|coding|working|reading|waiting|done|hello|error`
- `/status` – JSON állapot
- `/trick?a=ball|dance|guitar|...` – trükk azonnal
- `/location?lat=..&lon=..` – (csak kicsi) melyik hely időjárását mutassa (alapból Budapest)

## 3D nyomtatás
- `*_1_body.stl` – a ház, fejjel lefelé nyomtatandó
- `*_2_base.stl` – alaplap
- `*_3_arms_x2.stl` – két kar (bedugós)
- `*_4_eyes_black_x2.stl` – fekete szembetétek (opcionális)

PLA, 0,4 mm fúvóka, 0,12–0,2 mm réteg. Kis alkatrészekhez (karok) érdemes karimát (brim) használni.
A ház a `enclosure/*.py` szkripttel újragenerálható: `blender -b -P <szkript>.py -- <kimeneti mappa>`.

## Licenc
A projekt saját kódja és modelljei: [MIT](LICENSE).
A felhasznált külső könyvtárak (Arduino-ESP32, Adafruit GFX / SSD1306, DHT sensor library) a saját licencük alá tartoznak.
Az időjárásadat forrása: [Open-Meteo](https://open-meteo.com/) (CC BY 4.0), ingyenes, nem kereskedelmi használatra.

---

## Jogi nyilatkozat / Legal disclaimer

**HU:** Ez egy független, nem hivatalos, nem kereskedelmi hobbiprojekt. **Semmilyen kapcsolatban nem áll az Anthropic PBC-vel,
az Anthropic nem támogatja, nem szponzorálja és nem hagyta jóvá.** A „Claude” és „Anthropic” név, valamint a hozzájuk
tartozó logók és arculati elemek az Anthropic PBC védjegyei vagy tulajdonát képezik. A projektben ezek a nevek csak
leíró jelleggel szerepelnek (azt jelzik, melyik eszközzel működik együtt az állatka); a projekt nem állítja, hogy
hivatalos termék lenne. A pixel figura saját, rajongói alkotás. Ha a jogtulajdonos kéri, a nevet és a figurát módosítom
vagy eltávolítom.

**EN:** This is an independent, unofficial, non-commercial hobby project. **It is not affiliated with, endorsed by,
sponsored by, or approved by Anthropic PBC.** "Claude" and "Anthropic", and any related logos and brand elements, are
trademarks or property of Anthropic PBC. They are used here only descriptively (to say which tool the pet reacts to);
this project does not claim to be an official product. The pixel figure is an original fan creation. If the rights
holder requests it, the name and figure will be changed or removed.

The software and models are provided "as is", without warranty of any kind (see [LICENSE](LICENSE)).
Build and use it at your own risk; mind the mains/USB power and heat of your hardware.
