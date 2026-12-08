/*
  DeskBot for Claude - a small pixel pet on an OLED that shows what Claude is doing right now.
    - temperature / humidity measurement, 24-hour history
    - hot -> sweats, cold -> shivers (for about 3 s every 15 s)
    - startled by a clap (sound sensor module)
    - can be petted with a touch sensor
    - beeper: when Claude is done or asks for permission
    - everything can be switched on/off over the network, settings are remembered (also after a restart)
    - no WiFi: sad, crossed-out WiFi icon, looks for the signal; happy when it comes back
    - 18 hobbies while resting (juggling, exercise, sneezing, whistling, butterfly, hide-and-seek, coffee,
      ball games, typewriter, guitar, stargazing, skipping rope...)
    - IR remote: buttons can be taught (OLED on/off, ball, typing, dance, guitar...)

  Hardware (default pinout, plain ESP32 DevKit):
    OLED SSD1306 128x64 I2C : SDA 21, SCL 22
    DHT22 / DHT11           : DATA 4
    sound sensor, 4-pin (KY-037/038): AO -> not needed | G -> GND | + -> 3V3 | DO -> 34
    touch (TTP223 module)   : 27
    beeper, 3-pin module  : S / I/O -> 25 | + / VCC -> 3V3 | - / GND -> GND
    IR receiver (VS1838B / KY-022): OUT / S -> 26 | + / VCC -> 3V3 | - / GND -> GND

  Libraries (Arduino IDE > Library Manager):
    - "Adafruit SSD1306"  (also installs "Adafruit GFX Library")
    - "DHT sensor library" (Adafruit)            -> for the DHT
    - "OneWire" + "DallasTemperature"            -> only for the DS18B20

  Network endpoints:
    /                       web page (state, temperature, buttons, switches)
    /state?s=<state>        idle|thinking|coding|working|reading|waiting|done|hello|error|temp
    /status                 JSON: state, temperature, 24h min/max, 1-hour change, settings
    /status?show=1          the same, and the pet "measures" the temperature
    /history                JSON: temperature every 5 minutes over the last 24 hours
    /config?display=off&mood=off&touch=on&clap=on&beep=off   (any of them alone too; on/off)
    /trick?a=<trick>        ball|type|dance|guitar|stars|rope|juggle|coffee|butterfly|... plays it right away
    /ir                     JSON: last received IR code, taught buttons
    /irlearn?act=<button>   power|ball|type|dance|guitar|stars|rope|temp|hello -> remembers the next button press
    /irclear?act=<button>   forgets it (act=all: all of them)
    /wifi                   WiFi setup page (choose network + password)
    /reset                  restart
    /factoryreset           forget WiFi, remote buttons and all settings, then restart
*/

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Wire.h>
#include <Preferences.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "driver/gpio.h"
#include <DNSServer.h>

// ================== SETTINGS ==================
// WiFi: there is no password in the code. On first start (or whenever it has no internet) DeskBot
// opens its own WiFi "DeskBot-Setup": connect to it with your phone and open http://10.0.0.1
// to choose your network and type the password. It remembers it (also after a restart / new firmware).
// Over USB serial (115200) it also works: send   wifi <name><TAB><password>
const char* AP_NAME = "DeskBot-Setup";
const IPAddress AP_IP(10, 0, 0, 1);
const unsigned long AP_AFTER = 60000;        // no internet for this long -> setup WiFi turns on

#define OLED_SDA   21      // ESP32 DevKit: 21 / 22   (C3: 8 / 9, S3: 8 / 9 or any free pins)
#define OLED_SCL   22
#define OLED_ADDR  0x3C    // if it does not start, try 0x3D

// Thermometer - choose ONE:
#define SENSOR_DHT          // DHT22 or DHT11
//#define SENSOR_DS18B20    // waterproof metal probe thermometer
#define SENSOR_PIN 4
#define DHT_TYPE   DHT11    // your sensor is a DHT11 (change it for a DHT22)

#define HOT_C   27.0        // sweats above this
#define COLD_C  18.0        // shivers below this
#define MOOD_EVERY_MS 15000 // this often ...
#define MOOD_LEN_MS    3000 // ... for this long

// Clap (DO pin of the sound sensor module). Set the sensitivity with the screw on the module:
// csendben a modul LED-je ne vilagitson, tapsra villanjon.
#define CLAP_PIN        34
#define CLAP_EDGE       RISING   // if it does not react, try FALLING (differs per module)

// Petting - choose ONE:
#define TOUCH_TTP223             // TTP223 touch module (its I/O pin here)
//#define TOUCH_NATIVE           // the ESP32's own touch pin: just a wire / foil (plain ESP32)
#define TOUCH_PIN       27
#define TOUCH_THRESHOLD 30       // TOUCH_NATIVE only: a value below this = touch

// Beeper
#define BUZZER_PIN      25
// 3-pin beeper module. Two things to set (you can try them out as described):
//  1) Active or passive? Active: beeps continuously on its own when wired to 3V3. Passive: makes no sound on its own.
#define BUZZER_PASSIVE           // passive (can play melodies). Delete this line for an active beeper.
//  2) What makes it sound? Many modules are "low level trigger": they sound when the signal pin is at GND (LOW).
//     If the module beeps / hums all the time at start-up, ENABLE this line:
//#define BUZZER_ACTIVE_LOW
#ifdef BUZZER_ACTIVE_LOW
  #define BUZZ_ON_LEVEL  LOW
  #define BUZZ_OFF_LEVEL HIGH
#else
  #define BUZZ_ON_LEVEL  HIGH
  #define BUZZ_OFF_LEVEL LOW
#endif

// IR receiver (38 kHz, e.g. VS1838B). Understands NEC / Samsung protocol remotes (most are, LG TV remotes too).
#define IR_PIN          26
// =================================================

#ifdef SENSOR_DHT
  #include <DHT.h>
  DHT dht(SENSOR_PIN, DHT_TYPE);
#endif
#ifdef SENSOR_DS18B20
  #include <OneWire.h>
  #include <DallasTemperature.h>
  OneWire oneWire(SENSOR_PIN);
  DallasTemperature ds(&oneWire);
#endif

Adafruit_SSD1306 display(128, 64, &Wire, -1);
WebServer server(80);
Preferences prefs;

// ---------- switches (remembered) ----------
bool cfgDisplay = true, cfgMood = true, cfgTouch = true, cfgClap = true, cfgBeep = false;
bool cfgStand = false;     // "standing mode": while resting it just stands, no hobbies, never falls asleep
bool cfgSky = false;       // sun in the corner by day, starry sky at night (based on internet time)

// ---------- states ----------
enum PetState { IDLE, THINKING, CODING, WORKING, READING, WAITING, DONE, HELLO, ERROR_ST, TEMP, STATE_COUNT };
const char* STATE_KEYS[]   = { "idle", "thinking", "coding", "working", "reading", "waiting", "done", "hello", "error", "temp" };
const char* STATE_LABELS[] = { "Resting", "Thinking...", "Coding", "Working", "Reading", "Waiting for you!", "Done!", "Hello!", "Oops!", "Measuring..." };
const unsigned long STATE_TIMEOUT[] = { 0, 600000UL, 600000UL, 600000UL, 600000UL, 600000UL, 8000, 4000, 6000, 10000 };

PetState state = IDLE;
unsigned long stateSince = 0;
unsigned long frame = 0, lastFrame = 0;

// ---------- reactions (drawn over any state) ----------
enum Reaction { R_NONE, R_STARTLE, R_PETTED, R_HOT, R_COLD, R_ONLINE, R_LEARNED };
Reaction reaction = R_NONE;
unsigned long reactStart = 0, reactUntil = 0, lastMood = 0;
unsigned long petStart = 0;

volatile bool clapFlag = false;
unsigned long lastClap = 0, quietUntil = 0;

// ---------- "hobbies" while resting ----------
enum Activity { ACT_NONE, ACT_LOOK, ACT_STRETCH, ACT_YAWN, ACT_HOP, ACT_DANCE, ACT_WAVE,
                ACT_JUGGLE, ACT_EXERCISE, ACT_SNEEZE, ACT_WHISTLE, ACT_BUTTERFLY, ACT_PEEK, ACT_COFFEE,
                ACT_BALL, ACT_TYPE, ACT_GUITAR, ACT_STARS, ACT_ROPE, ACT_COUNT };
const char* ACT_KEYS[] = { "", "look", "stretch", "yawn", "hop", "dance", "wave",
                           "juggle", "exercise", "sneeze", "whistle", "butterfly", "peek", "coffee",
                           "ball", "type", "guitar", "stars", "rope" };
// how long each hobby lasts (ms)
const unsigned long ACT_LENS[] = { 0, 3000, 3000, 3000, 3000, 3000, 3000,
                                   3000, 3000, 2500, 3000, 5000, 4000, 3600,
                                   6000, 5000, 5000, 5000, 4000 };
Activity activity = ACT_NONE;
unsigned long actStart = 0, nextAct = 5000, actLen = 0;

// ---------- IR remote ----------
enum IrAct { IR_POWER, IR_BALL, IR_TYPE, IR_DANCE, IR_GUITAR, IR_STARS, IR_ROPE, IR_TEMP, IR_HELLO, IR_STAND, IR_COUNT };
const char* IR_KEYS[]   = { "power", "ball", "type", "dance", "guitar", "stars", "rope", "temp", "hello", "stand" };
const char* IR_LABELS[] = { "OLED on/off", "Ball", "Typing", "Dance", "Guitar", "Stargazing", "Jump rope", "Thermometer", "Hello", "Standing Claude on/off" };
uint32_t irCodes[IR_COUNT];
int irLearn = -1;                       // which button it is learning now (-1: none)
unsigned long irLearnUntil = 0;
uint32_t irLastCode = 0;
volatile uint32_t irCode = 0, irData = 0, irLastEdge = 0;
volatile bool irReady = false;
volatile uint8_t irSt = 0, irBits = 0;
const unsigned long SLEEP_AFTER = 90000UL;

// ---------- WiFi watch ----------
const unsigned long OFFLINE_AFTER = 3000;    // shows "no internet" after this much downtime
unsigned long wifiLostAt = 0;
bool wasOffline = false;
String wifiSsid, wifiPass;                   // saved network (Preferences "wifi")
bool apMode = false, netStarted = false;
DNSServer dns;

