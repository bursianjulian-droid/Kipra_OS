#include <SPI.h>
#include <math.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WiFiClientSecure.h>
#include <EEPROM.h>
#include <time.h>
#include <sys/time.h>

// ================== Design-Farben ==================
#define UI_BG     0x0862   // sehr dunkles Blau
#define UI_BAR    0x10C4   // Leisten
#define UI_CARD   0x1926   // Karten
#define UI_LINE   0x31E9   // feine Rahmen
#define UI_ACCENT 0x3D9F   // helles Blau
#define UI_MUTED  0x8C76   // Grau-Blau

TFT_eSPI tft = TFT_eSPI();

int brightness = 255;   // Displayhelligkeit 35..255
bool autoBright = true;
unsigned long lastActivity = 0;
int saverMinute = -1;

// ---------- Eigene Apps aus dem Baukasten ----------
#define ADDR_USERAPPS 420   // 3 x 200 Bytes (bis 1020)
#define MAX_ELEM 10
struct Element {
  int16_t x, y;
  uint8_t type : 4;   // 0 Text, 1 Knopf, 2 Zahl, 3 Kasten
  uint8_t color : 4;
  uint8_t action;
  int8_t target;      // verknuepftes Element (oder App), -1 = keins
  char label[11];
};
struct UserApp {
  uint8_t used;       // 0xA8 = belegt
  char name[10];
  uint8_t bg;
  uint8_t count;
  uint8_t pub;        // 0 privat, 1 im Store, 2 im Store und geladen
  Element el[MAX_ELEM];
};
static_assert(sizeof(UserApp) <= 200, "UserApp passt nicht in den Speicherplatz");
UserApp userApps[3];
int editApp = 0;
int editElem = 0;
int edMode = 0;       // 0 Flaeche, 1 Neu-Menue, 2 Element-Menue, 3 Verschieben
int runValues[MAX_ELEM];
uint16_t runHidden = 0;
int runBg = 0;
bool testMode = false;   // App wird gerade aus dem Editor getestet
int testApp = 0;
int storeScroll = 0;
int kbTarget = 0;     // Tastatur: 0 = Notiz, 1 = App-Name, 2 = Beschriftung

#define TFT_BL 27
#define BTN_BOOT 0
// RGB-LED auf dem Board (leuchtet bei LOW)
// ================== Auto-Update ==================
const int KIPRA_VERSION = 1;   // bei jedem neuen Update um 1 erhoehen (bis 254)
// Ordner mit version.txt und firmware.bin (dein GitHub-Name eintragen)
const char* UPDATE_URL = "https://github.com/bursianjulian-droid/Kipra-OS;
#define ADDR_UPDATE 1021       // zuletzt installierte Online-Version

#define LDR_PIN 34        // Lichtsensor auf dem Board
#define LDR_HELL 0        // Messwert bei viel Licht
#define LDR_DUNKEL 800    // Messwert im Dunkeln
#define SAVER_NACH_MS 60000UL
#define LED_R 4
#define LED_G 17
#define LED_B 16

// EEPROM Speicher-Layout (1024 Bytes)
#define EEPROM_SIZE 1024
#define EEPROM_MAGIC 0x43
#define ADDR_MAGIC 0
#define ADDR_SSID 1        // 64 Bytes
#define ADDR_PASS 65       // 64 Bytes
#define ADDR_TIME 130      // 8 Bytes
#define ADDR_PIN_EN 140    // 1 Byte
#define ADDR_PIN 141       // 5 Bytes
#define ADDR_NOTES 150     // 6 * 32 Bytes = 192 Bytes
#define ADDR_NOTE_DONE 350 // 6 Bytes
#define ADDR_STORE 400     // 2 Bytes: Kennung + installierte Spiele

enum Screen {
  LOCKSCREEN, PIN_CHECK, HOME,
  APP_PAINT, APP_WIFI, APP_WIFI_PASS,
  APP_SETTINGS, PIN_SETUP, APP_CALC, APP_TIMER, APP_NOTES, APP_NOTE_ADD,
  APP_SNAKE, APP_TTT, APP_WEATHER, APP_DICE, APP_LIGHT,
  APP_PONG, APP_MEMORY, APP_REACT, APP_CALENDAR, APP_COUNTER, APP_INFO, APP_STORE, APP_PANEL, APP_LED,
  APP_BUILDER, APP_EDIT, APP_RUN, APP_SAVER
};
Screen currentScreen = LOCKSCREEN;
int homePage = 0;

unsigned long lastTouch = 0;
unsigned long lastBtnPress = 0;
unsigned long lastClockUpdate = 0;
unsigned long lastTimeSave = 0;
bool screenOn = true;

// PIN-Variablen
bool pinEnabled = false;
String savedPIN = "";
String enteredPIN = "";

// Paint-Variablen
uint16_t paintColor = TFT_YELLOW;
const uint16_t paletteColors[7] = {
  TFT_YELLOW, TFT_RED, TFT_GREEN, TFT_CYAN, TFT_MAGENTA, TFT_WHITE, TFT_BLACK
};
int lastPaintX = -1;
int lastPaintY = -1;

// WLAN & Tastatur
String wifiSSIDs[8];
int wifiRSSIs[8];
int wifiCount = 0;
String selectedSSID = "";
String inputPass = "";
int kbPage = 0;

const char* kbRows[3][3] = {
  { "qwertzuiop", "asdfghjkl", "yxcvbnm._-" },
  { "QWERTZUIOP", "ASDFGHJKL", "YXCVBNM@#!" },
  { "1234567890", "-/:;()$&@?", "+=*#%!?_.," }
};

const char* wochentage[7] = {
  "Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"
};

// Taschenrechner-Variablen
String calcDisplay = "0";
double calcFirstVal = 0;
char calcOp = 0;
bool calcNewInput = true;

// Timer & Stoppuhr Variablen
bool isTimerMode = false;
bool timerRunning = false;
unsigned long swStartMillis = 0;
unsigned long swElapsed = 0;
unsigned long cdTotalMs = 60000;
unsigned long cdRemainingMs = 60000;
unsigned long cdLastTick = 0;
bool alarmFlashing = false;

// Notizen / Einkaufsliste
String notesList[6];
bool notesDone[6];

// Slide-to-Unlock Regler
int sliderX = 28;
int lastSliderX = 28;
const int SLIDER_MIN_X = 28;
const int SLIDER_MAX_X = 242;
const int SLIDER_Y = 385;
void saveStringToEEPROM(int addr, String data, int maxLen) {
  for (int i = 0; i < maxLen; i++) {
    if (i < (int)data.length()) EEPROM.write(addr + i, data[i]);
    else EEPROM.write(addr + i, 0);
  }
}

String readStringFromEEPROM(int addr, int maxLen) {
  char buf[65];
  int limit = min(maxLen, 64);
  for (int i = 0; i < limit; i++) {
    buf[i] = EEPROM.read(addr + i);
  }
  buf[limit] = '\0';
  return String(buf);
}

void saveWiFiToEEPROM(String ssid, String pass) {
  EEPROM.write(ADDR_MAGIC, EEPROM_MAGIC);
  saveStringToEEPROM(ADDR_SSID, ssid, 64);
  saveStringToEEPROM(ADDR_PASS, pass, 64);
  EEPROM.commit();
}

void savePINToEEPROM(bool enabled, String pin) {
  EEPROM.write(ADDR_MAGIC, EEPROM_MAGIC);
  EEPROM.write(ADDR_PIN_EN, enabled ? 1 : 0);
  saveStringToEEPROM(ADDR_PIN, pin, 5);
  EEPROM.commit();
  pinEnabled = enabled;
  savedPIN = pin;
}

void saveNotesToEEPROM() {
  EEPROM.write(ADDR_MAGIC, EEPROM_MAGIC);
  for (int i = 0; i < 6; i++) {
    saveStringToEEPROM(ADDR_NOTES + i * 32, notesList[i], 32);
    EEPROM.write(ADDR_NOTE_DONE + i, notesDone[i] ? 1 : 0);
  }
  EEPROM.commit();
}

void loadNotesFromEEPROM() {
  for (int i = 0; i < 6; i++) {
    notesList[i] = readStringFromEEPROM(ADDR_NOTES + i * 32, 32);
    notesDone[i] = (EEPROM.read(ADDR_NOTE_DONE + i) == 1);
  }
}

void saveTimeBackupToEEPROM() {
  time_t now;
  time(&now);
  if (now > 1700000000) {
    EEPROM.put(ADDR_TIME, now);
    EEPROM.commit();
  }
}

void restoreTimeBackupFromEEPROM() {
  if (EEPROM.read(ADDR_MAGIC) == EEPROM_MAGIC) {
    time_t savedTime = 0;
    EEPROM.get(ADDR_TIME, savedTime);
    if (savedTime > 1700000000) {
      struct timeval tv = { .tv_sec = savedTime, .tv_usec = 0 };
      settimeofday(&tv, NULL);
    }
  }
}

void toggleScreenPower() {
  screenOn = !screenOn;
  analogWrite(TFT_BL, screenOn ? brightness : 0);
  lastActivity = millis();
}

void syncNTPTime() {
  configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "de.pool.ntp.org", "ptbtime1.ptb.de", "pool.ntp.org");
}

bool hasValidTime(struct tm* timeinfo) {
  if (!getLocalTime(timeinfo, 10)) return false;
  return (timeinfo->tm_year + 1900) >= 2024;
}

String getShortTime() {
  struct tm timeinfo;
  if (hasValidTime(&timeinfo)) {
    char buf[16];
    sprintf(buf, "%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
    return String(buf);
  }
  return "--:--";
}

String getFullTime() {
  struct tm timeinfo;
  if (hasValidTime(&timeinfo)) {
    char buf[16];
    sprintf(buf, "%02d:%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
    return String(buf);
  }
  return "--:--:--";
}

String getDateString() {
  struct tm timeinfo;
  if (hasValidTime(&timeinfo)) {
    char buf[32];
    sprintf(buf, "%02d.%02d.%04d", timeinfo.tm_mday, timeinfo.tm_mon + 1, timeinfo.tm_year + 1900);
    return String(buf);
  }
  return "WLAN verbinden";
}

void drawHome();
void drawAppPaint();
void drawAppWiFi();
void drawAppTimer();
void drawAppSettings();
void drawAppCalc();
void drawAppNotes();

void drawStatusBar(bool full);
void appBackground();
void fancyRect(int x, int y, int w, int h, int r, uint16_t col);
void drawKeyboardInput();
void drawKeyboard(bool isNoteMode);
void drawHomeButton();
void drawBuilder();
void finishAppText();
void checkUpdate(bool manual);
void applyBacklight();
void drawStoreList();
void saveUserApp(int i);
void runUserApp(int i);
void drawAppStore();
void loadUserApps();
uint16_t mixColor(uint16_t a, uint16_t b, int t);
void gradRound(int x, int y, int w, int h, int r, uint16_t top, uint16_t bottom);
void drawWallpaper(int y0, int y1);
int ledColor = 0;
bool ledRainbow = false;
void setLed(int c);
void ledStep();
void drawLockScreen();
void drawIcon(int id, int x, int y, uint16_t bg);
void drawStatusBar();

void drawSliderKnob(int x) {
  if (lastSliderX != x) {
    tft.fillRoundRect(lastSliderX, SLIDER_Y + 4, 50, 44, 18, UI_CARD);
  }
  if (x < 95) {
    tft.setTextColor(TFT_LIGHTGREY, UI_CARD);
    tft.setTextSize(2);
    tft.setCursor(98, SLIDER_Y + 18);
    tft.print(">>> Entsperren");
  }
  tft.fillRoundRect(x, SLIDER_Y + 4, 50, 44, 18, UI_ACCENT);
  tft.setTextColor(TFT_BLACK);
  tft.setTextSize(2);
  tft.setCursor(x + 14, SLIDER_Y + 18);
  tft.print(">>");
  lastSliderX = x;
}

void drawLockScreenTime() {
  struct tm t;
  bool valid = hasValidTime(&t);
  const uint16_t card = 0x0866;

  tft.setTextColor(TFT_WHITE, card);
  tft.setTextSize(8);
  tft.setCursor(40, 72);
  tft.print(getShortTime());

  // Sekundenbalken mit Farbverlauf
  int w = valid ? min(240, (t.tm_sec * 240) / 59) : 0;
  for (int i = 0; i < 240; i += 6)
    tft.fillRect(40 + i, 148, 5, 6, i < w ? mixColor(0x07FF, 0xF81F, i) : UI_LINE);

  String day = valid ? String(wochentage[t.tm_wday]) : String("Keine Uhrzeit");
  String date = getDateString();
  tft.fillRect(30, 166, 260, 48, card);
  tft.setTextSize(2);
  tft.setTextColor(0x07FF, card);
  tft.setCursor((320 - (int)day.length() * 12) / 2, 170);
  tft.print(day);
  tft.setTextColor(TFT_LIGHTGREY, card);
  tft.setCursor((320 - (int)date.length() * 12) / 2, 196);
  tft.print(date);
}

void drawLockScreen() {
  currentScreen = LOCKSCREEN;
  sliderX = SLIDER_MIN_X;
  lastSliderX = SLIDER_MIN_X;

  drawWallpaper(0, 480);
  // Mond
  tft.fillCircle(268, 30, 17, 0xFF38);
  tft.fillCircle(276, 25, 15, 0x0005);
  // Berge
  tft.fillTriangle(-40, 380, 80, 270, 200, 380, 0x10CB);
  tft.fillTriangle(100, 380, 235, 250, 370, 380, 0x0889);
  tft.fillTriangle(80, 270, 62, 287, 98, 287, 0xCE9F);
  tft.fillTriangle(235, 250, 215, 269, 255, 269, 0xCE9F);

  // Uhr-Karte mit Leuchtrand
  tft.fillRoundRect(20, 52, 280, 172, 22, 0x0866);
  tft.drawRoundRect(20, 52, 280, 172, 22, 0x3D9F);
  tft.drawRoundRect(19, 51, 282, 174, 23, 0x21CF);
  drawLockScreenTime();

  tft.fillRoundRect(24, SLIDER_Y, 272, 52, 22, UI_CARD);
  tft.drawRoundRect(24, SLIDER_Y, 272, 52, 22, 0x07FF);
  drawSliderKnob(sliderX);

  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(2);
  tft.setCursor(112, 450);
  tft.print("Kipra OS");
}

void drawPinScreen(bool setupMode) {
  currentScreen = setupMode ? PIN_SETUP : PIN_CHECK;
  tft.fillScreen(UI_BG);

  tft.setTextColor(TFT_CYAN);
  tft.setTextSize(2);
  String title = setupMode ? "Neue 4-stellige PIN:" : "Kipra OS PIN:";
  tft.setCursor((320 - title.length() * 12) / 2, 35);
  tft.print(title);

  for (int i = 0; i < 4; i++) {
    int cx = 92 + i * 45;
    if (i < (int)enteredPIN.length()) {
      tft.fillCircle(cx, 85, 11, TFT_GREEN);
    } else {
      tft.drawCircle(cx, 85, 11, TFT_WHITE);
    }
  }

  const char* labels[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "C", "0", "<" };
  for (int i = 0; i < 12; i++) {
    int bx = 35 + (i % 3) * 88;
    int by = 125 + (i / 3) * 72;
    uint16_t col = (i == 9) ? TFT_MAROON : ((i == 11) ? TFT_DARKGREY : UI_CARD);
    tft.fillRoundRect(bx, by, 74, 60, 12, col);
    tft.drawRoundRect(bx, by, 74, 60, 12, TFT_LIGHTGREY);
    tft.setTextColor(TFT_WHITE);
    tft.setTextSize(3);
    tft.setCursor(bx + 28, by + 18);
    tft.print(labels[i]);
  }
}

// ================== Grafik-Effekte ==================
// Mischt zwei Farben, t = 0..255
uint16_t mixColor(uint16_t a, uint16_t b, int t) {
  int r = ((a >> 11) & 31) + ((((b >> 11) & 31) - ((a >> 11) & 31)) * t) / 255;
  int g = ((a >> 5) & 63) + ((((b >> 5) & 63) - ((a >> 5) & 63)) * t) / 255;
  int bl = (a & 31) + (((b & 31) - (a & 31)) * t) / 255;
  return (r << 11) | (g << 5) | bl;
}

// abgerundetes Rechteck mit Farbverlauf von oben nach unten
void gradRound(int x, int y, int w, int h, int r, uint16_t top, uint16_t bottom) {
  for (int i = 0; i < h; i++) {
    int d = 0;
    if (i < r) d = r - i;
    else if (i >= h - r) d = r - (h - 1 - i);
    int inset = d > 0 ? r - (int)sqrt((float)(r * r - d * d)) : 0;
    tft.drawFastHLine(x + inset, y + i, w - 2 * inset, mixColor(top, bottom, i * 255 / (h - 1)));
  }
}

// Nachthimmel mit Sternen
void drawWallpaper(int y0, int y1) {
  for (int y = y0; y < y1; y++) {
    uint16_t col = y < 240 ? mixColor(0x0004, 0x200D, y * 255 / 240)
                           : mixColor(0x200D, 0x014B, (y - 240) * 255 / 240);
    tft.drawFastHLine(0, y, 320, col);
  }
  for (int i = 0; i < 55; i++) {
    int sx = (i * 137 + 29) % 320;
    int sy = (i * 89 + 41) % 480;
    if (sy >= y0 && sy < y1) tft.fillCircle(sx, sy, i % 9 == 0 ? 2 : 1, i % 3 == 0 ? 0xFFFF : 0x8C76);
  }
}

// ---------- Einheitlicher App-Look ----------
void appBackground() {
  for (int y = 0; y < 480; y++)
    tft.drawFastHLine(0, y, 320, mixColor(0x18CA, 0x0001, y * 255 / 479));
}

// Knopf mit Farbverlauf und Glanzkante
void fancyRect(int x, int y, int w, int h, int r, uint16_t col) {
  gradRound(x, y, w, h, r, mixColor(col, 0xFFFF, 55), mixColor(col, 0x0000, 75));
  tft.drawRoundRect(x, y, w, h, r, mixColor(col, 0xFFFF, 85));
}

// Start-Animation
void bootAnimation() {
  tft.fillScreen(TFT_BLACK);
  for (int r = 6; r <= 70; r += 4) {
    tft.drawCircle(160, 190, r, mixColor(0x781F, 0x07FF, r * 255 / 70));
    delay(18);
  }
  gradRound(112, 142, 96, 96, 28, 0x3D9F, 0x781F);
  tft.drawWideLine(142, 164, 142, 216, 10, TFT_WHITE);
  tft.drawWideLine(146, 192, 178, 166, 10, TFT_WHITE);
  tft.drawWideLine(150, 188, 180, 216, 10, TFT_WHITE);
  tft.setTextSize(3);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(88, 290);
  tft.print("Kipra OS");
  tft.drawRoundRect(60, 350, 200, 12, 6, UI_LINE);
  for (int w = 12; w <= 196; w += 8) {
    tft.fillRoundRect(62, 352, w, 8, 4, mixColor(0x07FF, 0xF81F, w * 255 / 196));
    delay(30);
  }
  delay(200);
}

void drawStatusBar(bool full) {
  if (full) {
    tft.fillRect(0, 0, 320, 31, UI_BAR);
    tft.fillRect(0, 31, 320, 2, UI_ACCENT);
    tft.setTextSize(2);
    tft.setTextColor(TFT_WHITE, UI_BAR);
    tft.setCursor(10, 8);
    tft.print("Kipra");
    tft.setTextColor(UI_ACCENT, UI_BAR);
    tft.print(" OS");
    tft.fillRoundRect(145, 26, 30, 3, 1, UI_MUTED);
  }
  // WLAN-Signalbalken
  bool on = WiFi.status() == WL_CONNECTED;
  int bars = 0;
  if (on) {
    int rssi = WiFi.RSSI();
    bars = rssi > -55 ? 4 : (rssi > -65 ? 3 : (rssi > -75 ? 2 : 1));
  }
  for (int i = 0; i < 4; i++)
    tft.fillRect(218 + i * 6, 19 - i * 4, 4, 5 + i * 4, i < bars ? TFT_GREEN : UI_LINE);

  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE, UI_BAR);
  tft.setCursor(250, 8);
  tft.print(getShortTime());
}

void drawStatusBar() {
  drawStatusBar(true);
}

void drawHomeButton() {
  tft.fillRoundRect(215, 428, 95, 40, 20, 0x0339);
  tft.drawRoundRect(215, 428, 95, 40, 20, UI_ACCENT);
  tft.fillTriangle(225, 448, 236, 437, 247, 448, TFT_WHITE);
  tft.fillRect(229, 448, 15, 11, TFT_WHITE);
  tft.fillRect(234, 452, 5, 7, 0x0339);
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE, 0x0339);
  tft.setCursor(254, 440);
  tft.print("Home");
}

