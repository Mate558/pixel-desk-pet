# DeskBot for Claude

A little pixel desk pet for an ESP32 with a 0.96" OLED and a 3D-printable case.
It shows on its screen what your AI coding assistant is doing right now (thinking, coding, reading, done,
waiting for your permission…) and lives its own life in between: you can pet it, it beeps, it has hobbies and
it shows the temperature.

> ⚠️ **Unofficial fan project, not made or endorsed by Anthropic.** See the [legal notice](#legal-notice) below.

![Small version](small/enclosure/previews/preview_front.png)

## Two versions

| Folder | What it has | Case size (with arms and legs) |
|---|---|---|
| [`small/`](small/) | **Small**: no thermometer, no microphone, no IR receiver. Gets the outside temperature from the internet ([Open-Meteo](https://open-meteo.com/)). | 113.6 × 67.6 × 64.8 mm |
| [`large/`](large/) | **Large (original)**: DHT11 thermometer, clap-sensing microphone, IR remote control. | 137.6 × 67.6 × 83.8 mm |

Each folder contains:
- `firmware/` – the Arduino sketch (`.ino`)
- `enclosure/` – printable STL files, the Blender file, the Python script that generates the case, and preview images

## Hardware

| Part | Small | Large | ESP32 pin |
|---|:-:|:-:|---|
| ESP32 DevKit (30-pin, 51.8 × 28.2 mm) | ✔ | ✔ | – |
| OLED SSD1306 128×64, I2C | ✔ | ✔ | SDA 21, SCL 22 |
| TTP223 touch module | ✔ | ✔ | 27 |
| Passive beeper module | ✔ | ✔ | 25 |
| DHT11 thermometer | – | ✔ | 4 |
| Sound sensor (KY-037/038, DO pin) | – | ✔ | 34 |
| IR receiver (VS1838B / KY-022) | – | ✔ | 26 |

## Flashing the firmware

1. Arduino IDE (or `arduino-cli`) with the ESP32 core installed, board: **ESP32 Dev Module**.
2. Libraries: **Adafruit SSD1306** (+ Adafruit GFX); for the large version also **DHT sensor library** (Adafruit).
3. Open `firmware/<name>/<name>.ino` and upload it.

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32 small/firmware/DeskBot_small
arduino-cli upload  --fqbn esp32:esp32:esp32 -p COM7 small/firmware/DeskBot_small
```

### WiFi setup
There is **no** WiFi password in the code. On first start the device opens its own WiFi (`DeskBot-Setup`):
connect to it with your phone, open `http://10.0.0.1`, pick your network and type the password.
After that it is reachable at `http://deskbot.local`.

### Main endpoints
- `/` – web page (state, temperature, switches)
- `/state?s=idle|thinking|coding|working|reading|waiting|done|hello|error` – set what the pet shows
- `/status` – state as JSON
- `/trick?a=ball|dance|guitar|...` – play a trick right away
- `/location?lat=..&lon=..` – (small only) which place's weather to show (Budapest by default)

You can call `/state` from your coding assistant's hooks (for example `curl http://deskbot.local/state?s=done`)
so the pet follows what it is doing.

## 3D printing
- `*_1_body.stl` – the body, print it upside down
- `*_2_base.stl` – the base plate
- `*_3_arms_x2.stl` – two plug-in arms
- `*_4_eyes_black_x2.stl` – black eye inserts (optional)

PLA, 0.4 mm nozzle, 0.12–0.2 mm layers. Small parts like the arms stick better with a brim.
The case can be regenerated with the script in `enclosure/`: `blender -b -P <script>.py -- <output folder>`.

## License
The original code and 3D models of this project: [MIT](LICENSE).
Third-party libraries (Arduino-ESP32, Adafruit GFX / SSD1306, DHT sensor library) are under their own licenses.
Weather data: [Open-Meteo](https://open-meteo.com/) (CC BY 4.0), free for non-commercial use.

---

## Legal notice

This is an independent, unofficial, non-commercial hobby project. **It is not affiliated with, endorsed by,
sponsored by, or approved by Anthropic PBC.**

"Claude" and "Anthropic", and any related logos and brand elements, are trademarks or property of Anthropic PBC.
The name "Claude" is used here only descriptively, to say which assistant this desk pet is made to work with
("for Claude"). This project does not claim to be an official Anthropic product, and it uses no Anthropic logos
or artwork. The pixel figure is an original fan creation. If the rights holder asks, the name and the figure will
be changed or removed.

The software and models are provided "as is", without warranty of any kind (see [LICENSE](LICENSE)).
Build and use them at your own risk.