// ---------- temperature ----------
float tempC = NAN, humidity = NAN;
unsigned long lastSensor = 0, lastWifiTry = 0;
const int HIST_LEN = 288;                    // 24 hours, every 5 minutes
const unsigned long HIST_EVERY = 300000UL;
float hist[HIST_LEN];
int histHead = 0, histCount = 0;
unsigned long lastHist = 0;

// ---------- beeper ----------
struct Note { uint16_t f; uint16_t ms; };
const Note MEL_DONE[] = { {1047, 90}, {0, 40}, {1319, 90}, {0, 40}, {1568, 160} };   // "done!"
const Note MEL_ASK[]  = { {1568, 120}, {0, 90}, {1568, 120}, {0, 90}, {1568, 120} }; // "may I?"
const Note* mel = nullptr;
int melLen = 0, melIdx = 0;
unsigned long noteEnd = 0;

// The pet's pose in one frame
struct Pose {
  int dx = 0, dy = 0;          // offset
  int eyeDx = 0, eyeDy = 0;    // where it looks
  int eyes = 0;                // 0 open, 1 closed, 2 happy ^^, 3 X
  int armL = 0, armR = 0;      // arm raise (px)
  int legs = 0;                // 0 all, 1/2 lepes
  int mouth = 0;               // 0 none, 1 smile, 2 O, 3 chattering, 4 sad, 5 small o, 6 big grin, 7 straight
  int brow = 0;                // 0 none, 1 focused, 2 sad, 3 raised
  int blush = 0;               // 1 = blushing
};

// ================== BEEPER ==================
// Own LEDC channel instead of tone()/noTone(): after noTone() the pin was "floating"
// (pull-up) and the beeper kept sounding. This way the pin is always driven firmly off.
void buzzInit() {
#ifdef BUZZER_PASSIVE
  ledcAttach(BUZZER_PIN, 2000, 10);
  ledcWrite(BUZZER_PIN, 0);
#else
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, BUZZ_OFF_LEVEL);
#endif
}
void buzzOn(uint16_t f) {
#ifdef BUZZER_PASSIVE
  ledcWriteTone(BUZZER_PIN, f);
#else
  digitalWrite(BUZZER_PIN, BUZZ_ON_LEVEL);
#endif
}
void buzzOff() {
#ifdef BUZZER_PASSIVE
  ledcWrite(BUZZER_PIN, 0);
#else
  digitalWrite(BUZZER_PIN, BUZZ_OFF_LEVEL);
#endif
}
void playMelody(const Note* m, int len) {
  if (!cfgBeep) return;
  unsigned long total = 0;
  for (int i = 0; i < len; i++) total += m[i].ms;
  mel = m; melLen = len; melIdx = -1; noteEnd = 0;
  quietUntil = millis() + total + 400;       // do not get startled by its own beeping
}
void buzzerLoop(unsigned long now) {
  if (!mel || now < noteEnd) return;
  melIdx++;
  if (melIdx >= melLen) { buzzOff(); mel = nullptr; return; }
  if (mel[melIdx].f) buzzOn(mel[melIdx].f); else buzzOff();
  noteEnd = now + mel[melIdx].ms;
}

// ================== SWITCHES ==================
void loadConfig() {
  prefs.begin("pet", true);
  cfgMood    = prefs.getBool("mood", true);
  cfgTouch   = prefs.getBool("touch", true);
  cfgClap    = prefs.getBool("clap", true);
  cfgStand   = prefs.getBool("stand", false);
  cfgSky     = prefs.getBool("sky", false);
  prefs.end();
  cfgDisplay = true;       // display on at every start...
  cfgBeep    = false;      // ...and a silent beeper
}
void saveConfig() {
  prefs.begin("pet", false);
  prefs.putBool("display", cfgDisplay);
  prefs.putBool("mood", cfgMood);
  prefs.putBool("touch", cfgTouch);
  prefs.putBool("clap", cfgClap);
  prefs.putBool("beep", cfgBeep);
  prefs.putBool("stand", cfgStand);
  prefs.putBool("sky", cfgSky);
  prefs.end();
}
void applyDisplay() {
  if (cfgDisplay) display.ssd1306_command(SSD1306_DISPLAYON);
  else {
    mel = nullptr; buzzOff();                // always silent when switched off
    display.clearDisplay(); display.display(); display.ssd1306_command(SSD1306_DISPLAYOFF);
  }
}
void loadIr() {
  prefs.begin("ir", true);
  for (int i = 0; i < IR_COUNT; i++) irCodes[i] = prefs.getUInt(IR_KEYS[i], 0);
  prefs.end();
}
void saveIr() {
  prefs.begin("ir", false);
  for (int i = 0; i < IR_COUNT; i++) prefs.putUInt(IR_KEYS[i], irCodes[i]);
  prefs.end();
}

// ================== TEMPERATURE ==================
void readSensor() {
#ifdef SENSOR_DHT
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (!isnan(t)) tempC = t;
  if (!isnan(h)) humidity = h;
#endif
#ifdef SENSOR_DS18B20
  float t = ds.getTempCByIndex(0);
  if (t > -100) tempC = t;
  ds.requestTemperatures();
#endif
}

void pushHistory(float t) {
  hist[histHead] = t;
  histHead = (histHead + 1) % HIST_LEN;
  if (histCount < HIST_LEN) histCount++;
}
float histAt(int i) { return hist[(histHead - histCount + i + HIST_LEN) % HIST_LEN]; }

void histMinMax(float& mn, float& mx) {
  mn = NAN; mx = NAN;
  for (int i = 0; i < histCount; i++) {
    float v = histAt(i);
    if (isnan(mn) || v < mn) mn = v;
    if (isnan(mx) || v > mx) mx = v;
  }
  if (!isnan(tempC)) {
    if (isnan(mn) || tempC < mn) mn = tempC;
    if (isnan(mx) || tempC > mx) mx = tempC;
  }
}
float trend1h() {
  if (isnan(tempC) || histCount < 2) return NAN;
  int back = min(12, histCount - 1);
  return tempC - histAt(histCount - 1 - back);
}
String num(float v, int d) { return isnan(v) ? String("null") : String(v, d); }

// ================== TIME (from the internet, NTP) ==================
// Budapest sunrise / sunset per month, local time (minutes), around mid-month
const uint16_t SUNRISE[12] = { 450, 410, 360, 375, 315, 290, 305, 345, 390, 430, 405, 440 };
const uint16_t SUNSET[12]  = { 975, 1020, 1065, 1170, 1210, 1245, 1240, 1195, 1135, 1060, 970, 950 };
bool timeOk(struct tm& t) { return getLocalTime(&t, 0) && t.tm_year > 120; }
// 1 = day, 0 = evening/night, -1 = time not known yet
int dayNight() {
  struct tm t;
  if (!timeOk(t)) return -1;
  int m = t.tm_hour * 60 + t.tm_min;
  return (m >= SUNRISE[t.tm_mon] && m < SUNSET[t.tm_mon]) ? 1 : 0;
}
String timeStr() {
  struct tm t;
  if (!timeOk(t)) return "--:--";
  char b[8]; snprintf(b, sizeof(b), "%02d:%02d", t.tm_hour, t.tm_min);
  return String(b);
}

// ================== STATE / REACTION ==================
void setState(PetState s) {
  PetState prev = state;
  state = s;
  stateSince = millis();
  activity = ACT_NONE;
  if (s == DONE && prev != DONE) playMelody(MEL_DONE, sizeof(MEL_DONE) / sizeof(Note));
  if (s == WAITING && prev != WAITING) playMelody(MEL_ASK, sizeof(MEL_ASK) / sizeof(Note));
}

void startReaction(Reaction r, unsigned long len) {
  unsigned long now = millis();
  reaction = r; reactStart = now; reactUntil = now + len;
  if (state == IDLE) stateSince = now;       // wakes up / does not fall asleep
}

// trick right away (from the remote or the web): in resting state, a bit longer
void startTrick(Activity a) {
  if (a <= ACT_NONE || a >= ACT_COUNT) return;
  setState(IDLE);
  reaction = R_NONE;
  activity = a;
  actStart = millis();
  actLen = ACT_LENS[a] + 3000;
}

const Note MEL_LEARN[] = { {1319, 70}, {0, 30}, {1760, 110} };
const Note MEL_BLIP[]  = { {2093, 25} };

void doIrAction(int a) {
  if (a == IR_POWER) {
    cfgDisplay = !cfgDisplay; saveConfig(); applyDisplay();
    if (cfgDisplay) setState(HELLO);
    return;
  }
  if (!cfgDisplay) return;                   // with the display off only the power button works
  switch (a) {
    case IR_BALL:   startTrick(ACT_BALL);   break;
    case IR_TYPE:   startTrick(ACT_TYPE);   break;
    case IR_DANCE:  startTrick(ACT_DANCE);  break;
    case IR_GUITAR: startTrick(ACT_GUITAR); break;
    case IR_STARS:  startTrick(ACT_STARS);  break;
    case IR_ROPE:   startTrick(ACT_ROPE);   break;
    case IR_TEMP:   setState(TEMP);         break;
    case IR_HELLO:  setState(HELLO);        break;
    case IR_STAND:  cfgStand = !cfgStand; saveConfig(); setState(IDLE); break;
  }
}

// NEC / Samsung decoder: on every edge it measures the length of the previous segment
// (the receiver idles HIGH, LOW on a mark)
void IRAM_ATTR onIr() {
  uint32_t now = micros();
  uint32_t d = now - irLastEdge;
  irLastEdge = now;
  bool wasMark = gpio_get_level((gpio_num_t)IR_PIN);   // HIGH now -> the previous segment was a mark (LOW)
  if (wasMark && d > 3500 && d < 10000) { irSt = 1; return; }   // header mark
  switch (irSt) {
    case 1:
      if (!wasMark && d > 3500 && d < 5500) { irSt = 2; irBits = 0; irData = 0; }
      else irSt = 0;                                            // repeat code or noise: ignore
      break;
    case 2:
      irSt = (wasMark && d > 250 && d < 900) ? 3 : 0;
      break;
    case 3:
      if (wasMark) { irSt = 0; break; }
      if (d > 1200 && d < 2100) irData |= (1UL << irBits);
      else if (!(d > 250 && d < 900)) { irSt = 0; break; }
      if (++irBits >= 32) { irCode = irData; irReady = true; irSt = 0; }
      else irSt = 2;
      break;
  }
}