// ================== Zusatz-Apps ==================
// Orte fuer die Wetter-App (Name, Breitengrad, Laengengrad)
const char* WETTER_ORT[2] = { "Mistelgau", "Bayreuth" };
const char* WETTER_LAT[2] = { "49.915", "49.945" };
const char* WETTER_LON[2] = { "11.476", "11.576" };
int wetterIdx = 0;

// ---------- Snake ----------
const int SN = 20;    // 20 x 20 Felder
const int SC = 14;    // Pixel pro Feld
const int SX = 20;
const int SY = 36;
uint8_t snX[SN * SN], snY[SN * SN];
int snLen, snDX, snDY, snNextDX, snNextDY, foodX, foodY;
bool snOver = false;
unsigned long snLast = 0;

void snakeCell(int cx, int cy, uint16_t col) {
  tft.fillRect(SX + cx * SC + 1, SY + cy * SC + 1, SC - 2, SC - 2, col);
}

void snakeFood() {
  bool used = true;
  while (used) {
    foodX = random(SN);
    foodY = random(SN);
    used = false;
    for (int i = 0; i < snLen; i++)
      if (snX[i] == foodX && snY[i] == foodY) used = true;
  }
  snakeCell(foodX, foodY, TFT_RED);
}

void snakeScore() {
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);
  tft.setCursor(15, 440);
  tft.printf("Punkte: %d", snLen - 3);
}

void drawArrowButton(int x, int y, const char* label) {
  tft.fillRoundRect(x, y, 90, 36, 8, TFT_NAVY);
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(2);
  tft.setCursor(x + 39, y + 11);
  tft.print(label);
}

void drawAppSnake() {
  currentScreen = APP_SNAKE;
  tft.fillScreen(TFT_BLACK);
  drawStatusBar();
  tft.drawRect(SX - 1, SY - 1, SN * SC + 2, SN * SC + 2, TFT_DARKGREY);
  drawArrowButton(115, 320, "^");
  drawArrowButton(20, 353, "<");
  drawArrowButton(210, 353, ">");
  drawArrowButton(115, 386, "v");
  drawHomeButton();

  snLen = 3;
  snDX = snNextDX = 1;
  snDY = snNextDY = 0;
  snOver = false;
  for (int i = 0; i < snLen; i++) {
    snX[i] = 5 - i;
    snY[i] = 10;
    snakeCell(snX[i], snY[i], TFT_GREEN);
  }
  snakeFood();
  snakeScore();
  snLast = millis();
}

void snakeTouch(int x, int y) {
  if (snOver && y >= SY && y < SY + SN * SC) { drawAppSnake(); return; }
  if (x >= 115 && x <= 205 && y >= 320 && y <= 356 && snDY == 0) { snNextDX = 0; snNextDY = -1; }
  else if (x >= 115 && x <= 205 && y >= 386 && y <= 422 && snDY == 0) { snNextDX = 0; snNextDY = 1; }
  else if (x >= 20 && x <= 110 && y >= 353 && y <= 389 && snDX == 0) { snNextDX = -1; snNextDY = 0; }
  else if (x >= 210 && x <= 300 && y >= 353 && y <= 389 && snDX == 0) { snNextDX = 1; snNextDY = 0; }
}

void snakeStep() {
  if (snOver || millis() - snLast < 220) return;
  snLast = millis();
  snDX = snNextDX;
  snDY = snNextDY;
  int nx = snX[0] + snDX;
  int ny = snY[0] + snDY;

  bool hit = nx < 0 || ny < 0 || nx >= SN || ny >= SN;
  for (int i = 0; i < snLen - 1; i++)
    if (snX[i] == nx && snY[i] == ny) hit = true;
  if (hit) {
    snOver = true;
    tft.setTextColor(TFT_YELLOW, TFT_BLACK);
    tft.setTextSize(2);
    tft.setCursor(52, 150);
    tft.print("Vorbei! Tippen =");
    tft.setCursor(100, 175);
    tft.print("neu starten");
    return;
  }

  bool eat = (nx == foodX && ny == foodY);
  if (eat && snLen < SN * SN - 1) {
    snX[snLen] = snX[snLen - 1];
    snY[snLen] = snY[snLen - 1];
    snLen++;
  } else {
    snakeCell(snX[snLen - 1], snY[snLen - 1], TFT_BLACK);
  }
  for (int i = snLen - 1; i > 0; i--) {
    snX[i] = snX[i - 1];
    snY[i] = snY[i - 1];
  }
  snX[0] = nx;
  snY[0] = ny;
  snakeCell(nx, ny, TFT_GREEN);
  if (eat) { snakeFood(); snakeScore(); }
}

// ---------- Tic-Tac-Toe (2 Spieler) ----------
char ttt[9];
char tttPlayer = 'X';
char tttWinner = 0;    // 'X', 'O', '-' = unentschieden, 0 = laeuft

void drawTTTBoard() {
  currentScreen = APP_TTT;
  tft.fillScreen(TFT_BLACK);
  drawStatusBar();
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(20, 50);
  if (tttWinner == '-') tft.print("Unentschieden!");
  else if (tttWinner) tft.printf("%c gewinnt!", tttWinner);
  else tft.printf("%c ist dran", tttPlayer);

  for (int i = 0; i < 9; i++) {
    int bx = 25 + (i % 3) * 92;
    int by = 90 + (i / 3) * 92;
    tft.fillRoundRect(bx, by, 86, 86, 10, UI_CARD);
    if (ttt[i]) {
      tft.setTextSize(6);
      tft.setTextColor(ttt[i] == 'X' ? TFT_CYAN : TFT_ORANGE);
      tft.setCursor(bx + 28, by + 22);
      tft.print(ttt[i]);
    }
  }

  tft.fillRoundRect(15, 428, 120, 40, 8, TFT_DARKGREEN);
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(2);
  tft.setCursor(51, 440);
  tft.print("NEU");
  drawHomeButton();
}

void resetTTT() {
  for (int i = 0; i < 9; i++) ttt[i] = 0;
  tttPlayer = 'X';
  tttWinner = 0;
  drawTTTBoard();
}

void tttTouch(int x, int y) {
  if (x <= 135 && y >= 428) { resetTTT(); return; }
  if (tttWinner) return;
  for (int i = 0; i < 9; i++) {
    int bx = 25 + (i % 3) * 92;
    int by = 90 + (i / 3) * 92;
    if (x >= bx && x <= bx + 86 && y >= by && y <= by + 86 && !ttt[i]) {
      ttt[i] = tttPlayer;
      const int w[8][3] = { {0,1,2}, {3,4,5}, {6,7,8}, {0,3,6}, {1,4,7}, {2,5,8}, {0,4,8}, {2,4,6} };
      for (int k = 0; k < 8; k++)
        if (ttt[w[k][0]] == tttPlayer && ttt[w[k][1]] == tttPlayer && ttt[w[k][2]] == tttPlayer) tttWinner = tttPlayer;
      bool full = true;
      for (int k = 0; k < 9; k++) if (!ttt[k]) full = false;
      if (!tttWinner && full) tttWinner = '-';
      tttPlayer = (tttPlayer == 'X') ? 'O' : 'X';
      drawTTTBoard();
      return;
    }
  }
}

// ---------- Wetter (open-meteo.com) ----------
float jsonValue(const String& json, const char* key, int from) {
  String k = String("\"") + key + "\":";
  int i = json.indexOf(k, from);
  if (i < 0) return -999;
  return json.substring(i + k.length(), i + k.length() + 8).toFloat();
}

const char* weatherText(int code) {
  if (code == 0) return "Klar";
  if (code <= 3) return "Bewoelkt";
  if (code <= 48) return "Nebel";
  if (code <= 67) return "Regen";
  if (code <= 77) return "Schnee";
  if (code <= 82) return "Regenschauer";
  if (code <= 86) return "Schneeschauer";
  return "Gewitter";
}

void drawAppWeather() {
  currentScreen = APP_WEATHER;
  tft.fillScreen(TFT_BLACK);
  drawStatusBar();
  drawHomeButton();
  fancyRect(15, 428, 120, 40, 8, TFT_DARKGREEN);
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(2);
  tft.setCursor(39, 440);
  tft.print("NEU LADEN");

  tft.setTextColor(TFT_CYAN);
  tft.setCursor(20, 55);
  tft.printf("Wetter in %s", WETTER_ORT[wetterIdx]);
  // Knopf zum Ort wechseln
  fancyRect(40, 355, 240, 50, 10, TFT_NAVY);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(76, 372);
  tft.print("Ort wechseln");
  tft.setTextColor(TFT_YELLOW);
  tft.setCursor(20, 100);
  if (WiFi.status() != WL_CONNECTED) {
    tft.print("Bitte erst WLAN");
    return;
  }
  tft.print("Lade...");

  HTTPClient http;
  String url = String("http://api.open-meteo.com/v1/forecast?latitude=") + WETTER_LAT[wetterIdx] +
               "&longitude=" + WETTER_LON[wetterIdx] +
               "&current=temperature_2m,relative_humidity_2m,wind_speed_10m,weather_code";
  http.setTimeout(5000);
  http.begin(url);
  int code = http.GET();
  String body = (code == 200) ? http.getString() : String("");
  http.end();

  tft.fillRect(20, 100, 280, 30, TFT_BLACK);
  tft.setCursor(20, 100);
  int start = body.indexOf("\"current\":{");
  if (start < 0) {
    tft.setTextColor(TFT_RED);
    tft.printf("Fehler: %d", code);
    return;
  }
  int wcode = (int)jsonValue(body, "weather_code", start);
  tft.print(weatherText(wcode));
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(6);
  tft.setCursor(40, 160);
  tft.printf("%.1f C", jsonValue(body, "temperature_2m", start));
  tft.setTextSize(2);
  tft.setCursor(20, 270);
  tft.printf("Feuchte: %.0f %%", jsonValue(body, "relative_humidity_2m", start));
  tft.setCursor(20, 305);
  tft.printf("Wind: %.0f km/h", jsonValue(body, "wind_speed_10m", start));
}