void irLoop(unsigned long now) {
  if (irLearn >= 0 && now > irLearnUntil) irLearn = -1;      // gives up learning after 30 s
  if (!irReady) return;
  uint32_t code = irCode;
  irReady = false;
  static uint32_t lastCode = 0;
  static unsigned long lastAt = 0;
  if (code == lastCode && now - lastAt < 600) { lastAt = now; return; }   // held down / double press
  lastCode = code; lastAt = now;
  irLastCode = code;
  Serial.printf("IR code: 0x%08lX\n", (unsigned long)code);

  if (irLearn >= 0) {
    for (int i = 0; i < IR_COUNT; i++) if (irCodes[i] == code) irCodes[i] = 0;   // one button = one action
    irCodes[irLearn] = code;
    saveIr();
    irLearn = -1;
    if (cfgDisplay) startReaction(R_LEARNED, 1800);
    playMelody(MEL_LEARN, sizeof(MEL_LEARN) / sizeof(Note));
    return;
  }
  for (int i = 0; i < IR_COUNT; i++) {
    if (irCodes[i] && irCodes[i] == code) {
      if (cfgDisplay || i == IR_POWER) playMelody(MEL_BLIP, 1);
      doIrAction(i);
      return;
    }
  }
}

// ================== WEB ==================
void handleState() {
  String s = server.arg("s");
  for (int i = 0; i < STATE_COUNT; i++) {
    if (s == STATE_KEYS[i]) { setState((PetState)i); server.send(200, "text/plain", "ok"); return; }
  }
  server.send(400, "text/plain", "unknown state");
}

String onoff(bool b) { return b ? "true" : "false"; }
String configJson() {
  return "{\"display\":" + onoff(cfgDisplay) + ",\"mood\":" + onoff(cfgMood) + ",\"touch\":" + onoff(cfgTouch) +
         ",\"clap\":" + onoff(cfgClap) + ",\"beep\":" + onoff(cfgBeep) +
         ",\"stand\":" + onoff(cfgStand) + ",\"sky\":" + onoff(cfgSky) + "}";
}

bool readSwitch(const char* name, bool& target) {
  if (!server.hasArg(name)) return false;
  String v = server.arg(name); v.toLowerCase();
  if (v == "on" || v == "1" || v == "true" || v == "be")  { target = true;  return true; }
  if (v == "off" || v == "0" || v == "false" || v == "ki") { target = false; return true; }
  return false;
}

void handleConfig() {
  bool oldDisplay = cfgDisplay;
  bool changed = false;
  changed |= readSwitch("display", cfgDisplay);
  changed |= readSwitch("mood", cfgMood);
  changed |= readSwitch("touch", cfgTouch);
  changed |= readSwitch("clap", cfgClap);
  changed |= readSwitch("beep", cfgBeep);
  bool oldStand = cfgStand;
  changed |= readSwitch("stand", cfgStand);
  changed |= readSwitch("sky", cfgSky);
  if (changed) {
    if (cfgStand != oldStand) setState(IDLE);
    saveConfig();
    if (cfgDisplay != oldDisplay) applyDisplay();
    if (!cfgMood && (reaction == R_HOT || reaction == R_COLD)) reaction = R_NONE;
    if (!cfgBeep) { mel = nullptr; buzzOff(); }
  }
  server.send(200, "application/json", configJson());
}

void handleStatus() {
  if (server.arg("show") == "1") setState(TEMP);
  float mn, mx; histMinMax(mn, mx);
  String j = "{\"state\":\"" + String(STATE_KEYS[state]) + "\"";
  j += ",\"temp\":" + num(tempC, 1);
  j += ",\"humidity\":" + num(humidity, 0);
  j += ",\"min24h\":" + num(mn, 1);
  j += ",\"max24h\":" + num(mx, 1);
  j += ",\"change1h\":" + num(trend1h(), 1);
  j += ",\"uptime_min\":" + String(millis() / 60000UL);
  j += ",\"time\":\"" + timeStr() + "\",\"daylight\":";
  int dn = dayNight();
  j += (dn < 0) ? String("null") : onoff(dn == 1);
  j += ",\"settings\":" + configJson();
  j += "}";
  server.send(200, "application/json", j);
}

void handleHistory() {
  String j = "{\"interval_min\":5,\"temps\":[";
  for (int i = 0; i < histCount; i++) { if (i) j += ","; j += String(histAt(i), 1); }
  j += "]}";
  server.send(200, "application/json", j);
}

void handleReset() {
  server.send(200, "text/plain", "restarting");
  delay(300);
  ESP.restart();
}

// ---------- WiFi setup ----------
void loadWifi() {
  prefs.begin("wifi", true);
  wifiSsid = prefs.getString("ssid", "");
  wifiPass = prefs.getString("pass", "");
  prefs.end();
}
void saveWifi(const String& s, const String& p) {
  prefs.begin("wifi", false);
  prefs.putString("ssid", s);
  prefs.putString("pass", p);
  prefs.end();
}
void startAP() {
  if (apMode) return;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAPConfig(AP_IP, AP_IP, IPAddress(255, 255, 255, 0));
  WiFi.softAP(AP_NAME);
  dns.start(53, "*", AP_IP);                 // every address leads to the setup page (phone pops it up)
  apMode = true;
}
void stopAP() {
  if (!apMode) return;
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  apMode = false;
}
String esc(String s) { s.replace("&", "&amp;"); s.replace("<", "&lt;"); s.replace("'", "&#39;"); return s; }

void handleWifiPage() {
  int n = WiFi.scanNetworks();
  String h = F("<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>DeskBot WiFi</title><style>body{font-family:system-ui,sans-serif;background:#1a1a1a;color:#eee;padding:12px;max-width:480px;margin:auto}"
    "h1{color:#d97757;text-align:center}.card{background:#262626;border-radius:12px;padding:14px;margin-bottom:12px}"
    "input,button{width:100%;box-sizing:border-box;padding:11px;margin:6px 0 12px;border-radius:8px;border:0;font-size:16px}"
    "button{background:#d97757;color:#fff;font-weight:bold}.net{display:block;padding:9px;border-top:1px solid #333;color:#fff;text-decoration:none}"
    ".muted{color:#999;font-size:13px}</style></head><body><h1>DeskBot WiFi</h1>"
    "<div class='card'><b>1.</b> Tap your network &nbsp; <b>2.</b> Type the password &nbsp; <b>3.</b> Save</div><div class='card'>");
  int shown = 0;
  for (int i = 0; i < n && shown < 15; i++) {
    String s = WiFi.SSID(i);
    if (!s.length()) continue;
    bool dup = false;
    for (int k = 0; k < i; k++) if (WiFi.SSID(k) == s) dup = true;
    if (dup) continue;
    shown++;
    h += "<a class='net' href='#' onclick=\"document.getElementById('s').value=this.dataset.s;document.getElementById('p').focus();return false\" data-s='" +
         esc(s) + "'>" + esc(s) + " <span class='muted'>(" + String(WiFi.RSSI(i)) + " dBm)</span></a>";
  }
  if (!shown) h += "<p class='muted'>No networks found - type the name below.</p>";
  h += "</div><div class='card'><form method='POST' action='/wifisave'>Network name<input id='s' name='s' value='" + esc(wifiSsid) +
       "' autocapitalize='none'>Password<input id='p' name='p' type='password'><button>Save &amp; connect</button></form>"
       "<p class='muted'>Only 2.4 GHz WiFi works. DeskBot restarts and joins your network. If it can't, this setup WiFi comes back.</p></div></body></html>";
  WiFi.scanDelete();
  server.send(200, "text/html", h);
}
void handleWifiSave() {
  String s = server.arg("s"), p = server.arg("p");
  if (!s.length()) { server.send(400, "text/plain", "Network name is empty"); return; }
  saveWifi(s, p);
  server.send(200, "text/html", "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width'></head>"
    "<body style='font-family:sans-serif;background:#1a1a1a;color:#eee;text-align:center;padding:30px'><h2>Saved!</h2>"
    "<p>DeskBot restarts and connects to <b>" + esc(s) + "</b>.</p><p>You can reconnect your phone to your normal WiFi.</p></body></html>");
  delay(1500);
  ESP.restart();
}
void handleFactoryReset() {
  for (const char* ns : { "wifi", "ir", "pet" }) { prefs.begin(ns, false); prefs.clear(); prefs.end(); }
  server.send(200, "text/plain", "reset done, restarting");
  delay(500);
  ESP.restart();
}
void handleNotFound() {
  if (apMode) { server.sendHeader("Location", "http://10.0.0.1/wifi"); server.send(302, "text/plain", ""); return; }
  server.send(404, "text/plain", "not found");
}
// over USB:  wifi <name><TAB><password>
void serialLoop() {
  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      if (line.startsWith("wifi ")) {
        int tab = line.indexOf('\t');
        if (tab > 5) {
          saveWifi(line.substring(5, tab), line.substring(tab + 1));
          Serial.println("WIFI SAVED");
          delay(300);
          ESP.restart();
        }
      }
      line = "";
    } else if (line.length() < 200) line += c;
  }
}

String hex32(uint32_t v) { char b[12]; snprintf(b, sizeof(b), "0x%08lX", (unsigned long)v); return String(b); }

void handleTrick() {
  String a = server.arg("a");
  for (int i = 1; i < ACT_COUNT; i++) {
    if (a == ACT_KEYS[i]) { startTrick((Activity)i); server.send(200, "text/plain", "ok"); return; }
  }
  server.send(400, "text/plain", "unknown trick");
}

String irJson() {
  String j = "{\"last\":\"" + hex32(irLastCode) + "\",\"learning\":";
  j += (irLearn >= 0) ? "\"" + String(IR_KEYS[irLearn]) + "\"" : String("null");
  j += ",\"buttons\":{";
  for (int i = 0; i < IR_COUNT; i++) {
    if (i) j += ",";
    j += "\"" + String(IR_KEYS[i]) + "\":" + (irCodes[i] ? "\"" + hex32(irCodes[i]) + "\"" : String("null"));
  }
  return j + "}}";
}
void handleIr() { server.send(200, "application/json", irJson()); }

void handleIrLearn() {
  String a = server.arg("act");
  for (int i = 0; i < IR_COUNT; i++) {
    if (a == IR_KEYS[i]) {
      irLearn = i; irLearnUntil = millis() + 30000;
      if (!cfgDisplay) { cfgDisplay = true; saveConfig(); applyDisplay(); }
      server.send(200, "application/json", irJson());
      return;
    }
  }
  server.send(400, "text/plain", "unknown button");
}

void handleIrClear() {
  String a = server.arg("act");
  for (int i = 0; i < IR_COUNT; i++) if (a == "all" || a == IR_KEYS[i]) irCodes[i] = 0;
  saveIr();
  server.send(200, "application/json", irJson());
}

// ---------- web page: one clear card per topic ----------
const char* ACT_LABELS[] = { "", "Look around", "Stretch", "Yawn", "Hop", "Dance", "Wave",
                             "Juggle", "Exercise", "Sneeze", "Whistle", "Butterfly", "Peek", "Coffee",
                             "Ball", "Typing", "Guitar", "Stargazing", "Jump rope" };
const char* JS_GO = "onclick=\"go(this.href);return false\"";

String swRow(const char* key, const char* name, const char* desc, bool val) {
  return "<div class='row'><div><b>" + String(name) + "</b><small>" + desc + "</small></div>"
         "<a class='sw " + String(val ? "on" : "off") + "' href='/config?" + key + "=" + (val ? "off" : "on") + "' " + JS_GO + ">" +
         (val ? "ON" : "OFF") + "</a></div>";
}

void handleRoot() {
  float mn, mx; histMinMax(mn, mx);
  int dn = dayNight();
  String h = F("<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>DeskBot</title><style>"
    "body{font-family:system-ui,sans-serif;background:#1a1a1a;color:#eee;margin:0;padding:12px;max-width:560px;margin:auto}"
    "h1{text-align:center;color:#d97757;margin:6px 0 12px}h2{font-size:15px;margin:0 0 8px;color:#d97757;text-transform:uppercase;letter-spacing:1px}"
    ".card{background:#262626;border-radius:12px;padding:12px 14px;margin-bottom:12px}"
    ".big{font-size:26px;font-weight:bold}.muted{color:#999;font-size:13px}"
    ".row{display:flex;justify-content:space-between;align-items:center;padding:7px 0;border-top:1px solid #333}"
    ".row:first-of-type{border-top:0}.row small{display:block;color:#999;font-size:12px;margin-top:2px}"
    "a{color:#fff;text-decoration:none}"
    ".sw{min-width:52px;text-align:center;padding:7px 10px;border-radius:20px;font-weight:bold;font-size:13px}"
    ".on{background:#3a7d44}.off{background:#555}"
    ".btns{display:flex;flex-wrap:wrap;gap:6px}.btns a{background:#d97757;padding:8px 11px;border-radius:8px;font-size:14px}"
    ".btns a.grey{background:#444}.red{background:#a33!important}"
    "</style><script>function go(u){fetch(u).then(()=>setTimeout(()=>location.reload(),250))}"
    "function fire(u){fetch(u)}</script></head><body><h1>DeskBot</h1>");

  // --- now ---
  h += "<div class='card'><h2>Now</h2><div class='big'>" + String(STATE_LABELS[state]) + "</div><div class='muted'>";
  h += (isnan(tempC) ? String("--") : String(tempC, 1)) + " &deg;C";
  if (!isnan(humidity)) h += " &middot; " + String(humidity, 0) + "% humidity";
  h += " &middot; 24 h: " + (isnan(mn) ? String("--") : String(mn, 1)) + "&ndash;" + (isnan(mx) ? String("--") : String(mx, 1)) + " &deg;C";
  h += "<br>Time " + timeStr() + (dn < 0 ? String("") : (dn ? String(" &middot; day") : String(" &middot; night")));
  if (cfgStand) h += " &middot; standing mode";
  h += "</div></div>";

  // --- mode ---
  h += "<div class='card'><h2>Mode</h2>";
  h += swRow("stand", "Standing Claude", "Just stands still. Only moves when Claude is working on the PC (and when you pet it or use the remote).", cfgStand);
  h += swRow("sky", "Sun / stars", "Sun in the corner by day, starry sky at night, on every screen.", cfgSky);
  h += swRow("display", "Display", "Turn the screen off completely. Always back on after a restart.", cfgDisplay);
  h += "</div>";

  // --- reactions ---
  h += "<div class='card'><h2>Reactions</h2>";
  h += swRow("mood", "Hot / cold", "Sweats above 27 &deg;C, shivers below 18 &deg;C. (Off in standing mode.)", cfgMood);
  h += swRow("touch", "Petting", "Hearts when you touch the top.", cfgTouch);
  h += swRow("clap", "Clap", "Jumps when it hears a clap. (Off in standing mode.)", cfgClap);
  h += swRow("beep", "Beeper", "Beeps when Claude is done or needs you. Always off after a restart.", cfgBeep);
  h += "</div>";

  // --- tricks ---
  h += "<div class='card'><h2>Tricks</h2><div class='btns'>";
  for (int i = 1; i < ACT_COUNT; i++)
    h += "<a href='/trick?a=" + String(ACT_KEYS[i]) + "' onclick=\"fire(this.href);return false\">" + ACT_LABELS[i] + "</a>";
  h += "</div></div>";

  // --- remote ---
  h += "<div class='card'><h2>Remote control</h2>";
  if (irLearn >= 0) h += "<p><b>Press the remote button now for: " + String(IR_LABELS[irLearn]) + "</b></p>";
  for (int i = 0; i < IR_COUNT; i++) {
    h += "<div class='row'><div><b>" + String(IR_LABELS[i]) + "</b><small>" +
         (irCodes[i] ? hex32(irCodes[i]) : String("not learned yet")) + "</small></div>"
         "<a class='sw " + String(irCodes[i] ? "on" : "off") + "' href='/irlearn?act=" + IR_KEYS[i] + "' " + JS_GO + ">" +
         (irCodes[i] ? "Re-learn" : "Learn") + "</a></div>";
  }
  h += "<div class='muted'>Last code received: " + hex32(irLastCode) + "</div></div>";

  // --- states (for testing) ---
  h += "<div class='card'><h2>Show a Claude state</h2><div class='btns'>";
  for (int i = 0; i < STATE_COUNT; i++)
    h += "<a class='grey' href='/state?s=" + String(STATE_KEYS[i]) + "' " + JS_GO + ">" + STATE_LABELS[i] + "</a>";
  h += "</div></div>";

  // --- system ---
  h += "<div class='card'><h2>System</h2>";
  h += "<div class='row'><div><b>WiFi</b><small>" + esc(wifiSsid) + "</small></div><a class='sw off' href='/wifi'>Change WiFi</a></div>";
  h += "<div class='row'><div><b>Restart</b><small>Running for " +
       String(millis() / 60000UL) + " min</small></div><a class='sw red' href='/reset' "
       "onclick=\"if(confirm('Restart DeskBot?')){fetch(this.href);setTimeout(()=>location.reload(),8000)}return false\">Restart</a></div>";
  h += "<div class='row'><div><b>Full reset</b><small>Forgets the WiFi password, the remote buttons and all settings. "
       "Then connect to the DeskBot-Setup WiFi to set it up again.</small></div><a class='sw red' href='/factoryreset' "
       "onclick=\"if(confirm('Full reset: forget WiFi, remote buttons and all settings?')){fetch(this.href);"
       "document.body.innerHTML='<h2 style=text-align:center>Reset done. Connect to the DeskBot-Setup WiFi.</h2>'}return false\">Reset</a></div></div>";

  h += "<script>setTimeout(()=>location.reload(),30000)</script></body></html>";
  server.send(200, "text/html", h);
}

// ================== DRAWING ==================
// No top bar and no text: just the figure, big.
const int PW = 44, PH = 28;          // a test merete
const int CX = 42;                   // left edge of the body of the figure standing in the middle
const int SX = 4;                    // figure standing on the left (when there is an object next to it)
const int GY = 27;                   // top of the body (the legs reach the bottom of the screen)

const int8_t JUMP[]  = { 0, -4, -8, -11, -8, -4, 0, 0 };
const int8_t SCARE[] = { -6, -13, -17, -17, -14, -9, -3, 0 };
const uint8_t CODE_W[] = { 30, 18, 39, 12, 27, 36, 21, 33 };