// ---------- Wuerfel ----------
void drawDie(int value) {
  tft.fillRoundRect(70, 110, 180, 180, 24, TFT_WHITE);
  const bool dots[6][9] = {
    {0,0,0, 0,1,0, 0,0,0},
    {1,0,0, 0,0,0, 0,0,1},
    {1,0,0, 0,1,0, 0,0,1},
    {1,0,1, 0,0,0, 1,0,1},
    {1,0,1, 0,1,0, 1,0,1},
    {1,0,1, 1,0,1, 1,0,1}
  };
  for (int i = 0; i < 9; i++)
    if (dots[value - 1][i]) tft.fillCircle(110 + (i % 3) * 50, 150 + (i / 3) * 50, 17, TFT_BLACK);
}

void rollDie() {
  for (int i = 0; i < 8; i++) {
    drawDie(random(1, 7));
    delay(70);
  }
}

void drawAppDice() {
  currentScreen = APP_DICE;
  appBackground();
  drawStatusBar();
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(2);
  tft.setCursor(64, 340);
  tft.print("Tippen = wuerfeln");
  drawHomeButton();
  drawDie(random(1, 7));
}

// ---------- Taschenlampe ----------
void drawAppLight() {
  currentScreen = APP_LIGHT;
  tft.fillScreen(TFT_WHITE);
  tft.setTextColor(TFT_DARKGREY);
  tft.setTextSize(2);
  tft.setCursor(70, 450);
  tft.print("Tippen = zurueck");
}

// ---------- Pong ----------
int pgX, pgY, pgDX, pgDY, pgPad, pgScore;
bool pgOver = false;
unsigned long pgLast = 0;

void pongScore() {
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);
  tft.setCursor(15, 440);
  tft.printf("Punkte: %d   ", pgScore);
}

void drawAppPong() {
  currentScreen = APP_PONG;
  tft.fillScreen(TFT_BLACK);
  drawStatusBar();
  drawHomeButton();
  pgX = 160; pgY = 100; pgDX = 4; pgDY = 5;
  pgPad = 120; pgScore = 0; pgOver = false;
  tft.fillRect(pgPad, 400, 80, 10, TFT_CYAN);
  pongScore();
}

void pongTouch(int x, int y) {
  if (pgOver) {
    if (y < 360) drawAppPong();
    return;
  }
  int np = constrain(x - 40, 0, 240);
  if (np != pgPad) {
    tft.fillRect(pgPad, 400, 80, 10, TFT_BLACK);
    pgPad = np;
    tft.fillRect(pgPad, 400, 80, 10, TFT_CYAN);
  }
}

void pongStep() {
  if (pgOver || millis() - pgLast < 25) return;
  pgLast = millis();
  tft.fillCircle(pgX, pgY, 6, TFT_BLACK);
  pgX += pgDX;
  pgY += pgDY;
  if (pgX <= 6 || pgX >= 313) pgDX = -pgDX;
  if (pgY <= 40) pgDY = abs(pgDY);
  if (pgDY > 0 && pgY >= 394 && pgY <= 404 && pgX >= pgPad - 6 && pgX <= pgPad + 86) {
    pgDY = -pgDY;
    pgScore++;
    pongScore();
  }
  if (pgY > 415) {
    pgOver = true;
    tft.setTextColor(TFT_YELLOW);
    tft.setTextSize(2);
    tft.setCursor(52, 200);
    tft.print("Vorbei! Tippen =");
    tft.setCursor(100, 225);
    tft.print("neu starten");
    return;
  }
  tft.fillCircle(pgX, pgY, 6, TFT_WHITE);
}

// ---------- Memory ----------
char memCard[16];
bool memOpen[16];
int memFirst, memMoves, memFound;

void drawMemCard(int i) {
  int bx = 14 + (i % 4) * 74;
  int by = 72 + (i / 4) * 80;
  tft.fillRoundRect(bx, by, 68, 72, 8, memOpen[i] ? TFT_WHITE : TFT_NAVY);
  if (memOpen[i]) {
    tft.setTextSize(4);
    tft.setTextColor(TFT_MAROON);
    tft.setCursor(bx + 23, by + 22);
    tft.print(memCard[i]);
  }
}

void memStatus() {
  tft.fillRect(0, 40, 320, 24, TFT_BLACK);
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(20, 44);
  if (memFound == 8) tft.printf("Geschafft! %d Zuege", memMoves);
  else tft.printf("Zuege: %d", memMoves);
}

void drawAppMemory() {
  currentScreen = APP_MEMORY;
  tft.fillScreen(TFT_BLACK);
  drawStatusBar();
  for (int i = 0; i < 16; i++) { memCard[i] = 'A' + i / 2; memOpen[i] = false; }
  for (int i = 15; i > 0; i--) {
    int j = random(i + 1);
    char t = memCard[i]; memCard[i] = memCard[j]; memCard[j] = t;
  }
  memFirst = -1; memMoves = 0; memFound = 0;
  for (int i = 0; i < 16; i++) drawMemCard(i);
  memStatus();
  fancyRect(15, 428, 120, 40, 8, TFT_DARKGREEN);
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(2);
  tft.setCursor(51, 440);
  tft.print("NEU");
  drawHomeButton();
}

void memoryTouch(int x, int y) {
  if (x <= 135 && y >= 428) { drawAppMemory(); return; }
  for (int i = 0; i < 16; i++) {
    int bx = 14 + (i % 4) * 74;
    int by = 72 + (i / 4) * 80;
    if (x < bx || x > bx + 68 || y < by || y > by + 72 || memOpen[i]) continue;
    memOpen[i] = true;
    drawMemCard(i);
    if (memFirst < 0) { memFirst = i; return; }
    memMoves++;
    if (memCard[i] == memCard[memFirst]) {
      memFound++;
    } else {
      delay(800);
      memOpen[i] = false;
      memOpen[memFirst] = false;
      drawMemCard(i);
      drawMemCard(memFirst);
    }
    memFirst = -1;
    memStatus();
    return;
  }
}

// ---------- Reaktionstest ----------
int rcState = 0;   // 0 = Start, 1 = warten, 2 = JETZT, 3 = Ergebnis
unsigned long rcTime = 0;
unsigned long rcBest = 0;

void drawReactField(uint16_t col, const String& text) {
  tft.fillRoundRect(15, 45, 290, 370, 16, col);
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(3);
  tft.setCursor((320 - (int)text.length() * 18) / 2, 200);
  tft.print(text);
  if (rcBest > 0) {
    tft.setTextSize(2);
    tft.setCursor(70, 370);
    tft.printf("Rekord: %lu ms", rcBest);
  }
}

void drawAppReact() {
  currentScreen = APP_REACT;
  tft.fillScreen(TFT_BLACK);
  drawStatusBar();
  drawHomeButton();
  rcState = 0;
  drawReactField(TFT_NAVY, "Tippen: Start");
}

void reactTouch() {
  if (rcState == 0 || rcState == 3) {
    rcState = 1;
    rcTime = millis() + random(1500, 4500);
    drawReactField(TFT_MAROON, "Warte...");
  } else if (rcState == 1) {
    rcState = 3;
    drawReactField(TFT_NAVY, "Zu frueh!");
  } else {
    unsigned long ms = millis() - rcTime;
    if (rcBest == 0 || ms < rcBest) rcBest = ms;
    rcState = 3;
    drawReactField(TFT_NAVY, String((int)ms) + " ms");
  }
}

void reactStep() {
  if (rcState == 1 && millis() >= rcTime) {
    drawReactField(TFT_DARKGREEN, "JETZT!");
    rcState = 2;
    rcTime = millis();
  }
}

// ---------- Kalender ----------
int calMonth = 0;   // 0..11
int calYear = 0;

void drawCalendar() {
  currentScreen = APP_CALENDAR;
  appBackground();
  drawStatusBar();
  drawHomeButton();

  struct tm now;
  if (!hasValidTime(&now)) {
    tft.setTextColor(TFT_YELLOW);
    tft.setTextSize(2);
    tft.setCursor(70, 180);
    tft.print("Bitte erst WLAN");
    return;
  }

  const char* monate[12] = { "Januar", "Februar", "Maerz", "April", "Mai", "Juni",
    "Juli", "August", "September", "Oktober", "November", "Dezember" };
  tft.setTextColor(TFT_ORANGE);
  tft.setTextSize(2);
  tft.setCursor(70, 52);
  tft.printf("%s %d", monate[calMonth], calYear);
  fancyRect(10, 42, 44, 36, 8, TFT_NAVY);
  fancyRect(266, 42, 44, 36, 8, TFT_NAVY);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(26, 52);
  tft.print("<");
  tft.setCursor(282, 52);
  tft.print(">");

  const char* tage[7] = { "Mo", "Di", "Mi", "Do", "Fr", "Sa", "So" };
  tft.setTextColor(TFT_CYAN);
  for (int i = 0; i < 7; i++) {
    tft.setCursor(14 + i * 44, 100);
    tft.print(tage[i]);
  }

  struct tm first = {};
  first.tm_year = calYear - 1900;
  first.tm_mon = calMonth;
  first.tm_mday = 1;
  first.tm_hour = 12;
  mktime(&first);
  int offset = (first.tm_wday + 6) % 7;   // Montag = 0

  int days = 31;
  if (calMonth == 3 || calMonth == 5 || calMonth == 8 || calMonth == 10) days = 30;
  if (calMonth == 1) days = ((calYear % 4 == 0 && calYear % 100 != 0) || calYear % 400 == 0) ? 29 : 28;

  for (int d = 1; d <= days; d++) {
    int pos = offset + d - 1;
    int cx = 14 + (pos % 7) * 44;
    int cy = 135 + (pos / 7) * 46;
    bool today = d == now.tm_mday && calMonth == now.tm_mon && calYear == now.tm_year + 1900;
    if (today) fancyRect(cx - 6, cy - 10, 36, 36, 8, TFT_MAROON);
    tft.setTextColor(TFT_WHITE);
    tft.setCursor(cx, cy);
    tft.printf("%2d", d);
  }
}

void drawAppCalendar() {
  struct tm now;
  if (hasValidTime(&now)) {
    calMonth = now.tm_mon;
    calYear = now.tm_year + 1900;
  }
  drawCalendar();
}

void calendarTouch(int x, int y) {
  if (y < 42 || y > 90 || calYear == 0) return;
  if (x <= 70) {
    if (--calMonth < 0) { calMonth = 11; calYear--; }
    drawCalendar();
  } else if (x >= 250) {
    if (++calMonth > 11) { calMonth = 0; calYear++; }
    drawCalendar();
  }
}

// ---------- Zaehler ----------
int counter = 0;

void drawCounterValue() {
  fancyRect(15, 60, 290, 150, 16, UI_CARD);
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(8);
  String v = String(counter);
  tft.setCursor((320 - (int)v.length() * 48) / 2, 105);
  tft.print(v);
}

void drawAppCounter() {
  currentScreen = APP_COUNTER;
  appBackground();
  drawStatusBar();
  drawHomeButton();
  drawCounterValue();
  fancyRect(15, 230, 140, 100, 14, TFT_MAROON);
  fancyRect(165, 230, 140, 100, 14, TFT_DARKGREEN);
  fancyRect(90, 350, 140, 50, 10, TFT_DARKGREY);
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(5);
  tft.setCursor(70, 262);
  tft.print("-");
  tft.setCursor(222, 262);
  tft.print("+");
  tft.setTextSize(2);
  tft.setCursor(130, 367);
  tft.print("RESET");
}

void counterTouch(int x, int y) {
  if (y >= 230 && y <= 330) counter += (x < 160) ? -1 : 1;
  else if (y >= 350 && y <= 400 && x >= 90 && x <= 230) counter = 0;
  else return;
  drawCounterValue();
}

// ---------- System-Info ----------
void updateInfo() {
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  bool on = WiFi.status() == WL_CONNECTED;
  tft.setCursor(20, 90);
  tft.printf("WLAN: %s   ", on ? "verbunden" : "getrennt");
  tft.setCursor(20, 130);
  tft.print("IP: " + (on ? WiFi.localIP().toString() : String("-")) + "      ");
  tft.setCursor(20, 170);
  tft.printf("Signal: %d dBm   ", on ? (int)WiFi.RSSI() : 0);
  tft.setCursor(20, 210);
  tft.printf("Freier RAM: %u KB  ", (unsigned)(ESP.getFreeHeap() / 1024));
  unsigned long sec = millis() / 1000;
  tft.setCursor(20, 250);
  tft.printf("Laufzeit: %lu:%02lu:%02lu  ", sec / 3600, (sec / 60) % 60, sec % 60);
  tft.setCursor(20, 290);
  tft.printf("Lichtsensor: %d    ", analogRead(LDR_PIN));
}

void drawAppInfo() {
  currentScreen = APP_INFO;
  tft.fillScreen(TFT_BLACK);
  drawStatusBar();
  drawHomeButton();
  tft.setTextColor(TFT_CYAN);
  tft.setTextSize(2);
  tft.setCursor(20, 50);
  tft.print("System-Info");
  updateInfo();
  tft.setTextColor(UI_ACCENT, TFT_BLACK);
  tft.setCursor(20, 330);
  tft.printf("Version: %d", KIPRA_VERSION);
  tft.fillRoundRect(20, 360, 280, 50, 12, TFT_DARKGREEN);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(82, 377);
  tft.print("Update suchen");
}

// ================== Startbildschirm mit Icons ==================
// Kachelfarbe je App (dunkel, damit die Icons gut sichtbar sind)
uint16_t appColors[24] = {
  0x296D, 0x0BEB, 0xC147, 0x8AC0, 0x4AAD,
  0x0BF1, 0xDBA3, 0x1305, 0x41D9, 0x1B7A,
  0xC8E9, 0x5953, 0x19D1, 0xB151, 0x2125,
  0x0BB2, 0x42AD, 0x4A3C, 0x231D, 0x10A3,
  0xB3A0, 0x2104, 0x2104, 0x2104
};

const char* appNames[24] = {
  "Paint", "WLAN", "Timer", "Uhr", "Setup", "Rechner",
  "Notizen", "Snake", "TicTacToe", "Wetter", "Wuerfel", "Licht",
  "Pong", "Memory", "Reaktion", "Kalender", "Zaehler", "Info", "Store", "RGB LED",
  "Baukasten", userApps[0].name, userApps[1].name, userApps[2].name
};

// Zeichnet das Icon einer App, Mittelpunkt (x, y), ca. 56 x 56 Pixel
void drawIcon(int id, int x, int y, uint16_t bg) {
  switch (id) {
    case 0:  // Paint: Pinsel und Farbtupfer
      tft.drawWideLine(x - 6, y + 6, x + 20, y - 22, 7, TFT_ORANGE);
      tft.fillCircle(x - 12, y + 12, 9, TFT_MAGENTA);
      tft.fillCircle(x + 6, y + 20, 5, TFT_CYAN);
      tft.fillCircle(x + 20, y + 14, 4, TFT_YELLOW);
      break;
    case 1:  // WLAN: Signalbalken
      for (int i = 0; i < 4; i++) tft.fillRoundRect(x - 26 + i * 14, y + 12 - i * 11, 10, 12 + i * 11, 2, TFT_GREEN);
      break;
    case 2:  // Timer: Sanduhr
      tft.fillTriangle(x - 18, y - 22, x + 18, y - 22, x, y, TFT_YELLOW);
      tft.fillTriangle(x - 18, y + 22, x + 18, y + 22, x, y, TFT_YELLOW);
      tft.fillRect(x - 22, y - 27, 44, 6, TFT_WHITE);
      tft.fillRect(x - 22, y + 22, 44, 6, TFT_WHITE);
      break;
    case 3:  // Uhr
      tft.fillCircle(x, y, 26, TFT_WHITE);
      tft.drawCircle(x, y, 27, TFT_ORANGE);
      tft.drawWideLine(x, y, x, y - 18, 4, TFT_BLACK);
      tft.drawWideLine(x, y, x + 13, y + 5, 4, TFT_BLACK);
      break;
    case 4:  // Setup: Zahnrad
      for (int i = 0; i < 8; i++)
        tft.fillCircle(x + (int)(22 * cos(i * 0.785398)), y + (int)(22 * sin(i * 0.785398)), 6, TFT_LIGHTGREY);
      tft.fillCircle(x, y, 21, TFT_LIGHTGREY);
      tft.fillCircle(x, y, 8, bg);
      break;
    case 5:  // Rechner
      tft.fillRoundRect(x - 21, y - 28, 42, 56, 6, TFT_LIGHTGREY);
      tft.fillRect(x - 16, y - 22, 32, 13, TFT_DARKGREEN);
      for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) tft.fillRect(x - 15 + c * 12, y - 3 + r * 10, 7, 6, TFT_NAVY);
      break;
    case 6:  // Notizen: Blatt
      tft.fillRoundRect(x - 21, y - 27, 42, 54, 4, TFT_WHITE);
      for (int i = 0; i < 4; i++) tft.drawWideLine(x - 13, y - 15 + i * 10, x + 13, y - 15 + i * 10, 3, TFT_NAVY);
      break;
    case 7:  // Snake
      for (int i = 0; i < 4; i++) tft.fillRect(x - 26 + i * 12, y + 8, 11, 11, TFT_GREEN);
      tft.fillRect(x + 10, y - 4, 11, 11, TFT_GREEN);
      tft.fillRect(x + 10, y - 16, 11, 11, TFT_GREEN);
      tft.fillCircle(x - 14, y - 12, 6, TFT_RED);
      break;
    case 8:  // TicTacToe
      for (int i = -1; i <= 1; i += 2) {
        tft.drawWideLine(x + i * 9, y - 26, x + i * 9, y + 26, 3, TFT_WHITE);
        tft.drawWideLine(x - 26, y + i * 9, x + 26, y + i * 9, 3, TFT_WHITE);
      }
      tft.drawWideLine(x - 23, y - 23, x - 13, y - 13, 3, TFT_CYAN);
      tft.drawWideLine(x - 13, y - 23, x - 23, y - 13, 3, TFT_CYAN);
      tft.drawCircle(x, y, 6, TFT_ORANGE);
      break;
    case 9:  // Wetter: Sonne und Wolke
      tft.fillCircle(x + 10, y - 10, 15, TFT_YELLOW);
      tft.fillCircle(x - 14, y + 10, 11, TFT_WHITE);
      tft.fillCircle(x, y + 4, 15, TFT_WHITE);
      tft.fillCircle(x + 14, y + 11, 10, TFT_WHITE);
      tft.fillRect(x - 14, y + 11, 29, 11, TFT_WHITE);
      break;
    case 10:  // Wuerfel
      tft.fillRoundRect(x - 24, y - 24, 48, 48, 8, TFT_WHITE);
      for (int i = -1; i <= 1; i++) tft.fillCircle(x + i * 13, y + i * 13, 5, TFT_BLACK);
      break;
    case 11:  // Licht: Gluehbirne
      tft.fillCircle(x, y - 8, 18, TFT_YELLOW);
      tft.fillRect(x - 9, y + 6, 18, 10, TFT_YELLOW);
      tft.fillRect(x - 9, y + 17, 18, 4, TFT_LIGHTGREY);
      tft.fillRect(x - 7, y + 23, 14, 4, TFT_LIGHTGREY);
      break;
    case 12:  // Pong
      tft.fillRect(x - 26, y - 20, 8, 30, TFT_WHITE);
      tft.fillRect(x + 18, y - 8, 8, 30, TFT_WHITE);
      tft.fillCircle(x, y, 7, TFT_CYAN);
      break;
    case 13:  // Memory: zwei Karten
      tft.fillRoundRect(x - 26, y - 22, 30, 42, 5, TFT_CYAN);
      tft.fillRoundRect(x - 4, y - 16, 30, 42, 5, TFT_WHITE);
      tft.fillCircle(x + 11, y + 5, 8, TFT_RED);
      break;
    case 14:  // Reaktion: Blitz
      tft.fillTriangle(x + 8, y - 28, x - 18, y + 4, x + 3, y + 4, TFT_YELLOW);
      tft.fillTriangle(x - 8, y + 28, x + 18, y - 4, x - 3, y - 4, TFT_YELLOW);
      break;
    case 15:  // Kalender
      tft.fillRoundRect(x - 26, y - 22, 52, 48, 5, TFT_WHITE);
      tft.fillRect(x - 26, y - 22, 52, 13, TFT_RED);
      for (int r = 0; r < 2; r++)
        for (int c = 0; c < 4; c++) tft.fillRect(x - 19 + c * 11, y - 1 + r * 12, 6, 6, TFT_DARKGREY);
      break;
    case 16:  // Zaehler: Plus und Minus
      tft.fillRect(x - 24, y - 12, 22, 6, TFT_GREEN);
      tft.fillRect(x - 16, y - 20, 6, 22, TFT_GREEN);
      tft.fillRect(x + 4, y + 10, 22, 6, TFT_RED);
      tft.drawWideLine(x - 16, y + 24, x + 16, y - 24, 3, TFT_WHITE);
      break;
    case 17:  // Info
      tft.fillCircle(x, y, 26, TFT_SKYBLUE);
      tft.fillCircle(x, y - 13, 5, TFT_WHITE);
      tft.fillRect(x - 4, y - 4, 9, 22, TFT_WHITE);
      break;
    case 19:  // RGB LED: drei Farbkreise
      tft.fillCircle(x, y - 13, 14, TFT_RED);
      tft.fillCircle(x - 14, y + 11, 14, TFT_GREEN);
      tft.fillCircle(x + 14, y + 11, 14, 0x34DF);
      break;
    case 20:  // Baukasten: Bausteine und Plus
      tft.fillRoundRect(x - 26, y + 3, 24, 22, 4, TFT_YELLOW);
      tft.fillRoundRect(x + 2, y + 3, 24, 22, 4, TFT_CYAN);
      tft.fillRoundRect(x - 12, y - 22, 24, 22, 4, TFT_WHITE);
      tft.fillRect(x - 2, y - 18, 4, 14, TFT_RED);
      tft.fillRect(x - 7, y - 13, 14, 4, TFT_RED);
      break;
    case 21:
    case 22:
    case 23:  // eigene App: Anfangsbuchstabe
      tft.setTextSize(6);
      tft.setTextColor(TFT_WHITE);
      tft.setCursor(x - 15, y - 21);
      tft.print(userApps[id - 21].name[0]);
      break;
    case 18:  // Store: Einkaufstasche mit Pfeil nach unten
      tft.drawRoundRect(x - 11, y - 28, 22, 24, 9, TFT_WHITE);
      tft.drawRoundRect(x - 10, y - 27, 20, 22, 8, TFT_WHITE);
      tft.fillRoundRect(x - 23, y - 15, 46, 42, 7, TFT_WHITE);
      tft.fillRect(x - 4, y - 7, 8, 14, appColors[18]);
      tft.fillTriangle(x - 12, y + 6, x + 12, y + 6, x, y + 19, appColors[18]);
      break;
  }
}

// ================== Store ==================
const int GAME_COUNT = 7;
const int gameIds[GAME_COUNT] = { 20, 7, 8, 12, 13, 14, 10 };  // Baukasten, Snake, TicTacToe, Pong, Memory, Reaktion, Wuerfel
uint8_t installed = 0;   // ein Bit pro Spiel

// feste Apps auf dem Startbildschirm, Spiele kommen nach dem Download dazu
const int BASE_COUNT = 11;   // WLAN und Setup liegen im Menue von oben
const int baseApps[BASE_COUNT] = { 18, 0, 9, 19, 6, 2, 5, 15, 16, 11, 17 };
int homeApps[BASE_COUNT + GAME_COUNT + 3];
int homeCount = 0;
int pageCount = 1;

void buildHomeList() {
  homeCount = 0;
  for (int i = 0; i < BASE_COUNT; i++) homeApps[homeCount++] = baseApps[i];
  for (int i = 0; i < GAME_COUNT; i++)
    if (installed & (1 << i)) homeApps[homeCount++] = gameIds[i];
  for (int i = 0; i < 3; i++)   // eigene Apps, die aus dem Store geladen wurden
    if (userApps[i].used == 0xA8 && userApps[i].pub == 2) homeApps[homeCount++] = 21 + i;
  pageCount = (homeCount + 5) / 6;
  if (homePage >= pageCount) homePage = 0;
}

void loadStore() {
  uint8_t mark = EEPROM.read(ADDR_STORE);
  installed = 0;
  if (mark == 0xA6) installed = EEPROM.read(ADDR_STORE + 1);
  else if (mark == 0xA5) installed = EEPROM.read(ADDR_STORE + 1) << 1;  // alte Liste ohne Baukasten
}

void saveStore() {
  EEPROM.write(ADDR_STORE, 0xA6);
  EEPROM.write(ADDR_STORE + 1, installed);
  EEPROM.commit();
}

const int STORE_VISIBLE = 5;
const int STORE_ROW = 70;

// Eintraege: 0..6 Spiele, 7..9 eigene veroeffentlichte Apps
int storeItems(int* list) {
  int n = 0;
  for (int i = 0; i < GAME_COUNT; i++) list[n++] = i;
  for (int i = 0; i < 3; i++)
    if (userApps[i].used == 0xA8 && userApps[i].pub > 0) list[n++] = GAME_COUNT + i;
  return n;
}

bool storeHas(int item) {
  if (item < GAME_COUNT) return installed & (1 << item);
  return userApps[item - GAME_COUNT].pub == 2;
}

void drawStoreRow(int row, int item) {
  int y = 68 + row * STORE_ROW;
  int id = item < GAME_COUNT ? gameIds[item] : 21 + item - GAME_COUNT;
  bool has = storeHas(item);
  tft.fillRoundRect(8, y, 292, 64, 14, UI_CARD);
  fancyRect(16, y + 8, 48, 48, 12, appColors[id]);
  tft.setTextSize(3);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(31, y + 21);
  tft.print(appNames[id][0]);
  tft.setTextSize(2);
  tft.setCursor(74, y + 14);
  tft.print(appNames[id]);
  tft.setTextColor(UI_MUTED);
  tft.setCursor(74, y + 38);
  tft.print(item < GAME_COUNT ? "Spiel" : "Eigene");
  uint16_t col = has ? TFT_MAROON : TFT_DARKGREEN;
  fancyRect(200, y + 14, 92, 36, 18, col);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(has ? 204 : 216, y + 24);
  tft.print(has ? "Loesch." : "Laden");
}

void drawStoreList() {
  int list[GAME_COUNT + 3];
  int n = storeItems(list);
  storeScroll = max(0, min(storeScroll, n - STORE_VISIBLE));
  tft.fillRect(0, 68, 320, 354, UI_BG);
  for (int r = 0; r < STORE_VISIBLE && storeScroll + r < n; r++) drawStoreRow(r, list[storeScroll + r]);
  // Scrollbalken rechts
  tft.fillRoundRect(308, 68, 6, 344, 3, UI_LINE);
  int h = 344 * STORE_VISIBLE / n;
  tft.fillRoundRect(308, 68 + 344 * storeScroll / n, 6, min(h, 344), 3, UI_ACCENT);
}

void drawStoreArrows() {
  fancyRect(15, 428, 70, 40, 20, UI_CARD);
  tft.fillTriangle(40, 455, 60, 455, 50, 440, TFT_WHITE);
  fancyRect(95, 428, 70, 40, 20, UI_CARD);
  tft.fillTriangle(120, 441, 140, 441, 130, 456, TFT_WHITE);
}

void drawAppStore() {
  currentScreen = APP_STORE;
  tft.fillScreen(UI_BG);
  drawStatusBar();
  tft.setTextSize(2);
  tft.setTextColor(UI_ACCENT);
  tft.setCursor(15, 44);
  tft.print("Store");
  drawStoreList();
  drawStoreArrows();
  drawHomeButton();
}

// kurzes Antippen: Pfeile oder Laden/Loeschen
void storeTap(int x, int y) {
  if (y >= 424) {
    if (x <= 90) storeScroll--;
    else if (x <= 170) storeScroll++;
    else return;
    drawStoreList();
    return;
  }
  if (x < 195 || y < 68) return;
  int list[GAME_COUNT + 3];
  int n = storeItems(list);
  int row = (y - 68) / STORE_ROW;
  if (row >= STORE_VISIBLE || storeScroll + row >= n) return;
  int item = list[storeScroll + row];
  if (!storeHas(item)) {
    int ry = 68 + row * STORE_ROW;
    for (int p = 12; p <= 110; p += 14) {
      tft.fillRoundRect(74, ry + 56, p, 5, 2, UI_ACCENT);
      delay(70);
    }
  }
  if (item < GAME_COUNT) {
    installed ^= (1 << item);
    saveStore();
  } else {
    UserApp& a = userApps[item - GAME_COUNT];
    a.pub = (a.pub == 2) ? 1 : 2;
    saveUserApp(item - GAME_COUNT);
  }
  buildHomeList();
  drawStoreRow(row, item);
}

// Wischen scrollt, kurzes Antippen waehlt aus
void storeInput(bool touched, int x, int y) {
  static bool active = false, moved = false;
  static int startX, startY, lastY, anchorY;
  if (touched) {
    if (!active) {
      active = true;
      moved = false;
      startX = x;
      startY = lastY = anchorY = y;
      return;
    }
    lastY = y;
    if (abs(y - startY) > 18) moved = true;
    if (moved && abs(y - anchorY) >= 40) {
      int before = storeScroll;
      int list[GAME_COUNT + 3];
      int n = storeItems(list);
      storeScroll = max(0, min(storeScroll + (y < anchorY ? 1 : -1), n - STORE_VISIBLE));
      anchorY = y;
      if (storeScroll != before) drawStoreList();
    }
  } else if (active) {
    active = false;
    if (!moved) storeTap(startX, startY);
  }
}