// ---- small drawing helpers ----
void drawSparkle(int x, int y, int s) {
  display.drawFastHLine(x - s, y, 2 * s + 1, SSD1306_WHITE);
  display.drawFastVLine(x, y - s, 2 * s + 1, SSD1306_WHITE);
  if (s > 2) {
    display.drawPixel(x - 1, y - 1, SSD1306_WHITE); display.drawPixel(x + 1, y - 1, SSD1306_WHITE);
    display.drawPixel(x - 1, y + 1, SSD1306_WHITE); display.drawPixel(x + 1, y + 1, SSD1306_WHITE);
  }
}
void drawHeart(int x, int y) {               // about 9x8
  display.fillCircle(x + 2, y + 2, 2, SSD1306_WHITE);
  display.fillCircle(x + 6, y + 2, 2, SSD1306_WHITE);
  display.fillTriangle(x, y + 3, x + 8, y + 3, x + 4, y + 7, SSD1306_WHITE);
}
void drawNote(int x, int y) {                // note
  display.fillCircle(x + 1, y + 6, 2, SSD1306_WHITE);
  display.drawFastVLine(x + 3, y, 7, SSD1306_WHITE);
  display.drawLine(x + 3, y, x + 6, y + 2, SSD1306_WHITE);
}
void drawDrop(int x, int y, uint16_t c) {    // drop (sweat / tear)
  display.fillCircle(x, y + 2, 2, c);
  display.fillTriangle(x - 2, y + 2, x + 2, y + 2, x, y - 2, c);
}
void drawSnowflake(int x, int y) {
  display.drawFastHLine(x - 2, y, 5, SSD1306_WHITE);
  display.drawFastVLine(x, y - 2, 5, SSD1306_WHITE);
  display.drawPixel(x - 1, y - 1, SSD1306_WHITE); display.drawPixel(x + 1, y + 1, SSD1306_WHITE);
  display.drawPixel(x + 1, y - 1, SSD1306_WHITE); display.drawPixel(x - 1, y + 1, SSD1306_WHITE);
}
void drawWifiIcon(int cx, int cy, bool crossed) {
  display.fillCircle(cx, cy, 2, SSD1306_WHITE);
  for (int r = 6; r <= 16; r += 5) {
    display.drawCircleHelper(cx, cy, r, 3, SSD1306_WHITE);
    display.drawCircleHelper(cx, cy, r + 1, 3, SSD1306_WHITE);
  }
  if (crossed) {
    for (int k = -1; k <= 1; k++) display.drawLine(cx - 15, cy - 16 + k, cx + 15, cy + 2 + k, k ? SSD1306_BLACK : SSD1306_WHITE);
    display.drawLine(cx - 15, cy - 15, cx + 15, cy + 3, SSD1306_WHITE);
  }
}
void drawButterfly(int bx, int by) {
  display.drawFastVLine(bx, by - 2, 6, SSD1306_WHITE);
  display.drawPixel(bx - 1, by - 4, SSD1306_WHITE); display.drawPixel(bx + 1, by - 4, SSD1306_WHITE);  // taps
  if (frame % 2) {
    display.fillTriangle(bx - 1, by, bx - 6, by - 4, bx - 6, by + 1, SSD1306_WHITE);
    display.fillTriangle(bx + 1, by, bx + 6, by - 4, bx + 6, by + 1, SSD1306_WHITE);
    display.fillTriangle(bx - 1, by + 1, bx - 4, by + 4, bx - 1, by + 4, SSD1306_WHITE);
    display.fillTriangle(bx + 1, by + 1, bx + 4, by + 4, bx + 1, by + 4, SSD1306_WHITE);
  } else {
    display.fillRect(bx - 2, by - 3, 1, 6, SSD1306_WHITE);
    display.fillRect(bx + 2, by - 3, 1, 6, SSD1306_WHITE);
  }
}
void drawClaw(int cx, int cy) {              // scissor hand
  display.fillRoundRect(cx, cy, 7, 8, 2, SSD1306_WHITE);
  display.drawFastVLine(cx + 3, cy, 3, SSD1306_BLACK);
}

// ---- the figure itself: the simple original pixel shape, just big ----
// rectangular body, two eyes, two small arms on the sides, four legs. No mouth, no decoration.
void drawPet(int x, int y, const Pose& p) {
  x += p.dx; y += p.dy;
  display.fillRect(x, y, PW, PH, SSD1306_WHITE);                        // body
  display.fillRect(x - 7, y + 11 - p.armL, 7, 7, SSD1306_WHITE);        // left arm
  display.fillRect(x + PW, y + 11 - p.armR, 7, 7, SSD1306_WHITE);       // right arm
  for (int i = 0; i < 4; i++) {                                         // legs
    int h = (p.legs && (i % 2) == (p.legs - 1)) ? 3 : 6;
    display.fillRect(x + 5 + i * 10, y + PH, 5, h, SSD1306_WHITE);
  }
  int ey = y + 8 + p.eyeDy;                                             // eyes
  int exs[2] = { x + 11 + p.eyeDx, x + PW - 16 + p.eyeDx };
  for (int k = 0; k < 2; k++) {
    int e = exs[k];
    switch (p.eyes) {
      case 0: display.fillRect(e, ey, 5, 8, SSD1306_BLACK); break;                      // open
      case 1: display.fillRect(e, ey + 5, 5, 2, SSD1306_BLACK); break;                  // closed
      case 2: for (int d = 0; d < 2; d++) {                                             // happy ^^
                display.drawLine(e, ey + 5 + d, e + 2, ey + 2 + d, SSD1306_BLACK);
                display.drawLine(e + 2, ey + 2 + d, e + 4, ey + 5 + d, SSD1306_BLACK);
              } break;
      case 3: for (int d = 0; d < 2; d++) {                                             // X
                display.drawLine(e + d, ey + 1, e + 4 + d, ey + 5, SSD1306_BLACK);
                display.drawLine(e + d, ey + 5, e + 4 + d, ey + 1, SSD1306_BLACK);
              } break;
      case 4: display.fillRect(e - 1, ey - 1, 7, 10, SSD1306_BLACK); break;             // wide open
      case 5: display.fillRect(e, ey + 2, 5, 6, SSD1306_BLACK);                         // sad: outer corners droop
              if (k == 0) display.fillTriangle(e, ey + 2, e + 4, ey + 2, e, ey + 5, SSD1306_WHITE);
              else        display.fillTriangle(e + 4, ey + 2, e, ey + 2, e + 4, ey + 5, SSD1306_WHITE);
              break;
    }
  }
}

void drawSparkline(int x, int y, int w, int h) {
  int n = min(histCount, w);
  if (n < 2) return;
  float mn = 1000, mx = -1000;
  for (int i = histCount - n; i < histCount; i++) { float v = histAt(i); mn = min(mn, v); mx = max(mx, v); }
  if (mx - mn < 1.0) { float c = (mx + mn) / 2; mn = c - 0.5; mx = c + 0.5; }
  int px = -1, py = -1;
  for (int k = 0; k < n; k++) {
    float v = histAt(histCount - n + k);
    int cx = x + k * (w - 1) / (n - 1);
    int cy = y + h - 1 - (int)((v - mn) / (mx - mn) * (h - 1));
    if (px >= 0) display.drawLine(px, py, cx, cy, SSD1306_WHITE);
    px = cx; py = cy;
  }
}

// ---- reactions (petting, startle, hot, cold, internet back) ----
void drawReaction(unsigned long now) {
  const int X = CX, Y = GY;
  int t = (now - reactStart) / 100;
  Pose p;
  switch (reaction) {
    case R_STARTLE: {
      p.eyes = 4; p.brow = 3; p.mouth = 2; p.armL = p.armR = 10;
      if (t < 8) p.dy = SCARE[t];
      else p.dx = (t % 2) ? 2 : -2;            // still trembling after landing
      drawPet(X, Y, p);
      if (t < 6) {                             // startle lines
        display.drawLine(X - 22, Y - 4, X - 14, Y + 2, SSD1306_WHITE);
        display.drawLine(X - 24, Y + 10, X - 15, Y + 10, SSD1306_WHITE);
        display.drawLine(X + PW + 22, Y - 4, X + PW + 14, Y + 2, SSD1306_WHITE);
        display.drawLine(X + PW + 24, Y + 10, X + PW + 15, Y + 10, SSD1306_WHITE);
      }
      display.setTextSize(2); display.setCursor(104, 0); display.print("!!"); display.setTextSize(1);
      break;
    }
    case R_PETTED: {
      unsigned long petFor = now - petStart;
      p.eyes = (petFor > 8000) ? 1 : 2;        // dozes off when petted for long
      p.mouth = 1; p.blush = 1;
      p.dy = (frame / 4) % 2;                  // nestles into your hand
      p.armL = p.armR = 3;
      drawPet(X, Y, p);
      for (int i = 0; i < 3; i++) {            // little hearts float up
        int hy = 20 - (int)((frame + i * 7) % 21);
        int hx = 8 + i * 48 + ((frame / 3 + i) % 2);
        if (hy >= 0) drawHeart(hx, hy);
      }
      break;
    }
    case R_HOT: {
      p.mouth = 2; p.brow = 2;
      p.eyes = (frame % 30 < 2) ? 1 : 0;
      p.armR = ((frame / 2) % 2) ? 12 : 5;     // fans itself
      drawPet(X, Y, p);
      for (int i = 0; i < 2; i++) {            // sweat drops
        int dy = (t * 2 + i * 7) % 16;
        drawDrop(i ? X + PW + 14 : X - 14, Y + dy, SSD1306_WHITE);
      }
      for (int i = 0; i < 3; i++) {            // heat waves above its head
        int sx = X + 8 + i * 14, base = 20 - (t + i * 3) % 8;
        for (int k = 0; k < 6; k++) display.drawPixel(sx + ((k / 2) % 2), base - k, SSD1306_WHITE);
      }
      break;
    }
    case R_COLD: {
      p.dx = (frame % 2) ? 2 : -2;             // shivers
      p.mouth = 3; p.brow = 2; p.armL = p.armR = 2;
      drawPet(X, Y, p);
      for (int i = 0; i < 6; i++) {            // snowflakes
        int fx = (i * 23 + (frame / 2) * (i % 2 ? 1 : -1) + 128) % 128;
        int fy = (i * 11 + frame) % 64;
        if (fx < X - 10 || fx > X + PW + 10 || fy < Y - 6) drawSnowflake(fx, fy);
      }
      break;
    }
    case R_ONLINE: {                           // internet is back
      p.eyes = 2; p.mouth = 6; p.blush = 1;
      p.dy = JUMP[t % 8];
      p.armL = p.armR = 10;
      drawPet(X, Y, p);
      drawWifiIcon(X + PW / 2, 20 + p.dy, false);
      break;
    }
    case R_LEARNED: {                          // learned the button: jumps, stars
      p.eyes = 2; p.blush = 1;
      p.dy = JUMP[t % 8];
      p.armL = p.armR = 11;
      drawPet(X, Y, p);
      int s = t % 2;
      drawSparkle(16, 10 + s * 5, 3 + s);
      drawSparkle(110, 12 - s * 4, 4 - s);
      break;
    }
    default: break;
  }
}

// ---- background: sun in the top-left corner by day, starry sky with moon at night ----
const uint8_t STAR_X[] = { 4, 22, 30, 50, 64, 79, 98, 110, 121, 14, 72, 104 };
const uint8_t STAR_Y[] = { 20, 4, 15, 3, 10, 2, 6, 17, 3, 11, 19, 25 };
void drawSky() {
  if (!cfgSky) return;
  int dn = dayNight();
  if (dn < 0) return;
  if (dn == 1) {                             // sun with slowly turning rays
    int cx = 11, cy = 10;
    display.fillCircle(cx, cy, 5, SSD1306_WHITE);
    float rot = (frame % 80) * 6.2832f / 80;
    for (int i = 0; i < 8; i++) {
      float a = rot + i * 0.7854f;
      display.drawLine(cx + cosf(a) * 7, cy + sinf(a) * 7, cx + cosf(a) * 10, cy + sinf(a) * 10, SSD1306_WHITE);
    }
  } else {                                   // moon + twinkling stars
    display.fillCircle(11, 9, 6, SSD1306_WHITE);
    display.fillCircle(14, 7, 6, SSD1306_BLACK);
    for (int i = 0; i < (int)sizeof(STAR_X); i++) {
      if (STAR_X[i] < 20 && STAR_Y[i] < 18) continue;          // a hold helye
      if ((frame / 3 + i * 7) % 23 == 0) continue;             // sometimes goes out
      if ((i + frame / 10) % 4 == 0) drawSparkle(STAR_X[i], STAR_Y[i], 1);
      else display.drawPixel(STAR_X[i], STAR_Y[i], SSD1306_WHITE);
    }
  }
}