// ================== Menue von oben ==================
void drawBrightness() {
  tft.fillRoundRect(15, 240, 290, 80, 18, UI_CARD);
  tft.setTextSize(3);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(41, 268);
  tft.print("-");
  tft.setCursor(263, 268);
  tft.print("+");
  tft.setTextSize(2);
  tft.setCursor(100, 255);
  tft.print(autoBright ? "Auto (AN)" : "Helligkeit");
  tft.fillRoundRect(90, 290, 140, 10, 5, UI_LINE);
  tft.fillRoundRect(90, 290, 140 * brightness / 255, 10, 5, TFT_YELLOW);
}

void drawPanelTile(int x, int y, uint16_t col, const char* title, const String& info) {
  tft.fillRoundRect(x, y, 140, 82, 18, col);
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(x + (140 - (int)strlen(title) * 12) / 2, y + 22);
  tft.print(title);
  tft.setTextColor(TFT_LIGHTGREY);
  tft.setCursor(x + (140 - (int)info.length() * 12) / 2, y + 50);
  tft.print(info);
}

void drawPanel() {
  currentScreen = APP_PANEL;
  // Menue faehrt von oben ein
  for (int y = 33; y < 480; y += 40) {
    tft.fillRect(0, y, 320, min(40, 480 - y), UI_BG);
    tft.fillRect(0, min(y + 40, 477), 320, 3, UI_ACCENT);
    delay(8);
  }
  tft.fillRect(0, 477, 320, 3, UI_BG);
  drawStatusBar();

  bool on = WiFi.status() == WL_CONNECTED;
  drawPanelTile(15, 50, on ? 0x0339 : UI_CARD, "WLAN", on ? WiFi.SSID().substring(0, 10) : String("Getrennt"));
  drawPanelTile(165, 50, UI_CARD, "Setup", String("PIN usw."));
  bool led = ledRainbow || ledColor != 0;
  drawPanelTile(15, 145, led ? TFT_DARKGREEN : UI_CARD, "LED", String(led ? "An" : "Aus"));
  drawPanelTile(165, 145, TFT_MAROON, "Sperren", String("Display"));
  drawBrightness();

  // Griff zum Schliessen
  tft.fillRoundRect(70, 400, 180, 44, 22, UI_CARD);
  tft.fillTriangle(146, 426, 160, 414, 174, 426, TFT_WHITE);
}

void panelTouch(int x, int y) {
  if (y >= 50 && y <= 132) {
    if (x < 160) drawAppWiFi();
    else drawAppSettings();
  } else if (y >= 145 && y <= 227) {
    if (x < 160) {
      bool led = ledRainbow || ledColor != 0;
      ledRainbow = false;
      ledColor = led ? 0 : 7;
      setLed(ledColor);
      drawPanelTile(15, 145, led ? UI_CARD : TFT_DARKGREEN, "LED", String(led ? "Aus" : "An"));
    } else {
      drawLockScreen();
    }
  } else if (y >= 240 && y <= 320) {
    if (x <= 90) { autoBright = false; brightness = max(35, brightness - 44); }
    else if (x >= 230) { autoBright = false; brightness = min(255, brightness + 44); }
    else autoBright = !autoBright;   // Mitte antippen
    analogWrite(TFT_BL, brightness);
    drawBrightness();
  } else if (y >= 385) {
    drawHome();
  }
}

// ================== RGB-LED ==================
// Farbwert: Bit 0 = Rot, Bit 1 = Gruen, Bit 2 = Blau
const char* ledNames[8] = { "Aus", "Rot", "Gruen", "Gelb", "Blau", "Pink", "Tuerkis", "Weiss" };
const uint16_t ledColors[8] = { 0x2104, TFT_RED, 0x05E0, 0xC5E0, 0x001F, 0xF81F, 0x0618, 0xFFFF };
unsigned long ledLast = 0;

void setLed(int c) {
  digitalWrite(LED_R, (c & 1) ? LOW : HIGH);
  digitalWrite(LED_G, (c & 2) ? LOW : HIGH);
  digitalWrite(LED_B, (c & 4) ? LOW : HIGH);
}

void ledStep() {
  if (!ledRainbow || millis() - ledLast < 400) return;
  ledLast = millis();
  ledColor = ledColor % 7 + 1;
  setLed(ledColor);
}

void drawAppLed() {
  currentScreen = APP_LED;
  tft.fillScreen(UI_BG);
  drawStatusBar();
  tft.setTextSize(2);
  for (int i = 0; i < 8; i++) {
    int bx = 20 + (i % 2) * 150;
    int by = 48 + (i / 2) * 76;
    fancyRect(bx, by, 130, 64, 14, ledColors[i]);
    if (!ledRainbow && i == ledColor) {
      tft.drawRoundRect(bx - 2, by - 2, 134, 68, 16, TFT_ORANGE);
      tft.drawRoundRect(bx - 3, by - 3, 136, 70, 17, TFT_ORANGE);
    }
    tft.setTextColor((i == 2 || i == 3 || i == 6 || i == 7) ? TFT_BLACK : TFT_WHITE);
    tft.setCursor(bx + (130 - (int)strlen(ledNames[i]) * 12) / 2, by + 24);
    tft.print(ledNames[i]);
  }
  fancyRect(20, 356, 280, 58, 14, ledRainbow ? TFT_DARKGREEN : UI_CARD);
  tft.drawRoundRect(20, 356, 280, 58, 14, UI_ACCENT);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(70, 377);
  tft.print(ledRainbow ? "Regenbogen AN" : "Regenbogen");
  drawHomeButton();
}

void ledTouch(int x, int y) {
  if (y >= 356 && y <= 414 && x >= 20 && x <= 300) {
    ledRainbow = !ledRainbow;
    if (!ledRainbow) { ledColor = 0; setLed(0); }
    drawAppLed();
    return;
  }
  for (int i = 0; i < 8; i++) {
    int bx = 20 + (i % 2) * 150;
    int by = 48 + (i / 2) * 76;
    if (x >= bx && x <= bx + 130 && y >= by && y <= by + 64) {
      ledRainbow = false;
      ledColor = i;
      setLed(i);
      drawAppLed();
      return;
    }
  }
}

// ================== Baukasten (App-Designer) ==================
const char* typeNames[4] = { "Text", "Knopf", "Zahl", "Kasten" };
const char* actionNames[12] = { "Nichts", "LED Rot", "LED Gruen", "LED Blau", "LED Aus",
                                "Zahl +1", "Zahl -1", "Zufall", "Zahl = 0", "Hintergrund",
                                "Ein/Aus", "App oeffnen" };
const uint16_t userColors[8] = { 0xB000, 0x0460, 0x0233, 0x780F, 0xB3A0, 0x0451, 0x39E7, 0x0000 };

void saveUserApp(int i) {
  EEPROM.put(ADDR_USERAPPS + i * 200, userApps[i]);
  EEPROM.commit();
  appColors[21 + i] = userColors[i];
}

void loadUserApps() {
  for (int i = 0; i < 3; i++) {
    EEPROM.get(ADDR_USERAPPS + i * 200, userApps[i]);
    if (userApps[i].used != 0xA8 || userApps[i].count > MAX_ELEM) memset(&userApps[i], 0, sizeof(UserApp));
    userApps[i].name[9] = 0;
    for (int k = 0; k < MAX_ELEM; k++) userApps[i].el[k].label[10] = 0;
    appColors[21 + i] = userColors[i];
  }
}

void uiButton(int x, int y, int w, int h, uint16_t col, const String& label) {
  fancyRect(x, y, w, h, 9, col);
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(x + (w - (int)label.length() * 12) / 2, y + (h - 16) / 2);
  tft.print(label);
}

int elemW(const Element& e) {
  if (e.type == 0) return max(24, (int)strlen(e.label) * 12);
  if (e.type == 2) return 90;
  return e.type == 1 ? 132 : 100;
}

int elemH(const Element& e) {
  if (e.type == 0) return 20;
  if (e.type == 3) return 60;
  return 44;
}

void clampElem(Element& e) {
  e.x = max(0, min((int)e.x, 320 - elemW(e)));
  e.y = max(34, min((int)e.y, 422 - elemH(e)));
}

void drawElement(const Element& e, int value) {
  int w = elemW(e), h = elemH(e);
  uint16_t col = userColors[e.color % 8];
  if (e.type == 0) {
    tft.setTextSize(2);
    tft.setTextColor(e.color % 8 == 7 ? TFT_WHITE : mixColor(col, 0xFFFF, 120));
    tft.setCursor(e.x, e.y + 2);
    tft.print(e.label);
  } else if (e.type == 1) {
    uiButton(e.x, e.y, w, h, col, String(e.label));
  } else if (e.type == 2) {
    fancyRect(e.x, e.y, w, h, 9, col);
    String v = String(value);
    tft.setTextSize(3);
    tft.setTextColor(TFT_WHITE);
    tft.setCursor(e.x + (w - (int)v.length() * 18) / 2, e.y + 11);
    tft.print(v);
  } else {
    fancyRect(e.x, e.y, w, h, 12, col);
  }
}

void drawCanvas(UserApp& a, int bg) {
  tft.fillRect(0, 33, 320, 447, mixColor(userColors[bg % 8], 0x0000, 170));
  for (int k = 0; k < a.count; k++)
    if (!(runHidden & (1 << k))) drawElement(a.el[k], runValues[k]);
}

void drawBuilder() {
  currentScreen = APP_BUILDER;
  appBackground();
  drawStatusBar();
  tft.setTextSize(2);
  tft.setTextColor(UI_ACCENT);
  tft.setCursor(15, 46);
  tft.print("Baukasten - Meine Apps");
  for (int i = 0; i < 3; i++) {
    int y = 80 + i * 80;
    if (userApps[i].used == 0xA8) {
      uiButton(15, y, 160, 64, userColors[i], String(userApps[i].name));
      uiButton(181, y, 80, 64, userApps[i].pub ? TFT_DARKGREEN : UI_LINE, String(userApps[i].pub ? "Public" : "Privat"));
      uiButton(267, y, 40, 64, TFT_MAROON, "X");
    } else {
      uiButton(15, y, 292, 64, UI_CARD, "+ Neue App");
    }
  }
  tft.setTextColor(UI_MUTED);
  tft.setCursor(22, 345);
  tft.print("Public = im Store");
  drawHomeButton();
}

// Menue des ausgewaehlten Elements liegt unten oder oben
int menuTop(const Element& e) {
  return (e.y + elemH(e) < 188) ? 190 : 38;
}

String targetText(UserApp& a, const Element& e) {
  if (e.action == 11) return String("Ziel: ") + (e.target >= 0 && e.target < 3 ? String(userApps[e.target].used == 0xA8 ? userApps[e.target].name : "leer") : String("-"));
  if ((e.action >= 5 && e.action <= 8) || e.action == 10) {
    if (e.target >= 0 && e.target < a.count) return String("Ziel: ") + a.el[e.target].label;
    return String("Ziel waehlen");
  }
  return String("(kein Ziel noetig)");
}

void drawEditor() {
  currentScreen = APP_EDIT;
  UserApp& a = userApps[editApp];
  runHidden = 0;
  memset(runValues, 0, sizeof(runValues));
  drawStatusBar();
  drawCanvas(a, a.bg);

  if (edMode == 0) {
    if (a.count == 0) {
      tft.setTextSize(2);
      tft.setTextColor(UI_MUTED);
      tft.setCursor(40, 200);
      tft.print("Unten auf +NEU");
      tft.setCursor(40, 224);
      tft.print("tippen");
    }
    uiButton(6, 428, 62, 40, TFT_DARKGREEN, "+NEU");
    uiButton(72, 428, 58, 40, TFT_MAROON, "TEST");
    uiButton(134, 428, 78, 40, 0x0339, "FERTIG");
    drawHomeButton();
  } else if (edMode == 1) {
    tft.fillRoundRect(40, 90, 240, 290, 14, UI_BAR);
    for (int i = 0; i < 4; i++) uiButton(55, 105 + i * 54, 210, 46, UI_CARD, String(typeNames[i]));
    uiButton(55, 325, 210, 42, TFT_MAROON, "Abbrechen");
  } else if (edMode == 2) {
    Element& e = a.el[editElem];
    tft.drawRect(e.x - 2, e.y - 2, elemW(e) + 4, elemH(e) + 4, TFT_YELLOW);
    int top = menuTop(e);
    tft.fillRoundRect(10, top, 300, 230, 14, UI_BAR);
    uiButton(20, top + 10, 136, 38, UI_CARD, "Schieben");
    uiButton(164, top + 10, 136, 38, UI_CARD, "Text");
    uiButton(20, top + 54, 136, 38, userColors[e.color % 8], "Farbe");
    uiButton(164, top + 54, 136, 38, TFT_MAROON, "Loeschen");
    uiButton(20, top + 98, 280, 38, e.type == 1 ? 0x0339 : UI_LINE,
             e.type == 1 ? String("Aktion: ") + actionNames[e.action % 12] : String("(nur Knopf)"));
    uiButton(20, top + 142, 280, 38, e.type == 1 ? 0x780F : UI_LINE,
             e.type == 1 ? targetText(a, e) : String("-"));
    uiButton(20, top + 186, 280, 34, TFT_DARKGREEN, "OK");
    // Verknuepfung als Linie anzeigen
    if (e.type == 1 && e.action != 11 && e.target >= 0 && e.target < a.count) {
      Element& t = a.el[e.target];
      tft.drawWideLine(e.x + elemW(e) / 2, e.y + elemH(e) / 2, t.x + elemW(t) / 2, t.y + elemH(t) / 2, 3, TFT_YELLOW);
    }
  } else if (edMode == 4) {
    tft.fillRoundRect(30, 90, 260, 300, 14, UI_BAR);
    uiButton(45, 105, 230, 46, TFT_DARKGREEN, "Veroeffentlichen");
    uiButton(45, 159, 230, 46, 0x0339, "Nur speichern");
    uiButton(45, 213, 230, 46, UI_CARD, "Name aendern");
    uiButton(45, 267, 230, 46, userColors[a.bg % 8], "Hintergrund");
    uiButton(45, 329, 230, 46, TFT_MAROON, "Zurueck");
  } else {
    // 3 = verschieben, 5 = Ziel waehlen
    tft.fillRect(0, 424, 320, 56, TFT_BLACK);
    tft.setTextSize(2);
    tft.setTextColor(TFT_YELLOW);
    tft.setCursor(22, 440);
    tft.print(edMode == 3 ? "Neue Stelle antippen" : "Ziel-Element antippen");
  }
}

int elementAt(UserApp& a, int x, int y) {
  for (int k = a.count - 1; k >= 0; k--) {
    Element& e = a.el[k];
    if (runHidden & (1 << k)) continue;
    if (x >= e.x - 4 && x <= e.x + elemW(e) + 4 && y >= e.y - 4 && y <= e.y + elemH(e) + 4) return k;
  }
  return -1;
}

void editorTouch(int x, int y) {
  UserApp& a = userApps[editApp];

  if (edMode == 0) {
    if (y >= 424) {
      if (x <= 69 && a.count < MAX_ELEM) edMode = 1;
      else if (x > 69 && x <= 132) { testMode = true; testApp = editApp; runUserApp(editApp); return; }
      else if (x > 132 && x <= 213) edMode = 4;
      else return;
    } else {
      int k = elementAt(a, x, y);
      if (k < 0) return;
      editElem = k;
      edMode = 2;
    }
  } else if (edMode == 1) {
    if (y >= 325 && y <= 367) {
      edMode = 0;
    } else if (y >= 105 && y < 321 && x >= 55 && x <= 265) {
      int t = (y - 105) / 54;
      Element& e = a.el[a.count];
      memset(&e, 0, sizeof(Element));
      e.type = t;
      e.color = t == 3 ? 6 : 2;
      e.target = -1;
      strncpy(e.label, typeNames[t], 10);
      e.x = 90;
      e.y = 60 + (a.count % 6) * 58;
      clampElem(e);
      editElem = a.count;
      a.count++;
      edMode = 3;
      saveUserApp(editApp);
    } else return;
  } else if (edMode == 2) {
    Element& e = a.el[editElem];
    int top = menuTop(e);
    if (y >= top + 10 && y <= top + 48) {
      if (x < 160) edMode = 3;
      else {
        kbTarget = 2;
        inputPass = e.label;
        kbPage = 0;
        drawKeyboard(true);
        return;
      }
    } else if (y >= top + 54 && y <= top + 92) {
      if (x < 160) {
        e.color = (e.color + 1) % 8;
      } else {
        for (int k = editElem; k < a.count - 1; k++) a.el[k] = a.el[k + 1];
        a.count--;
        // Verknuepfungen anpassen
        for (int k = 0; k < a.count; k++) {
          Element& o = a.el[k];
          if (o.action == 11) continue;
          if (o.target == editElem) o.target = -1;
          else if (o.target > editElem) o.target--;
        }
        edMode = 0;
      }
    } else if (y >= top + 98 && y <= top + 136 && e.type == 1) {
      e.action = (e.action + 1) % 12;
      e.target = -1;
    } else if (y >= top + 142 && y <= top + 180 && e.type == 1) {
      if (e.action == 11) e.target = (e.target + 1) % 3;
      else if ((e.action >= 5 && e.action <= 8) || e.action == 10) edMode = 5;
      else return;
    } else if (y >= top + 186 && y <= top + 220) {
      edMode = 0;
    } else return;
    saveUserApp(editApp);
  } else if (edMode == 3) {
    if (y >= 424) return;
    Element& e = a.el[editElem];
    e.x = x - elemW(e) / 2;
    e.y = y - elemH(e) / 2;
    clampElem(e);
    edMode = 0;
    saveUserApp(editApp);
  } else if (edMode == 4) {
    if (y >= 105 && y <= 151) {
      if (a.pub == 0) a.pub = 1;
      saveUserApp(editApp);
      edMode = 0;
      storeScroll = 99;   // ans Ende, dort steht die neue App
      drawAppStore();
      return;
    } else if (y >= 159 && y <= 205) {
      edMode = 0;
      drawBuilder();
      return;
    } else if (y >= 213 && y <= 259) {
      edMode = 0;
      kbTarget = 1;
      inputPass = a.name;
      kbPage = 0;
      drawKeyboard(true);
      return;
    } else if (y >= 267 && y <= 313) {
      a.bg = (a.bg + 1) % 8;
      saveUserApp(editApp);
    } else if (y >= 329 && y <= 375) {
      edMode = 0;
    } else return;
  } else {   // Ziel waehlen
    int k = elementAt(a, x, y);
    if (k < 0 || k == editElem) return;
    Element& e = a.el[editElem];
    bool needsNumber = e.action >= 5 && e.action <= 8;
    if (needsNumber && a.el[k].type != 2) return;   // nur Zahlenfelder
    e.target = k;
    edMode = 2;
    saveUserApp(editApp);
  }
  drawEditor();
}

void drawRunButtons() {
  if (testMode) uiButton(15, 428, 150, 40, TFT_MAROON, "< Editor");
  drawHomeButton();
}

void runUserApp(int i) {
  currentScreen = APP_RUN;
  editApp = i;
  runHidden = 0;
  memset(runValues, 0, sizeof(runValues));
  runBg = userApps[i].bg;
  drawStatusBar();
  drawCanvas(userApps[i], runBg);
  drawRunButtons();
}

void runTouch(int x, int y) {
  if (testMode && y >= 424 && x <= 170) {
    testMode = false;
    edMode = 0;
    editApp = testApp;
    drawEditor();
    return;
  }
  UserApp& a = userApps[editApp];
  int k = elementAt(a, x, y);
  if (k < 0 || a.el[k].type != 1) return;
  Element& e = a.el[k];
  int act = e.action % 12;
  int t = e.target;

  tft.drawRoundRect(e.x - 2, e.y - 2, elemW(e) + 4, elemH(e) + 4, 11, TFT_YELLOW);
  delay(80);
  tft.drawRoundRect(e.x - 2, e.y - 2, elemW(e) + 4, elemH(e) + 4, 11, mixColor(userColors[runBg % 8], 0x0000, 170));

  if (act >= 1 && act <= 4) {
    ledRainbow = false;
    ledColor = (act == 1) ? 1 : (act == 2) ? 2 : (act == 3) ? 4 : 0;
    setLed(ledColor);
  } else if (act >= 5 && act <= 8 && t >= 0 && t < a.count) {
    if (act == 5) runValues[t]++;
    if (act == 6) runValues[t]--;
    if (act == 7) runValues[t] = random(1, 101);
    if (act == 8) runValues[t] = 0;
    if (!(runHidden & (1 << t))) drawElement(a.el[t], runValues[t]);
  } else if (act == 9) {
    runBg = (runBg + 1) % 8;
    drawCanvas(a, runBg);
    drawRunButtons();
  } else if (act == 10 && t >= 0 && t < a.count) {
    runHidden ^= (1 << t);
    drawCanvas(a, runBg);
    drawRunButtons();
  } else if (act == 11 && t >= 0 && t < 3 && userApps[t].used == 0xA8) {
    runUserApp(t);
  }
}

void builderTouch(int x, int y) {
  for (int i = 0; i < 3; i++) {
    int ry = 80 + i * 80;
    if (y < ry || y > ry + 64) continue;
    bool used = userApps[i].used == 0xA8;
    if (used && x >= 264) {
      memset(&userApps[i], 0, sizeof(UserApp));
      saveUserApp(i);
      drawBuilder();
      return;
    }
    if (used && x >= 178) {
      userApps[i].pub = userApps[i].pub ? 0 : 1;
      saveUserApp(i);
      drawBuilder();
      return;
    }
    if (!used) {
      userApps[i].used = 0xA8;
      snprintf(userApps[i].name, sizeof(userApps[i].name), "App %d", i + 1);
      userApps[i].bg = i + 1;
      saveUserApp(i);
    }
    editApp = i;
    edMode = 0;
    drawEditor();
    return;
  }
}

// Text von der Tastatur in die App uebernehmen
void finishAppText() {
  UserApp& a = userApps[editApp];
  if (kbTarget == 1 && inputPass.length() > 0) {
    strncpy(a.name, inputPass.c_str(), 9);
    a.name[9] = 0;
  } else if (kbTarget == 2) {
    Element& e = a.el[editElem];
    strncpy(e.label, inputPass.c_str(), 10);
    e.label[10] = 0;
    clampElem(e);
  }
  kbTarget = 0;
  saveUserApp(editApp);
  drawEditor();
}

// ================== Auto-Helligkeit und Bildschirmschoner ==================
void applyBacklight() {
  int v = brightness;
  if (currentScreen == APP_SAVER) v = min(brightness, 40);   // gedimmt
  analogWrite(TFT_BL, screenOn ? v : 0);
}

// Auto-Helligkeit nach Uhrzeit (braucht einmal WLAN fuer die Zeit)
void autoBrightStep() {
  static unsigned long last = 0;
  if (!autoBright || !screenOn || millis() - last < 1000) return;
  last = millis();
  struct tm t;
  if (!hasValidTime(&t)) return;
  int v = 255;                                        // 7 bis 20 Uhr: hell
  if (t.tm_hour >= 20 && t.tm_hour < 22) v = 130;     // Abend: gedaempft
  if (t.tm_hour >= 22 || t.tm_hour < 7) v = 60;       // Nacht: dunkel
  if (v != brightness) {
    brightness = v;
    applyBacklight();
  }
}

void drawSaver() {
  struct tm t;
  bool valid = hasValidTime(&t);
  int minute = valid ? t.tm_min : (int)(millis() / 60000);
  if (minute == saverMinute) return;
  saverMinute = minute;
  tft.fillScreen(TFT_BLACK);
  // Uhr wandert jede Minute, damit nichts einbrennt
  int y = 60 + (minute * 37) % 300;
  tft.setTextSize(8);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(40, y);
  tft.print(getShortTime());
  String date = getDateString();
  tft.setTextSize(2);
  tft.setTextColor(UI_ACCENT);
  tft.setCursor((320 - (int)date.length() * 12) / 2, y + 80);
  tft.print(date);
}

// Kein Schoner bei Spielen, Tastatur, Licht und laufendem Timer
bool saverAllowed() {
  if (timerRunning || alarmFlashing) return false;
  switch (currentScreen) {
    case APP_SNAKE: case APP_PONG: case APP_REACT: case APP_RUN: case APP_LIGHT:
    case APP_WIFI_PASS: case APP_NOTE_ADD: case APP_SAVER:
      return false;
    default:
      return true;
  }
}

void startSaver() {
  currentScreen = APP_SAVER;
  saverMinute = -1;
  drawSaver();
  applyBacklight();
}

void wakeFromSaver() {
  if (pinEnabled) drawLockScreen();   // mit PIN-Sperre erst wieder entsperren
  else drawHome();
  applyBacklight();
}

// ================== Auto-Update ==================
void updateMessage(const String& a, const String& b, uint16_t col) {
  tft.fillRoundRect(20, 160, 280, 130, 16, UI_BAR);
  tft.drawRoundRect(20, 160, 280, 130, 16, col);
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor((320 - (int)a.length() * 12) / 2, 195);
  tft.print(a);
  tft.setTextColor(col);
  tft.setCursor((320 - (int)b.length() * 12) / 2, 240);
  tft.print(b);
}

// manual = true: vom Knopf in der Info-App, sonst automatisch beim Start
void checkUpdate(bool manual) {
  if (WiFi.status() != WL_CONNECTED) {
    if (manual) { updateMessage("Update", "Kein WLAN", TFT_RED); delay(1500); }
    return;
  }
  WiFiClientSecure client;
  client.setInsecure();   // Zertifikat wird nicht geprueft
  HTTPClient http;
  http.setTimeout(5000);
  http.begin(client, String(UPDATE_URL) + "version.txt");
  int code = http.GET();
  int online = (code == 200) ? http.getString().toInt() : 0;
  http.end();

  if (online <= KIPRA_VERSION) {
    if (manual) {
      if (code == 200) updateMessage("Alles aktuell", String("Version ") + String(KIPRA_VERSION), TFT_GREEN);
      else updateMessage("Keine Antwort", String("Fehler ") + String(code), TFT_RED);
      delay(1800);
    }
    return;
  }
  // nicht in einer Endlosschleife dieselbe Version installieren
  if (!manual && EEPROM.read(ADDR_UPDATE) == online) return;

  updateMessage(String("Update ") + String(online), "Nicht ausschalten!", TFT_YELLOW);
  EEPROM.write(ADDR_UPDATE, online);
  EEPROM.commit();
  // bei Erfolg startet der ESP32 automatisch neu
  if (httpUpdate.update(client, String(UPDATE_URL) + "firmware.bin") == HTTP_UPDATE_FAILED) {
    EEPROM.write(ADDR_UPDATE, 0);
    EEPROM.commit();
    updateMessage("Update fehlgeschlagen", String("Fehler ") + String(httpUpdate.getLastError()), TFT_RED);
    delay(2500);
  }
}

void openApp(int id) {
  switch (id) {
    case 0: drawAppPaint(); break;
    case 1: drawAppWiFi(); break;
    case 2: alarmFlashing = false; drawAppTimer(); break;
    case 4: drawAppSettings(); break;
    case 5: drawAppCalc(); break;
    case 6: drawAppNotes(); break;
    case 7: drawAppSnake(); break;
    case 8: resetTTT(); break;
    case 9: drawAppWeather(); break;
    case 10: drawAppDice(); break;
    case 11: drawAppLight(); break;
    case 12: drawAppPong(); break;
    case 13: drawAppMemory(); break;
    case 14: drawAppReact(); break;
    case 15: drawAppCalendar(); break;
    case 16: drawAppCounter(); break;
    case 17: drawAppInfo(); break;
    case 18: drawAppStore(); break;
    case 19: drawAppLed(); break;
    case 20: drawBuilder(); break;
    case 21:
    case 22:
    case 23: testMode = false; runUserApp(id - 21); break;
  }
}


void drawHome() {
  currentScreen = HOME;
  buildHomeList();
  drawWallpaper(33, 480);
  drawStatusBar();

  for (int i = 0; i < 6; i++) {
    int n = homePage * 6 + i;
    if (n >= homeCount) break;
    int id = homeApps[n];
    int bx = 20 + (i % 2) * 150;
    int by = 44 + (i / 2) * 126;
    // quadratisches App-Symbol mit Lichtkante, Name darunter
    int ix = bx + 19;
    // Schatten, Farbverlauf, Glanzkante
    tft.fillRoundRect(ix + 3, by + 4, 92, 92, 24, 0x0002);
    gradRound(ix, by, 92, 92, 24, mixColor(appColors[id], 0xFFFF, 75), mixColor(appColors[id], 0x0000, 85));
    tft.drawRoundRect(ix, by, 92, 92, 24, mixColor(appColors[id], 0xFFFF, 110));
    tft.drawFastHLine(ix + 24, by + 3, 44, mixColor(appColors[id], 0xFFFF, 170));
    drawIcon(id, bx + 65, by + 46, appColors[id]);
    tft.setTextColor(TFT_WHITE);
    tft.setTextSize(2);
    tft.setCursor(bx + (130 - (int)strlen(appNames[id]) * 12) / 2, by + 101);
    tft.print(appNames[id]);
  }

  // Leiste unten: zurueck, weiter, Seitenpunkte, sperren
  tft.fillRoundRect(6, 422, 308, 52, 26, UI_BAR);
  tft.drawRoundRect(6, 422, 308, 52, 26, UI_LINE);
  tft.fillCircle(42, 448, 20, UI_CARD);
  tft.fillTriangle(34, 448, 48, 438, 48, 458, TFT_WHITE);
  tft.fillCircle(100, 448, 20, UI_CARD);
  tft.fillTriangle(108, 448, 94, 438, 94, 458, TFT_WHITE);

  int dotX = 172 - pageCount * 9;
  for (int p = 0; p < pageCount; p++) {
    if (p == homePage) tft.fillRoundRect(dotX + p * 18, 444, 14, 8, 4, UI_ACCENT);
    else tft.fillCircle(dotX + 7 + p * 18, 448, 4, UI_LINE);
  }

  // Schloss-Knopf
  tft.fillRoundRect(220, 428, 86, 40, 20, TFT_MAROON);
  tft.drawRoundRect(256, 436, 14, 16, 6, TFT_WHITE);
  tft.fillRoundRect(252, 446, 22, 16, 3, TFT_WHITE);
}