// ---- resting ----
void drawIdle(unsigned long now) {
  unsigned long inState = now - stateSince;
  const int X = CX, Y = GY;
  Pose p;
  bool blink = (frame % 40) < 2;

  if (cfgStand && activity == ACT_NONE) {    // standing Claude: stands, blinks, now and then glances around
    unsigned long c = (now / 100) % 160;     // 16 s cycle
    if (c >= 60 && c < 75) p.eyeDx = -4;
    else if (c >= 110 && c < 125) p.eyeDx = 4;
    if (blink) p.eyes = 1;
    drawPet(X, Y, p);
    return;
  }

  if (inState > SLEEP_AFTER) {               // sleeping
    p.eyes = 1;
    p.dy = (frame / 15) % 2;
    p.mouth = ((frame / 15) % 2) ? 5 : 0;    // snores
    drawPet(X, Y, p);
    int k = (frame / 5) % 4;
    display.setTextSize(1); display.setCursor(X + PW + 4 + k * 2, 18 - k * 3); display.print("z");
    if (k > 1) { display.setTextSize(2); display.setCursor(X + PW + 12 + k * 2, 6 - k * 2); display.print("Z"); display.setTextSize(1); }
    return;
  }

  if (activity == ACT_NONE && now > nextAct) {
    // calm most of the time: half of the hobbies are just looking around
    activity = (random(100) < 50) ? ACT_LOOK : (Activity)random(1, ACT_COUNT);
    actStart = now;
    actLen = ACT_LENS[activity];
  }
  if (activity != ACT_NONE && now - actStart > actLen) {
    activity = ACT_NONE;
    nextAct = now + random(10000, 25000);    // long quiet pauses: just stands and blinks
  }
  int t = (now - actStart) / 100;
  int px = X;

  switch (activity) {
    case ACT_LOOK:
      p.eyeDx = t < 10 ? -4 : (t < 20 ? 4 : 0);
      p.brow = (t < 20) ? 3 : 0;
      if (blink) p.eyes = 1;
      break;
    case ACT_STRETCH:
      p.armL = p.armR = (t < 25) ? min(t, 12) : 0;
      p.eyes = 1; p.dy = (t > 5 && t < 25) ? -2 : 0;
      p.mouth = (t > 8 && t < 18) ? 2 : 1;
      break;
    case ACT_YAWN:
      p.eyes = 1; p.brow = 2;
      p.mouth = (t > 4 && t < 22) ? 2 : 0;
      p.armL = (t > 4 && t < 22) ? 6 : 0;
      break;
    case ACT_HOP:
      p.dy = JUMP[t % 8]; p.eyes = 2; p.mouth = 6; p.blush = 1;
      p.armL = p.armR = (JUMP[t % 8] < -4) ? 8 : 2;
      break;
    case ACT_DANCE:
      p.dx = ((t / 3) % 2) ? 5 : -5;
      p.armL = ((t / 3) % 2) ? 10 : 0; p.armR = ((t / 3) % 2) ? 0 : 10;
      p.legs = (t / 3) % 2 + 1; p.eyes = 2; p.mouth = 1; p.blush = 1;
      drawNote(6 + (t % 6), 4 + (t / 2) % 6);
      drawNote(112 - (t % 5), 10 - (t / 3) % 5);
      break;
    case ACT_WAVE: {
      bool up = (t / 3) % 2;
      p.armR = up ? 12 : 5; p.mouth = 1; p.blush = 1;
      if (blink) p.eyes = 1;
      int hx = X + PW + 10, hy = Y + 11 - p.armR;
      display.drawLine(hx + 6, hy - 2, hx + 9, hy - 5, SSD1306_WHITE);   // motion lines
      display.drawLine(hx + 8, hy + 3, hx + 12, hy + 1, SSD1306_WHITE);
      break;
    }
    case ACT_JUGGLE: {                       // juggles balls above its head
      int ph = t % 10, cyc = (t / 10) % 2;
      int bx = cyc ? X + 2 + ph * 4 : X + 42 - ph * 4;
      int by = 22 - (ph * (10 - ph)) * 4 / 5;
      display.fillCircle(bx, by, 3, SSD1306_WHITE);
      display.drawPixel(bx - 1, by - 1, SSD1306_BLACK);
      p.eyeDy = -2; p.eyeDx = constrain((bx - (X + 22)) / 5, -4, 4);
      p.brow = 1;
      if (ph < 2) { if (cyc) p.armL = 8; else p.armR = 8; }
      break;
    }
    case ACT_EXERCISE: {                     // crouches
      bool down = (t / 3) % 2;
      p.dy = down ? 4 : 0;
      p.armL = p.armR = down ? 7 : 0;
      p.mouth = down ? 2 : 7; p.brow = 1;
      if (t > 20) drawDrop(X - 14, Y + 2 + (t % 8), SSD1306_WHITE);
      break;
    }
    case ACT_SNEEZE: {                       // achoo!
      if (t < 10)      { p.eyes = 1; p.brow = 3; p.mouth = (t > 4) ? 2 : 5; p.dy = -(t / 3); }
      else if (t < 15) { p.eyes = 1; p.mouth = 6; p.dx = 4; p.armL = p.armR = 8;
                         for (int i = 0; i < 8; i++)          // spray
                           display.drawPixel(X + PW + 12 + i * 3 + (t - 10) * 3, Y + 16 + ((i * 5) % 9) - 4, SSD1306_WHITE);
                       }
      else             { p.mouth = 1; p.blush = 1; if (blink) p.eyes = 1; }
      break;
    }
    case ACT_WHISTLE: {                      // whistles
      p.mouth = 5;
      p.eyes = ((t / 8) % 2) ? 1 : 0;
      for (int i = 0; i < 2; i++) {
        int k = (t + i * 6) % 12;
        drawNote(X + PW + 8 + k * 2, Y + 8 - k * 2);
      }
      break;
    }
    case ACT_BUTTERFLY: {                    // follows a butterfly with its eyes, catches it at the end
      int bx = 64 + (int)(54 * sin(t * 0.21f));
      int by = 10 + (int)(7 * sin(t * 0.55f));
      if (t < 42) drawButterfly(bx, by);
      p.eyeDy = -2; p.eyeDx = constrain((bx - (X + 22)) / 10, -4, 4);
      p.brow = 3;
      if (t >= 40) { p.dy = JUMP[(t - 40) % 8]; p.armL = p.armR = 12; p.eyes = 2; p.mouth = 6; p.blush = 1; p.brow = 0; }
      break;
    }
    case ACT_PEEK: {                         // kiszalad a kepbol, aztan bekukucskal
      if (t < 10)      { px = X + t * 9; p.legs = (t % 2) + 1; }
      else if (t < 25) { px = 108; p.eyeDx = -3; p.brow = 3; p.armL = ((t / 3) % 2) ? 8 : 2; }
      else             { px = max(X, 108 - (t - 25) * 7); p.legs = (t % 2) + 1; p.eyeDx = -2; p.mouth = 6; p.blush = 1; }
      break;
    }
    case ACT_COFFEE: {                       // drinks coffee
      bool sip = (t % 12) >= 5 && (t % 12) < 9;
      int mx = X + PW + 9, my = Y + 6 - (sip ? 7 : 0);
      p.armR = sip ? 7 : 0;
      display.drawRoundRect(mx, my, 9, 11, 2, SSD1306_WHITE);
      display.drawFastHLine(mx + 1, my + 3, 7, SSD1306_WHITE);         // coffee level
      display.drawRect(mx + 9, my + 3, 3, 5, SSD1306_WHITE);           // handle
      if (!sip) for (int i = 0; i < 2; i++)                           // steam
        for (int k = 0; k < 5; k++) display.drawPixel(mx + 3 + i * 3 + ((k + t) / 2) % 2, my - 2 - k - (t % 3), SSD1306_WHITE);
      p.eyes = sip ? 1 : 0;
      p.mouth = sip ? 5 : 1;
      p.blush = sip;
      break;
    }
    case ACT_BALL: {                         // heads the ball, every third one flies high
      int ph = t % 10;
      bool big = ((t / 10) % 3) == 2;
      int hmax = big ? 20 : 12;
      bool hit = ph < 2;
      p.dy = hit ? -2 : 0;
      int bx = X + PW / 2 + (((t / 10) % 2) ? 3 : -3);
      int by = Y - 4 + p.dy - (ph * (10 - ph)) * hmax / 25;
      display.fillCircle(bx, by, 3, SSD1306_WHITE);
      display.drawPixel(bx - 1, by - 1, SSD1306_BLACK);
      display.drawPixel(bx + 1, by + 1, SSD1306_BLACK);
      p.eyeDy = -2; p.eyeDx = constrain((bx - (X + PW / 2)) / 2, -3, 3);
      p.eyes = hit ? 2 : 0;
      p.armL = p.armR = hit ? 7 : 2;
      if (big && ph >= 3 && ph <= 7) { p.armL = p.armR = 10; p.eyes = 2; }   // cheers
      break;
    }
    case ACT_TYPE: {                         // types on a typewriter
      px = SX;
      bool k = t % 2;
      p.armL = k ? 3 : 0; p.armR = k ? 0 : 3;
      p.eyeDx = 3; p.eyeDy = 1;
      int col = t % 12, line = (t / 12) % 4;
      int pxp = 84 - col * 2;                                          // a papir balra csuszik
      display.fillRect(pxp, 4, 30, 32, SSD1306_BLACK);
      display.drawRect(pxp, 4, 30, 32, SSD1306_WHITE);                 // paper
      for (int l = 0; l < line; l++) display.drawFastHLine(pxp + 3, 9 + l * 6, 24, SSD1306_WHITE);
      display.drawFastHLine(pxp + 3, 9 + line * 6, col * 2, SSD1306_WHITE);
      display.fillRoundRect(pxp - 4, 33, 38, 5, 2, SSD1306_WHITE);     // cylinder
      display.fillRoundRect(66, 38, 60, 22, 4, SSD1306_WHITE);         // typewriter body
      for (int r = 0; r < 3; r++)
        for (int c = 0; c < 8; c++) {
          int kx = 70 + c * 6 + (r % 2) * 3, ky = 44 + r * 5;
          bool pressed = (c == (t * 3 + r) % 8) && r == (t % 3);
          display.fillRect(kx, ky + (pressed ? 1 : 0), 4, pressed ? 2 : 3, SSD1306_BLACK);
        }
      if (col == 11) drawSparkle(122, 30, 3);                          // "ding!"
      break;
    }
    case ACT_GUITAR: {                       // plays guitar, notes float up
      px = X - 12;
      p.eyes = 2; p.blush = 1;
      p.dy = (t / 3) % 2;
      p.armR = ((t / 2) % 2) ? 5 : 1;
      int gx = px + PW + 8, gy = Y + 21 + p.dy;
      display.fillCircle(gx, gy, 7, SSD1306_WHITE);
      display.fillCircle(gx + 5, gy - 6, 5, SSD1306_WHITE);
      display.fillCircle(gx + 1, gy - 2, 2, SSD1306_BLACK);              // sound hole
      for (int k = 0; k < 2; k++) display.drawLine(gx + 8, gy - 9 + k, gx + 26, gy - 23 + k, SSD1306_WHITE);   // neck
      display.fillRect(gx + 25, gy - 27, 4, 6, SSD1306_WHITE);           // head
      for (int i = 0; i < 3; i++) {
        int k = (t + i * 5) % 15;
        drawNote(gx + 6 + i * 8 + (k / 4), gy - 12 - k * 2);
      }
      break;
    }
    case ACT_STARS: {                        // sits and watches the stars, happy at a shooting star
      static const uint8_t SXY[][2] = { {6, 6}, {22, 16}, {32, 4}, {98, 5}, {116, 15}, {88, 20}, {10, 24}, {122, 27}, {108, 3} };
      for (int i = 0; i < 9; i++) {
        if (((frame + i * 3) % 10) < 5) drawSparkle(SXY[i][0], SXY[i][1], 1 + (i % 2));
        else display.drawPixel(SXY[i][0], SXY[i][1], SSD1306_WHITE);
      }
      display.fillCircle(64, 9, 6, SSD1306_WHITE);                     // crescent moon
      display.fillCircle(67, 7, 5, SSD1306_BLACK);
      p.dy = 3; p.eyeDy = -2;
      if (t >= 12 && t < 22) {                                         // shooting star
        int sx = 124 - (t - 12) * 12, sy = 2 + (t - 12) * 2;
        display.drawLine(sx, sy, sx + 9, sy - 3, SSD1306_WHITE);
        display.fillCircle(sx, sy, 1, SSD1306_WHITE);
        p.eyeDx = constrain((sx - 64) / 14, -4, 4);
        p.eyes = 4;
      } else if (t >= 22) { p.eyes = 2; p.armL = p.armR = 9; p.blush = 1; }
      else if (blink) p.eyes = 1;
      break;
    }
    case ACT_ROPE: {                         // skips rope
      int ph = t % 8;
      p.dy = (ph == 0) ? -8 : ((ph == 1 || ph == 7) ? -5 : 0);
      p.eyes = 2; p.blush = 1;
      p.legs = (ph == 0) ? 0 : 0;
      p.armL = p.armR = 2;
      break;
    }
    default:
      if (blink) p.eyes = 1;                 // just stands calmly (no bobbing)
      if ((frame / 50) % 5 == 4) p.eyeDx = 2; // sometimes glances sideways
  }

  // ugrokotel: a test mogott halad felfele, elotte lefele
  auto rope = [&](bool front) {
    int ph = ((now - actStart) / 100) % 8;
    float th = ph * 6.2832f / 8;
    int hy = Y + 11 - p.armL + 3 + p.dy;
    int hl = px - 4, hr = px + PW + 4;
    int mid = hy + (int)(30 * cosf(th));
    bool isFront = sinf(th) >= 0;
    if (isFront != front) return;
    int lx = hl, ly = hy;
    for (int s = 1; s <= 12; s++) {
      float u = s / 12.0f;
      int x = hl + (int)((hr - hl) * u);
      int y = hy + (int)((mid - hy) * sinf(3.1416f * u));
      display.drawLine(lx, ly, x, y, front ? SSD1306_INVERSE : SSD1306_WHITE);
      lx = x; ly = y;
    }
  };
  if (activity == ACT_ROPE) rope(false);
  drawPet(px, Y, p);
  if (activity == ACT_ROPE) rope(true);
}