void updateCalcDisplay() {
  tft.fillRoundRect(15, 45, 290, 62, 10, UI_CARD);
  tft.drawRoundRect(15, 45, 290, 62, 10, TFT_SKYBLUE);
  tft.setTextColor(TFT_WHITE, UI_CARD);
  tft.setTextSize(3);
  String s = calcDisplay;
  if (s.length() > 14) s = s.substring(0, 14);
  tft.setCursor(max(22, 295 - (int)s.length() * 18), 65);
  tft.print(s);
}

void drawAppCalc() {
  currentScreen = APP_CALC;
  appBackground();
  drawStatusBar();
  updateCalcDisplay();

  const char* keys[16] = {
    "7", "8", "9", "/",
    "4", "5", "6", "*",
    "1", "2", "3", "-",
    "C", "0", "=", "+"
  };
  for (int i = 0; i < 16; i++) {
    int c = i % 4;
    int bx = 15 + c * 74;
    int by = 122 + (i / 4) * 72;
    uint16_t col = (c == 3) ? TFT_NAVY : ((i == 12) ? TFT_MAROON : ((i == 14) ? TFT_DARKGREEN : UI_CARD));
    fancyRect(bx, by, 66, 62, 10, col);
    tft.drawRoundRect(bx, by, 66, 62, 10, TFT_DARKGREY);
    tft.setTextColor(TFT_WHITE);
    tft.setTextSize(3);
    tft.setCursor(bx + 24, by + 20);
    tft.print(keys[i]);
  }
  drawHomeButton();
}

void updateTimerDisplay() {
  unsigned long showMs = 0;
  if (!isTimerMode) {
    showMs = timerRunning ? (swElapsed + (millis() - swStartMillis)) : swElapsed;
  } else {
    if (timerRunning) {
      unsigned long now = millis();
      unsigned long diff = now - cdLastTick;
      cdLastTick = now;
      if (diff >= cdRemainingMs) {
        cdRemainingMs = 0;
        timerRunning = false;
        alarmFlashing = true;
      } else {
        cdRemainingMs -= diff;
      }
    }
    showMs = cdRemainingMs;
  }

  uint16_t boxCol = alarmFlashing ? TFT_RED : UI_CARD;
  tft.fillRoundRect(15, 95, 290, 110, 12, boxCol);
  tft.drawRoundRect(15, 95, 290, 110, 12, TFT_ORANGE);

  char buf[16];
  sprintf(buf, "%02lu:%02lu.%lu", (showMs / 60000) % 100, (showMs / 1000) % 60, (showMs / 100) % 10);

  tft.setTextColor(TFT_WHITE, boxCol);
  tft.setTextSize(4);
  tft.setCursor(62, 135);
  tft.print(buf);
}

void drawAppTimer() {
  currentScreen = APP_TIMER;
  appBackground();
  drawStatusBar();

  fancyRect(15, 42, 140, 40, 8, !isTimerMode ? TFT_DARKGREEN : UI_CARD);
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(2);
  tft.setCursor(38, 54);
  tft.print("Stoppuhr");

  fancyRect(165, 42, 140, 40, 8, isTimerMode ? TFT_DARKGREEN : UI_CARD);
  tft.setCursor(205, 54);
  tft.print("Timer");

  updateTimerDisplay();

  if (isTimerMode) {
    fancyRect(15, 220, 90, 45, 8, TFT_NAVY);
    tft.setCursor(35, 234);
    tft.print("+1m");

    fancyRect(115, 220, 90, 45, 8, TFT_NAVY);
    tft.setCursor(130, 234);
    tft.print("+10s");

    fancyRect(215, 220, 90, 45, 8, TFT_DARKGREY);
    tft.setCursor(238, 234);
    tft.print("Null");
  }

  fancyRect(15, 285, 140, 60, 10, timerRunning ? TFT_MAROON : TFT_DARKGREEN);
  tft.setCursor(45, 307);
  tft.print(timerRunning ? "STOP" : "START");

  fancyRect(165, 285, 140, 60, 10, TFT_DARKGREY);
  tft.setCursor(205, 307);
  tft.print("RESET");

  drawHomeButton();
}

void drawAppNotes() {
  currentScreen = APP_NOTES;
  appBackground();
  drawStatusBar();

  tft.setTextColor(TFT_YELLOW);
  tft.setTextSize(2);
  tft.setCursor(15, 42);
  tft.print("Notizen / Einkaufsliste:");

  for (int i = 0; i < 6; i++) {
    int yPos = 72 + i * 54;
    fancyRect(12, yPos, 296, 46, 8, UI_CARD);
    tft.drawRoundRect(12, yPos, 296, 46, 8, notesDone[i] ? TFT_GREEN : TFT_DARKGREY);

    if (notesDone[i]) {
      tft.fillRoundRect(20, yPos + 10, 26, 26, 4, TFT_GREEN);
    } else {
      tft.drawRoundRect(20, yPos + 10, 26, 26, 4, TFT_WHITE);
    }

    tft.setTextColor(notesDone[i] ? TFT_LIGHTGREY : TFT_WHITE);
    tft.setCursor(56, yPos + 15);
    if (notesList[i].length() > 0) {
      String txt = notesList[i];
      if (txt.length() > 18) txt = txt.substring(0, 18);
      tft.print(txt);
      if (notesDone[i]) {
        tft.drawLine(56, yPos + 22, 56 + txt.length() * 12, yPos + 22, TFT_GREEN);
      }
    } else {
      tft.setTextColor(TFT_DARKGREY);
      tft.print("[Leer - tippen]");
    }
  }

  fancyRect(15, 428, 120, 40, 8, TFT_MAROON);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(40, 440);
  tft.print("LEEREN");

  drawHomeButton();
}

void drawAppSettings() {
  currentScreen = APP_SETTINGS;
  appBackground();
  drawStatusBar();

  tft.setTextColor(TFT_CYAN);
  tft.setTextSize(2);
  tft.setCursor(15, 48);
  tft.print("Kipra OS");

  fancyRect(15, 82, 290, 50, 10, UI_CARD);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(28, 99);
  tft.print("PIN-Sperre: ");
  tft.setTextColor(pinEnabled ? TFT_GREEN : TFT_RED);
  tft.print(pinEnabled ? "AKTIV" : "AUS");

  fancyRect(15, 148, 290, 52, 10, TFT_NAVY);
  tft.drawRoundRect(15, 148, 290, 52, 10, TFT_CYAN);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(42, 166);
  tft.print("PIN einrichten / aendern");

  fancyRect(15, 212, 290, 52, 10, TFT_DARKGREY);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(62, 230);
  tft.print("PIN deaktivieren");

  fancyRect(15, 276, 290, 52, 10, TFT_MAROON);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(45, 294);
  tft.print("WLAN-Daten loeschen");

  fancyRect(15, 340, 290, 52, 10, 0x0320);
  tft.drawRoundRect(15, 340, 290, 52, 10, TFT_GREEN);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(52, 358);
  tft.print("Touch kalibrieren");

  drawHomeButton();
}

void drawPaintToolbar() {
  tft.fillRect(0, 32, 320, 44, 0x2104);
  for (int i = 0; i < 7; i++) {
    int bx = 8 + i * 38;
    tft.fillRoundRect(bx, 37, 34, 34, 6, paletteColors[i]);
    if (paintColor == paletteColors[i]) {
      tft.drawRoundRect(bx - 1, 36, 36, 36, 6, TFT_ORANGE);
      tft.drawRoundRect(bx, 37, 34, 34, 6, TFT_WHITE);
    } else {
      tft.drawRoundRect(bx, 37, 34, 34, 6, TFT_DARKGREY);
    }
  }
  tft.setTextColor(TFT_LIGHTGREY);
  tft.setTextSize(2);
  tft.setCursor(8 + 6 * 38 + 11, 46);
  tft.print("E");

  tft.fillRoundRect(276, 37, 36, 34, 6, TFT_MAROON);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(288, 46);
  tft.print("X");
}

void drawAppPaint() {
  currentScreen = APP_PAINT;
  lastPaintX = -1;
  lastPaintY = -1;
  tft.fillScreen(TFT_BLACK);
  drawStatusBar();
  drawPaintToolbar();
  tft.setTextColor(TFT_LIGHTGREY);
  tft.setTextSize(2);
  tft.setCursor(15, 440);
  tft.print("Paint Pro");
  drawHomeButton();
}

void connectToWiFi(String ssid, String pass) {
  tft.fillScreen(TFT_BLACK);
  drawStatusBar();
  tft.setTextColor(TFT_YELLOW);
  tft.setTextSize(2);
  tft.setCursor(20, 120);
  tft.print("Verbinde mit:");
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(20, 150);
  tft.print(ssid);

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());

  int tries = 0;
  while (WiFi.status() != WL_CONNECTED && tries < 20) {
    delay(500);
    tft.print(".");
    tries++;
  }

  tft.setCursor(20, 220);
  if (WiFi.status() == WL_CONNECTED) {
    tft.setTextColor(TFT_GREEN);
    tft.println("Verbunden (EEPROM)!");
    saveWiFiToEEPROM(ssid, pass);
    syncNTPTime();
    struct tm timeinfo;
    for (int i = 0; i < 10; i++) {
      if (hasValidTime(&timeinfo)) {
        saveTimeBackupToEEPROM();
        break;
      }
      delay(300);
    }
  } else {
    tft.setTextColor(TFT_RED);
    tft.print("Verbindung fehlgeschlagen!");
    delay(1800);
  }
}

void drawKeyboardInput() {
  tft.fillRoundRect(10, 72, 300, 42, 8, UI_CARD);
  tft.drawRoundRect(10, 72, 300, 42, 8, UI_ACCENT);
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(18, 85);
  String disp = inputPass;
  if (disp.length() > 21) disp = disp.substring(disp.length() - 21);
  tft.print(disp + "_");
}

void drawKeyboard(bool isNoteMode) {
  currentScreen = isNoteMode ? APP_NOTE_ADD : APP_WIFI_PASS;
  appBackground();
  drawStatusBar();

  tft.setTextColor(TFT_CYAN);
  tft.setTextSize(2);
  tft.setCursor(10, 42);
  tft.print(isNoteMode ? (kbTarget == 1 ? "Name der App:" : (kbTarget == 2 ? "Beschriftung:" : "Neue Notiz eingeben:")) : ("WLAN: " + selectedSSID.substring(0, 16)));

  drawKeyboardInput();

  for (int r = 0; r < 3; r++) {
    int yPos = 135 + r * 54;
    for (int c = 0; c < 10; c++) {
      int xPos = 3 + c * 31 + (r == 1 ? 14 : 0);
      fancyRect(xPos, yPos, 29, 46, 5, TFT_DARKGREY);
      tft.setTextColor(TFT_WHITE);
      tft.setTextSize(2);
      tft.setCursor(xPos + 9, yPos + 15);
      tft.print(kbRows[kbPage][r][c]);
    }
  }

  fancyRect(4, 305, 68, 48, 6, TFT_NAVY);
  tft.setTextColor(TFT_CYAN);
  tft.setCursor(14, 321);
  tft.print(kbPage == 0 ? "ABC" : (kbPage == 1 ? "123" : "abc"));

  fancyRect(76, 305, 96, 48, 6, TFT_DARKGREY);
  tft.setTextColor(TFT_WHITE);
  tft.setCursor(95, 321);
  tft.print("SPACE");

  fancyRect(176, 305, 66, 48, 6, TFT_MAROON);
  tft.setCursor(191, 321);
  tft.print("DEL");

  fancyRect(246, 305, 70, 48, 6, TFT_DARKGREEN);
  tft.setCursor(268, 321);
  tft.print("OK");

  drawHomeButton();
}

void scanAndDrawWiFi() {
  tft.fillRect(10, 40, 300, 380, TFT_BLACK);
  tft.setTextColor(TFT_YELLOW);
  tft.setTextSize(2);
  tft.setCursor(20, 60);
  tft.print("Suche WLAN-Netze...");

  WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks();
  wifiCount = min(n, 7);

  tft.fillRect(10, 40, 300, 380, TFT_BLACK);
  tft.setCursor(12, 42);
  if (WiFi.status() == WL_CONNECTED) {
    tft.setTextColor(TFT_GREEN);
    tft.print("Verbunden: " + WiFi.SSID().substring(0, 12));
  } else {
    tft.setTextColor(TFT_LIGHTGREY);
    tft.print("Netz zum Verbinden tippen:");
  }

  for (int i = 0; i < wifiCount; i++) {
    wifiSSIDs[i] = WiFi.SSID(i);
    wifiRSSIs[i] = WiFi.RSSI(i);
    int yPos = 72 + i * 48;
    fancyRect(12, yPos, 296, 40, 8, UI_CARD);
    tft.drawRoundRect(12, yPos, 296, 40, 8, TFT_DARKGREY);
    tft.setTextColor(TFT_WHITE);
    tft.setTextSize(2);
    tft.setCursor(20, yPos + 12);

    String ssid = wifiSSIDs[i];
    if (ssid.length() > 14) ssid = ssid.substring(0, 14) + "..";
    tft.print(ssid);

    tft.setTextColor(TFT_CYAN);
    tft.setCursor(225, yPos + 12);
    tft.printf("%ddB", wifiRSSIs[i]);
  }
}

void drawAppWiFi() {
  currentScreen = APP_WIFI;
  tft.fillScreen(TFT_BLACK);
  drawStatusBar();
  fancyRect(15, 428, 120, 40, 8, TFT_DARKGREEN);
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(2);
  tft.setCursor(45, 440);
  tft.print("SCAN");
  drawHomeButton();
  scanAndDrawWiFi();
}

void setup() {
  pinMode(TFT_BL, OUTPUT);
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  setLed(0);
  analogSetPinAttenuation(LDR_PIN, ADC_0db);   // empfindlicher, der Sensor liefert nur kleine Werte
  digitalWrite(TFT_BL, HIGH);
  pinMode(BTN_BOOT, INPUT_PULLUP);

  EEPROM.begin(EEPROM_SIZE);
  loadStore();
  loadUserApps();
  tft.init();
  tft.setRotation(0);

  uint16_t calData[5] = { 280, 3550, 260, 3580, 6 };
  tft.setTouch(calData);

  syncNTPTime();
  restoreTimeBackupFromEEPROM();

  if (EEPROM.read(ADDR_MAGIC) == EEPROM_MAGIC) {
    pinEnabled = (EEPROM.read(ADDR_PIN_EN) == 1);
    savedPIN = readStringFromEEPROM(ADDR_PIN, 5);
    loadNotesFromEEPROM();
    String savedSSID = readStringFromEEPROM(ADDR_SSID, 64);
    String savedPass = readStringFromEEPROM(ADDR_PASS, 64);
    if (savedSSID.length() > 0) {
      WiFi.mode(WIFI_STA);
      WiFi.begin(savedSSID.c_str(), savedPass.c_str());
    }
  }

  bootAnimation();
  drawLockScreen();
}

void loop() {
  if (digitalRead(BTN_BOOT) == LOW && millis() - lastBtnPress > 350) {
    lastBtnPress = millis();
    toggleScreenPower();
  }

  if (millis() - lastTimeSave > 300000) {
    lastTimeSave = millis();
    saveTimeBackupToEEPROM();
  }

  if (screenOn && currentScreen == APP_TIMER && (timerRunning || alarmFlashing)) {
    static unsigned long lastTimerDraw = 0;
    if (millis() - lastTimerDraw > 100) {
      lastTimerDraw = millis();
      updateTimerDisplay();
    }
  }

  if (screenOn && millis() - lastClockUpdate > 1000) {
    lastClockUpdate = millis();
    if (currentScreen == LOCKSCREEN) {
      drawLockScreenTime();
    } else if (currentScreen != PIN_CHECK && currentScreen != PIN_SETUP && currentScreen != APP_LIGHT && currentScreen != APP_SAVER) {
      drawStatusBar(false);
      if (currentScreen == APP_INFO) updateInfo();
    }
  }

  ledStep();   // Regenbogen laeuft auch bei ausgeschaltetem Display

  if (!screenOn) return;

  autoBrightStep();

  static bool updateChecked = false;
  if (!updateChecked && currentScreen == LOCKSCREEN && millis() > 8000 && WiFi.status() == WL_CONNECTED) {
    updateChecked = true;
    checkUpdate(false);
    drawLockScreen();
  }

  if (currentScreen == APP_SNAKE) snakeStep();
  if (currentScreen == APP_PONG) pongStep();
  if (currentScreen == APP_REACT) reactStep();

  uint16_t x = 0, y = 0;
  static bool wasTouched = false;
  bool touched = tft.getTouch(&x, &y);
  bool newTouch = touched && !wasTouched;   // Finger gerade erst aufgesetzt
  wasTouched = touched;
  // Bildschirmschoner
  static bool wakeTouch = false;
  if (touched || digitalRead(BTN_BOOT) == LOW) lastActivity = millis();
  if (currentScreen == APP_SAVER) {
    if (newTouch) { wakeTouch = true; wakeFromSaver(); }
    else drawSaver();
    return;
  }
  if (wakeTouch) {               // Beruehrung zum Aufwecken loest nichts aus
    if (!touched) wakeTouch = false;
    return;
  }
  if (millis() - lastActivity > SAVER_NACH_MS && saverAllowed()) { startSaver(); return; }

  // Von oben nach unten wischen oeffnet das Menue
  static bool swiping = false;
  bool swipeAllowed = currentScreen != LOCKSCREEN && currentScreen != PIN_CHECK &&
                      currentScreen != PIN_SETUP && currentScreen != APP_PANEL &&
                      currentScreen != APP_WIFI_PASS && currentScreen != APP_NOTE_ADD &&
                      currentScreen != APP_LIGHT;
  if (newTouch && swipeAllowed && y <= 36) swiping = true;
  if (swiping) {
    if (!touched) swiping = false;
    else if (y >= 70) {
      swiping = false;
      drawPanel();
      lastTouch = millis();
    }
    return;
  }
  // nach dem Oeffnen erst reagieren, wenn der Finger neu aufgesetzt wird
  if (currentScreen == APP_PANEL && touched && !newTouch) return;

  // Store: eigene Eingabe (Scrollen), nur der Home-Knopf laeuft normal weiter
  if (currentScreen == APP_STORE && !(touched && x >= 215 && y >= 424)) {
    static bool armed = false;   // nur Beruehrungen zaehlen, die im Store beginnen
    if (newTouch) armed = true;
    storeInput(touched && armed, x, y);
    if (!touched) armed = false;
    return;
  }

  if (touched) {
    if (currentScreen == LOCKSCREEN) {
      if (y >= SLIDER_Y - 15 && y <= SLIDER_Y + 65) {
        int newX = constrain((int)x - 25, SLIDER_MIN_X, SLIDER_MAX_X);
        if (abs(newX - sliderX) > 2) {
          sliderX = newX;
          drawSliderKnob(sliderX);
        }
        if (sliderX >= SLIDER_MAX_X - 10) {
          lastTouch = millis();
          if (pinEnabled && savedPIN.length() == 4) {
            enteredPIN = "";
            drawPinScreen(false);
          } else {
            drawHome();
          }
        }
      }
      return;
    }

    if (currentScreen == APP_PAINT && y >= 82 && y <= 418) {
      int radius = (paintColor == TFT_BLACK) ? 10 : 3;
      if (lastPaintX >= 0 && lastPaintY >= 0) {
        tft.drawWideLine(lastPaintX, lastPaintY, x, y, radius * 2, paintColor);
      } else {
        tft.fillCircle(x, y, radius, paintColor);
      }
      lastPaintX = x;
      lastPaintY = y;
      return;
    } else {
      lastPaintX = -1;
      lastPaintY = -1;
    }

    // Snake braucht schnelle Eingaben (ohne Entprellzeit)
    if (currentScreen == APP_SNAKE && y < 428) {
      snakeTouch(x, y);
      return;
    }

    if (currentScreen == APP_PONG && y < 428) {
      pongTouch(x, y);
      return;
    }
    if (currentScreen == APP_REACT && y < 428) {
      if (newTouch) reactTouch();
      return;
    }

    if (millis() - lastTouch < 250) return;
    lastTouch = millis();

    if (currentScreen == PIN_CHECK || currentScreen == PIN_SETUP) {
      const char digits[12] = { '1', '2', '3', '4', '5', '6', '7', '8', '9', 'C', '0', '<' };
      for (int i = 0; i < 12; i++) {
        int bx = 35 + (i % 3) * 88;
        int by = 125 + (i / 3) * 72;
        if (x >= bx && x <= bx + 74 && y >= by && y <= by + 60) {
          char key = digits[i];
          if (key == 'C') {
            enteredPIN = "";
            drawPinScreen(currentScreen == PIN_SETUP);
          } else if (key == '<') {
            if (currentScreen == PIN_SETUP) drawAppSettings();
            else drawLockScreen();
          } else if (enteredPIN.length() < 4) {
            enteredPIN += key;
            drawPinScreen(currentScreen == PIN_SETUP);
            if (enteredPIN.length() == 4) {
              delay(200);
              if (currentScreen == PIN_SETUP) {
                savePINToEEPROM(true, enteredPIN);
                drawAppSettings();
              } else if (enteredPIN == savedPIN) {
                drawHome();
              } else {
                tft.setTextColor(TFT_RED);
                tft.setTextSize(2);
                tft.setCursor(95, 425);
                tft.print("Falsche PIN!");
                delay(800);
                enteredPIN = "";
                drawPinScreen(false);
              }
            }
          }
          return;
        }
      }
      return;
    }

    if (currentScreen == HOME) {
      if (y >= 422) {
        if (x <= 70) { homePage = (homePage + pageCount - 1) % pageCount; drawHome(); }
        else if (x <= 135) { homePage = (homePage + 1) % pageCount; drawHome(); }
        else if (x >= 215) drawLockScreen();
        return;
      }
      for (int i = 0; i < 6; i++) {
        int bx = 20 + (i % 2) * 150;
        int by = 44 + (i / 2) * 126;
        if (x >= bx && x <= bx + 130 && y >= by && y <= by + 116) {
          if (homePage * 6 + i < homeCount) {
            for (int g = 0; g < 4; g++)
              tft.drawRoundRect(bx + 19 - g, by - g, 92 + 2 * g, 92 + 2 * g, 24 + g, TFT_WHITE);
            delay(90);
            openApp(homeApps[homePage * 6 + i]);
          }
          return;
        }
      }
    } else {
      if (currentScreen == APP_LIGHT) { drawHome(); return; }
      if (x >= 215 && y >= 428) {
        alarmFlashing = false;
        drawHome();
        return;
      }

      if (currentScreen == APP_CALC) {
        const char* keys[16] = {
          "7", "8", "9", "/",
          "4", "5", "6", "*",
          "1", "2", "3", "-",
          "C", "0", "=", "+"
        };
        for (int i = 0; i < 16; i++) {
          int bx = 15 + (i % 4) * 74;
          int by = 122 + (i / 4) * 72;
          if (x >= bx && x <= bx + 66 && y >= by && y <= by + 62) {
            String k = keys[i];
            if (k == "C") {
              calcDisplay = "0"; calcFirstVal = 0; calcOp = 0; calcNewInput = true;
            } else if (k == "+" || k == "-" || k == "*" || k == "/") {
              calcFirstVal = calcDisplay.toDouble(); calcOp = k[0]; calcNewInput = true;
            } else if (k == "=") {
              double secVal = calcDisplay.toDouble();
              double res = secVal;
              if (calcOp == '+') res = calcFirstVal + secVal;
              else if (calcOp == '-') res = calcFirstVal - secVal;
              else if (calcOp == '*') res = calcFirstVal * secVal;
              else if (calcOp == '/') res = (secVal != 0) ? (calcFirstVal / secVal) : 0;
              calcDisplay = String(res, 2);
              if (calcDisplay.endsWith(".00")) calcDisplay.remove(calcDisplay.length() - 3);
              calcOp = 0; calcNewInput = true;
            } else {
              if (calcNewInput || calcDisplay == "0") { calcDisplay = k; calcNewInput = false; }
              else if (calcDisplay.length() < 12) calcDisplay += k;
            }
            updateCalcDisplay();
            break;
          }
        }
      } else if (currentScreen == APP_TIMER) {
        alarmFlashing = false;
        if (y >= 42 && y <= 82) {
          timerRunning = false;
          isTimerMode = (x >= 165);
          drawAppTimer();
        } else if (isTimerMode && y >= 220 && y <= 265) {
          if (x <= 105) { cdTotalMs += 60000; cdRemainingMs = cdTotalMs; }
          else if (x <= 205) { cdTotalMs += 10000; cdRemainingMs = cdTotalMs; }
          else { cdTotalMs = 0; cdRemainingMs = 0; }
          updateTimerDisplay();
        } else if (y >= 285 && y <= 345) {
          if (x <= 155) {
            timerRunning = !timerRunning;
            if (timerRunning) { swStartMillis = millis(); cdLastTick = millis(); }
            else if (!isTimerMode) swElapsed += (millis() - swStartMillis);
            drawAppTimer();
          } else {
            timerRunning = false; swElapsed = 0; cdRemainingMs = cdTotalMs;
            drawAppTimer();
          }
        }
      } else if (currentScreen == APP_NOTES) {
        if (x >= 15 && x <= 135 && y >= 428) {
          for (int i = 0; i < 6; i++) { notesList[i] = ""; notesDone[i] = false; }
          saveNotesToEEPROM();
          drawAppNotes();
        } else {
          for (int i = 0; i < 6; i++) {
            int yPos = 72 + i * 54;
            if (y >= yPos && y <= yPos + 46) {
              if (x <= 52 && notesList[i].length() > 0) {
                notesDone[i] = !notesDone[i];
                saveNotesToEEPROM();
                drawAppNotes();
              } else {
                kbTarget = 0;
                wifiCount = i;
                inputPass = notesList[i];
                kbPage = 0;
                drawKeyboard(true);
              }
              break;
            }
          }
        }
      } else if (currentScreen == APP_SETTINGS && x >= 15 && x <= 305) {
        if (y >= 148 && y <= 200) { enteredPIN = ""; drawPinScreen(true); }
        else if (y >= 212 && y <= 264) { savePINToEEPROM(false, ""); drawAppSettings(); }
        else if (y >= 276 && y <= 328) { saveWiFiToEEPROM("", ""); WiFi.disconnect(true); drawStatusBar(); }
        else if (y >= 340 && y <= 392) {
          uint16_t calData[5];
          tft.fillScreen(TFT_BLACK);
          tft.calibrateTouch(calData, TFT_MAGENTA, TFT_BLACK, 15);
          tft.setTouch(calData);
          drawAppSettings();
        }
      } else if (currentScreen == APP_PAINT && y >= 32 && y <= 76) {
        if (x >= 276) tft.fillRect(0, 77, 320, 345, TFT_BLACK);
        else {
          for (int i = 0; i < 7; i++) {
            int bx = 8 + i * 38;
            if (x >= bx && x <= bx + 34) {
              paintColor = paletteColors[i];
              drawPaintToolbar();
              break;
            }
          }
        }
      } else if (currentScreen == APP_WIFI) {
        if (x >= 15 && x <= 135 && y >= 428) scanAndDrawWiFi();
        else {
          for (int i = 0; i < wifiCount; i++) {
            int yPos = 72 + i * 48;
            if (y >= yPos && y <= yPos + 40) {
              selectedSSID = wifiSSIDs[i];
              inputPass = "";
              kbPage = 0;
              drawKeyboard(false);
              break;
            }
          }
        }
      } else if (currentScreen == APP_WIFI_PASS || currentScreen == APP_NOTE_ADD) {
        bool isNote = (currentScreen == APP_NOTE_ADD);
        for (int r = 0; r < 3; r++) {
          int yPos = 135 + r * 54;
          if (y >= yPos && y <= yPos + 46) {
            int c = (x - (r == 1 ? 14 : 0) - 3) / 31;
            if (c >= 0 && c < 10) {
              inputPass += kbRows[kbPage][r][c];
              drawKeyboardInput();
            }
          }
        }
        if (y >= 305 && y <= 353) {
          if (x <= 72) { kbPage = (kbPage + 1) % 3; drawKeyboard(isNote); }
          else if (x <= 172) { inputPass += " "; drawKeyboardInput(); }
          else if (x <= 242 && inputPass.length() > 0) { inputPass.remove(inputPass.length() - 1); drawKeyboardInput(); }
          else if (x >= 246) {
            if (isNote && kbTarget != 0) {
              finishAppText();
            } else if (isNote) {
              notesList[wifiCount] = inputPass;
              notesDone[wifiCount] = false;
              saveNotesToEEPROM();
              drawAppNotes();
            } else {
              connectToWiFi(selectedSSID, inputPass);
              drawAppWiFi();
            }
          }
        }
      } else if (currentScreen == APP_BUILDER) {
        builderTouch(x, y);
      } else if (currentScreen == APP_EDIT) {
        editorTouch(x, y);
      } else if (currentScreen == APP_RUN) {
        if (newTouch) runTouch(x, y);
      } else if (currentScreen == APP_INFO && x >= 20 && x <= 300 && y >= 360 && y <= 410) {
        checkUpdate(true);
        drawAppInfo();
      } else if (currentScreen == APP_LED) {
        ledTouch(x, y);
      } else if (currentScreen == APP_PANEL) {
        panelTouch(x, y);
      } else if (currentScreen == APP_MEMORY) {
        memoryTouch(x, y);
      } else if (currentScreen == APP_CALENDAR) {
        calendarTouch(x, y);
      } else if (currentScreen == APP_COUNTER) {
        counterTouch(x, y);
      } else if (currentScreen == APP_TTT) {
        tttTouch(x, y);
      } else if (currentScreen == APP_DICE && y > 32 && y < 428) {
        rollDie();
      } else if (currentScreen == APP_WEATHER && x >= 40 && x <= 280 && y >= 355 && y <= 405) {
        wetterIdx = (wetterIdx + 1) % 2;
        drawAppWeather();
      } else if (currentScreen == APP_WEATHER && x >= 15 && x <= 135 && y >= 428) {
        drawAppWeather();
      }
    }
  } else {
    lastPaintX = -1;
    lastPaintY = -1;
    if (currentScreen == LOCKSCREEN && sliderX > SLIDER_MIN_X) {
      sliderX = SLIDER_MIN_X;
      drawSliderKnob(sliderX);
    }
  }
}