// ---- learning a remote button: the figure watches, the remote "beams" ----
void drawLearn() {
  Pose p;
  p.eyeDx = 4; p.eyes = ((frame % 30) < 2) ? 1 : 4;
  p.armR = ((frame / 5) % 2) ? 8 : 3;
  drawPet(SX, GY, p);
  int rx = 104, ry = 18 + ((frame / 6) % 2);
  display.fillRoundRect(rx, ry, 16, 40, 4, SSD1306_WHITE);           // remote
  display.fillCircle(rx + 8, ry + 6, 2, SSD1306_BLACK);
  for (int r = 0; r < 4; r++)
    for (int c = 0; c < 2; c++) display.fillRect(rx + 4 + c * 6, ry + 14 + r * 6, 3, 3, SSD1306_BLACK);
  int w = (frame / 3) % 4;                                           // signal waves towards the figure
  for (int i = 0; i <= w; i++) display.drawCircleHelper(rx, ry + 6, 5 + i * 6, 9, SSD1306_WHITE);
}

// ---- no internet ----
// ---- no internet: what to do, with the setup address in big letters ----
void drawSetup() {
  display.fillScreen(SSD1306_BLACK);         // no sky behind the text
  display.setTextSize(1);
  display.setCursor(0, 0);  display.print("No internet. Set up:");
  display.setCursor(0, 12); display.print("1. WiFi on phone:");
  display.setCursor(0, 22); display.print("   "); display.print(AP_NAME);
  display.setCursor(0, 33); display.print("2. Open in browser:");
  display.setTextSize(2);
  display.setCursor(16, 46); display.print("10.0.0.1");
  display.setTextSize(1);
}

void drawOffline() {
  const int X = CX, Y = GY;
  Pose p;
  p.eyes = 5; p.eyeDy = 2;                   // sad eyes, looks down
  p.dy = (frame / 20) % 2;                   // slow, sad breathing
  if ((frame % 50) < 2) p.eyes = 1;
  drawPet(X, Y, p);
  drawWifiIcon(X + PW / 2, 20, true);        // crossed-out WiFi icon above its head
}

void drawScene() {
  unsigned long now = millis();
  unsigned long inState = now - stateSince;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  if (irLearn < 0) drawSky();                // sun / stars behind every screen

  if (apMode && WiFi.status() != WL_CONNECTED) { drawSetup(); display.display(); return; }
  if (reaction != R_NONE) { drawReaction(now); display.display(); return; }
  if (irLearn >= 0)       { drawLearn();       display.display(); return; }
  if (wasOffline)         { drawOffline();     display.display(); return; }

  bool blink = (frame % 40) < 2;
  Pose p;
  if (blink) p.eyes = 1;

  switch (state) {
    case IDLE:
      drawIdle(now);
      break;

    case THINKING: {                           // thought bubble
      p.dx = ((frame / 8) % 2);
      p.eyeDy = -2;
      p.eyeDx = ((frame / 20) % 2) ? 3 : -1;
      p.brow = 3; p.mouth = 7;
      if ((frame / 5) % 6 == 0) p.armL = 12;   // vakarja a fejet
      drawPet(SX, GY, p);
      display.fillCircle(58, 22, 2, SSD1306_WHITE);
      display.fillCircle(66, 14, 3, SSD1306_WHITE);
      display.drawRoundRect(74, 1, 52, 24, 10, SSD1306_WHITE);
      int dots = (frame / 4) % 4;
      for (int i = 0; i < dots; i++) display.fillCircle(88 + i * 12, 13, 3, SSD1306_WHITE);
      break;
    }

    case CODING: {                             // types on a laptop
      p.eyeDy = 2; p.eyeDx = 3; p.brow = 1;
      p.mouth = ((frame / 30) % 4 == 3) ? 1 : 7;
      if (frame % 2) p.armL = 3; else p.armR = 3;
      drawPet(SX, GY, p);
      display.drawRoundRect(68, 18, 56, 36, 3, SSD1306_WHITE);        // screen
      display.fillRoundRect(62, 55, 66, 4, 1, SSD1306_WHITE);         // keyboard
      display.drawFastHLine(66, 54, 60, SSD1306_WHITE);
      int off = (frame / 3) % 8;
      for (int i = 0; i < 5; i++) {
        int w = CODE_W[(off + i) % 8];
        int indent = ((off + i) % 3) * 4;
        display.drawFastHLine(72 + indent, 23 + i * 6, min(w, 48 - indent), SSD1306_WHITE);
      }
      if ((frame / 3) % 2) display.fillRect(72 + min((int)CODE_W[(off + 4) % 8], 40) + 2, 46, 3, 4, SSD1306_WHITE);
      break;
    }

    case WORKING: {                            // carries a box back and forth
      int span = 80, ph = (frame * 2) % (span * 2);
      bool right = ph < span;
      int x = 2 + (right ? ph : span * 2 - ph);
      p.legs = (frame % 2) + 1;
      p.eyeDx = right ? 3 : -3; p.brow = 1;
      p.armL = p.armR = 14;
      p.mouth = 7;
      drawPet(x, GY, p);
      display.drawRect(x + 8, GY - 15, 28, 13, SSD1306_WHITE);       // box
      display.drawFastHLine(x + 8, GY - 11, 28, SSD1306_WHITE);
      display.drawFastVLine(x + 22, GY - 15, 4, SSD1306_WHITE);
      for (int i = 0; i < 3; i++)                                     // dust
        if ((frame + i) % 3 == 0) display.fillCircle(right ? x - 6 - i * 5 : x + PW + 6 + i * 5, 60 - i, 1, SSD1306_WHITE);
      break;
    }

    case READING: {                            // reads with a magnifier
      p.eyeDx = 3; p.eyeDy = ((frame / 6) % 2); p.brow = 1;
      p.armR = 6;
      drawPet(SX, GY, p);
      display.drawRoundRect(68, 2, 56, 60, 3, SSD1306_WHITE);         // sheet
      display.drawLine(114, 2, 123, 11, SSD1306_WHITE);               // folded corner
      for (int i = 0; i < 7; i++) display.drawFastHLine(73, 9 + i * 7, min((int)CODE_W[i], 42), SSD1306_WHITE);
      int line = (frame / 8) % 7;
      int mx = 76 + (frame % 8) * 4, my = 9 + line * 7;
      display.drawCircle(mx, my, 7, SSD1306_WHITE);
      display.drawCircle(mx, my, 6, SSD1306_WHITE);
      display.drawLine(mx + 5, my + 5, mx + 10, my + 10, SSD1306_WHITE);
      display.drawLine(mx + 6, my + 5, mx + 11, my + 10, SSD1306_WHITE);
      break;
    }

    case WAITING: {                            // waiting for you: question mark + waving
      p.armR = ((frame / 6) % 2) ? 12 : 4;
      p.mouth = 1; p.brow = 3;
      drawPet(CX, GY, p);
      display.setTextSize(3);
      display.setCursor(56, ((frame / 4) % 2) ? 0 : 2);
      display.print("?");
      display.setTextSize(1);
      break;
    }

    case DONE: {                               // done: jumps, stars
      p.eyes = 2; p.mouth = 6; p.blush = 1;
      p.dy = JUMP[frame % 8];
      p.armL = p.armR = 12;
      drawPet(CX, GY, p);
      int s = (frame / 2) % 2;
      drawSparkle(14, 12 + s * 6, 3 + s);
      drawSparkle(112, 8 + (1 - s) * 6, 4 - s);
      drawSparkle(24, 40 - s * 4, 2 + s);
      drawSparkle(104, 38 + s * 4, 3 - s);
      break;
    }

    case HELLO: {                              // waves hello
      p.eyes = 2; p.mouth = 1; p.blush = 1;
      bool up = (frame / 3) % 2;
      p.armR = up ? 12 : 4;
      drawPet(CX, GY, p);
      int hx = CX + PW + 10, hy = GY + 11 - p.armR;
      display.drawLine(hx + 6, hy - 2, hx + 9, hy - 5, SSD1306_WHITE);
      display.drawLine(hx + 8, hy + 3, hx + 12, hy + 1, SSD1306_WHITE);
      break;
    }

    case ERROR_ST: {                           // error: X eyes, shaking
      p.eyes = 3; p.mouth = 2; p.brow = 2;
      p.dx = (frame % 2) ? 2 : -2;
      p.armL = p.armR = 8;
      drawPet(CX, GY, p);
      display.setTextSize(3);
      display.setCursor(56, 0); display.print("!");
      display.setTextSize(1);
      drawDrop(CX - 14, GY + 4 + (frame % 10), SSD1306_WHITE);
      break;
    }

    case TEMP: {                               // holds a thermometer, the number and the graph next to it
      int t = inState / 100;
      p.eyeDx = 3; p.eyeDy = -1; p.armR = 6; p.brow = 3;
      if (t > 20) { p.mouth = 1; p.brow = 0; p.eyes = blink ? 1 : 0; }
      drawPet(SX, GY, p);
      int tx = 58;
      display.drawRoundRect(tx, 4, 9, 42, 4, SSD1306_WHITE);
      display.fillCircle(tx + 4, 50, 6, SSD1306_WHITE);
      for (int i = 0; i < 4; i++) display.drawFastHLine(tx + 10, 10 + i * 9, 3, SSD1306_WHITE);
      int level = 36;
      if (!isnan(tempC)) level = constrain((int)((tempC - 10) * 36 / 25), 2, 36);
      int lv = min(t * 2, level);
      display.fillRect(tx + 2, 46 - lv, 5, lv + 1, SSD1306_WHITE);
      display.setTextSize(2);
      display.setCursor(76, 10);
      if (isnan(tempC)) display.print("--");
      else display.print(tempC, 1);
      display.setTextSize(1);
      display.write(248);
      drawSparkline(76, 36, 50, 22);
      break;
    }
    default: break;
  }
  display.display();
}

// ================== SENSORS ==================
volatile uint16_t clapPulses = 0;
void IRAM_ATTR onClap() { clapPulses++; }

bool isTouched() {
#if defined(TOUCH_TTP223)
  return digitalRead(TOUCH_PIN) == HIGH;
#elif defined(TOUCH_NATIVE)
  return touchRead(TOUCH_PIN) < TOUCH_THRESHOLD;
#else
  return false;
#endif
}

void sensorsLoop(unsigned long now) {
  // clap -> startle. Pulses are counted every 300 ms:
  // one clap is 1-6 pulses; many more is noise (e.g. module not connected, pin "floating") -> no startle
  static unsigned long lastClapCheck = 0;
  if (now - lastClapCheck > 300) {
    lastClapCheck = now;
    uint16_t n = clapPulses; clapPulses = 0;
    clapFlag = (n >= 1 && n <= 6);
  }
  if (clapFlag) {
    clapFlag = false;
    if (cfgClap && !cfgStand && now > quietUntil && now - lastClap > 2000 && reaction != R_PETTED) {
      lastClap = now;
      startReaction(R_STARTLE, 1600);
    }
  }

  // petting
  static unsigned long lastTouchCheck = 0;
  if (now - lastTouchCheck > 50) {
    lastTouchCheck = now;
    if (cfgTouch && isTouched()) {
      if (reaction != R_PETTED) { startReaction(R_PETTED, 1500); petStart = now; }
      reactUntil = now + 1500;               // stays as long as you pet it
      if (state == IDLE) stateSince = now;
    }
  }

  // hot / cold: for about 3 s every 15 s
  if (cfgMood && !cfgStand && reaction == R_NONE && !isnan(tempC) && now - lastMood > MOOD_EVERY_MS &&
      state != TEMP && state != HELLO && state != DONE && state != ERROR_ST) {
    lastMood = now;
    if (tempC > HOT_C) startReaction(R_HOT, MOOD_LEN_MS);
    else if (tempC < COLD_C) startReaction(R_COLD, MOOD_LEN_MS);
  }

  if (reaction != R_NONE && now > reactUntil) reaction = R_NONE;
}

// ================== SETUP / LOOP ==================
void setup() {
  Serial.begin(115200);
  randomSeed(esp_random());
  loadConfig();

  buzzInit();
  pinMode(CLAP_PIN, INPUT);
  attachInterrupt(digitalPinToInterrupt(CLAP_PIN), onClap, CLAP_EDGE);
  pinMode(IR_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(IR_PIN), onIr, CHANGE);
  loadIr();
#ifdef TOUCH_TTP223
  pinMode(TOUCH_PIN, INPUT_PULLDOWN);   // so it does not "float" when unconnected (it would think it is being petted all the time)
#endif

  Wire.begin(OLED_SDA, OLED_SCL);
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    Serial.println("OLED not found - check wiring / address (0x3C / 0x3D)");
  }
  display.cp437(true);
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println("DeskBot");
  display.println();
  display.display();

#ifdef SENSOR_DHT
  dht.begin();
#endif
#ifdef SENSOR_DS18B20
  ds.begin();
  ds.setWaitForConversion(false);
  ds.requestTemperatures();
#endif

  loadWifi();
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("deskbot");
  if (wifiSsid.length()) {
    display.println("Connecting to WiFi..."); display.display();
    WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) { delay(250); Serial.print("."); serialLoop(); }
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("\nIP: "); Serial.println(WiFi.localIP());   // IP only on USB; the screen shows an address only without internet
  } else {
    startAP();                                                  // no (working) WiFi -> setup WiFi + instructions on screen
  }

  server.on("/", handleRoot);
  server.on("/state", handleState);
  server.on("/status", handleStatus);
  server.on("/history", handleHistory);
  server.on("/config", handleConfig);
  server.on("/trick", handleTrick);
  server.on("/ir", handleIr);
  server.on("/irlearn", handleIrLearn);
  server.on("/irclear", handleIrClear);
  server.on("/reset", handleReset);
  server.on("/wifi", handleWifiPage);
  server.on("/wifisave", HTTP_POST, handleWifiSave);
  server.on("/factoryreset", handleFactoryReset);
  server.onNotFound(handleNotFound);
  server.begin();

  setState(HELLO);
  applyDisplay();          // always starts with the display on
}

void loop() {
  server.handleClient();
  if (apMode) dns.processNextRequest();
  serialLoop();
  unsigned long now = millis();

  if (now - lastSensor > 2500) {
    lastSensor = now;
    readSensor();
    if (!isnan(tempC) && (histCount == 0 || now - lastHist >= HIST_EVERY)) { lastHist = now; pushHistory(tempC); }
  }

  // wifi: after 3 s offline -> sad face; after 60 s (or no saved WiFi) -> setup WiFi + instructions
  if (WiFi.status() != WL_CONNECTED) {
    if (wifiLostAt == 0) wifiLostAt = now;
    if (!wasOffline && now - wifiLostAt > OFFLINE_AFTER) wasOffline = true;
    if (!apMode && (now - wifiLostAt > AP_AFTER || !wifiSsid.length())) startAP();
    // retrying makes the setup WiFi hop channels, so while it is on, retry only once a minute
    if (wifiSsid.length() && now - lastWifiTry > (apMode ? 60000UL : 10000UL)) {
      lastWifiTry = now; WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    }
  } else {
    wifiLostAt = 0;
    if (!netStarted) {
      netStarted = true;
      MDNS.begin("deskbot");
      configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.google.com");   // Hungarian time with DST
    }
    if (apMode) stopAP();
    if (wasOffline) { wasOffline = false; startReaction(R_ONLINE, 2500); }
  }


  if (STATE_TIMEOUT[state] && now - stateSince > STATE_TIMEOUT[state]) setState(IDLE);

  sensorsLoop(now);
  irLoop(now);
  buzzerLoop(now);
  static unsigned long lastHush = 0;           // safety: with no melody playing, keep the beeper silent
  if (!mel && now - lastHush > 1000) { lastHush = now; buzzOff(); }

  if (cfgDisplay && now - lastFrame > 100) { lastFrame = now; frame++; drawScene(); }
}

