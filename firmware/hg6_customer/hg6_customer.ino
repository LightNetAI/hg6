/*
 * hg6_customer — customer firmware for the HG6 / Luocute six-panel clock.
 *
 * Merges the two proven halves developed separately:
 *   - Display driver from hg6_clock (proven on hardware, otadata seq 52):
 *     TFT_eSPI + initDMA() + dmaWait() + physical CS + backlight both LOW
 *     + 3 s init settle + stock LittleFS digit JPGs (themes 1-9).
 *   - Features from hg6_custom: WS2812, buzzer, buttons, SHT3x/DS3231,
 *     display modes (time / temp+humidity / date / GIF), alarm, night
 *     mode, stock-compatible web GET routes, OTA pending-verify confirm.
 *   - New vs stock: NTP (Perth AWST-8) -> DS3231 -> saved-epoch fallback.
 *
 * Hardware (see hg6/HOW_IT_WORKS.md for evidence grades):
 *   - 6 x ST7735 panels, physical position 1..6 = CS {13,15,5,14,27,33}
 *     (DROM table 0x3F42894c + user-confirmed). Shared SPI:
 *     MOSI=23 SCLK=18 DC=25 RST=26, CS active-LOW, RGB order.
 *   - Backlight: GPIO4 (LEDC PWM, stock ch15 5kHz/8-bit) + GPIO21 both
 *     held LOW at init; PWM on GPIO4 for brightness, GPIO21 stays LOW.
 *   - I2C: SDA=21 SCL=22, SHT3x at 0x44, DS3231 at 0x68 - confirmed by
 *     the boot scan on 2026-12-26 (both answer, panels 2-4 stay lit).
 *   - WS2812: pin 12, 6 LEDs. Buzzer: GPIO19 (tone()).
 *   - Buttons (input-only pins, external pull-ups assumed):
 *     34=up 35=down 36=enter 39=menu.
 *   - LittleFS: stock partition mounted read-only for /jpg, /gif, /html.
 *     Never format it (that would erase the stock artwork).
 *
 * Deploy: app1 at 0x200000 ONLY (stock app0 stays as fallback), with
 * app1_tool.py --state valid (see README_BUILD.md).
 */
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <Wire.h>
#include <TJpg_Decoder.h>
#include <AnimatedGIF.h>
#include <Adafruit_NeoPixel.h>
#include <TFT_eSPI.h>   // pins/freq from User_Setups/Setup99_HG6.h
#include "hg6_app0_index.h" // V1.0.9 index.html from app0.bin
#include "hg6_app0_js.h" // V1.0.9 javascript.js from app0.bin
#include "hg6_app0_css.h" // V1.0.9 style.css from app0.bin
#include <esp_ota_ops.h>
#include <time.h>
#include <sys/time.h>

// ---------------- board pins (confirmed unless marked) ----------------
#define PIN_DC   25
#define PIN_RST  26
#define PIN_BL_A 4    // LEDC PWM backlight (stock ch 15, 5 kHz, 8-bit)
#define PIN_BL_B 21   // second backlight gate, held LOW
#define PIN_SDA  21   // hypothesis - see header note
#define PIN_SCL  22   // hypothesis
#define PIN_BUZZER 19
#define PIN_WS2812 12
#define WS2812_COUNT 6
#define PIN_BTN_UP 34
#define PIN_BTN_DOWN 35
#define PIN_BTN_MENU 39
#define PIN_BTN_ENTER 36
#define I2C_ADDR_SHT3X 0x44
#define I2C_ADDR_DS3231 0x68

// Physical position 1..6 = CS (user-confirmed, DROM 0x3F42894c).
static const int CS[6] = {13, 15, 5, 14, 27, 33};
#define PANEL_W 80
#define PANEL_H 160
// Digit JPGs are exactly 80x160, so they are drawn at (0,0). GIFs are
// 80x80 and are drawn at (0,40).

static const char *AP_SSID = "HG6"; // stock open AP name
static const char *DEFAULT_NTP = "au.pool.ntp.org";
static const char *TZ_STRING = "AWST-8"; // Australia/Perth, no DST

// ---------------- state ---------------------------------------------
TFT_eSPI tft; // manual CS, one instance shared across all six panels
WebServer server(80);
Preferences prefs;
Adafruit_NeoPixel rgb(WS2812_COUNT, PIN_WS2812, NEO_GRB + NEO_KHZ800);
AnimatedGIF gif;
File gifFile;

String cfgSsid, cfgPass, cfgNtp;
int cfgTheme = 1;              // stock digit themes 1..9 (mode1..mode9)
uint8_t cfgDisplayMode = 4;    // 0 time, 1 temp/hum, 2 date, 3 GIF, 4 Time+Dash
uint8_t cfgBrightness = 200;   // LEDC duty 0..255 on GPIO4
uint8_t cfgLedMode = 0;        // 0 Off, 1 Static, 2 Breath, 3 Rainbow
uint32_t cfgLedColour = 0xFF8040;
uint16_t cfgLedSpeed = 1000;   // ms per breath/rainbow cycle
bool cfgCelsius = true, cfgHour12 = false;
bool cfgNightMode = false; uint8_t cfgNightBrightness = 20;
uint8_t cfgNightStartH = 23, cfgNightStartM = 0;
uint8_t cfgNightStopH = 6,  cfgNightStopM = 0;
bool cfgAlarmOn = false; uint8_t cfgAlarmH = 7, cfgAlarmM = 0;
bool cfgAlarmFired = false;
bool fsOk = false, wifiSta = false, timeValid = false;
bool sensorOk = false;
float lastTempC = NAN, lastHum = NAN;
uint32_t lastNtpSync = 0, lastSave = 0, lastDraw = 0, lastSensor = 0;
int lastDigits[6] = {-1, -1, -1, -1, -1, -1};
int lastModeDrawn = -1;
bool gifOpen = false;

struct Button { uint8_t pin; bool last; uint32_t changed; };
Button btnUp{PIN_BTN_UP, true, 0}, btnDown{PIN_BTN_DOWN, true, 0},
       btnMenu{PIN_BTN_MENU, true, 0}, btnEnter{PIN_BTN_ENTER, true, 0};

// ---------------- panel / backlight (proven driver) ------------------
static void hwReset() {
  digitalWrite(PIN_RST, HIGH); delay(10);
  digitalWrite(PIN_RST, LOW);  delay(10);
  digitalWrite(PIN_RST, HIGH); delay(150);
}
static void csSelectOne(int pin) {
  // Flush the async DMA tail BEFORE the CS pins change.
  tft.dmaWait();
  for (int i = 0; i < 6; i++) digitalWrite(CS[i], (CS[i] == pin) ? LOW : HIGH);
}
static void csReclaim() {
  for (int i = 0; i < 6; i++) {
    gpio_reset_pin((gpio_num_t)CS[i]);
    pinMode(CS[i], OUTPUT);
    digitalWrite(CS[i], HIGH);
  }
}
static void backlightOn() {
  gpio_reset_pin((gpio_num_t)PIN_BL_A); pinMode(PIN_BL_A, OUTPUT); digitalWrite(PIN_BL_A, LOW);
  gpio_reset_pin((gpio_num_t)PIN_BL_B); pinMode(PIN_BL_B, OUTPUT); digitalWrite(PIN_BL_B, LOW);
}
static void initPanels() {
  for (int i = 0; i < 6; i++) { pinMode(CS[i], OUTPUT); digitalWrite(CS[i], LOW); }
  pinMode(PIN_DC, OUTPUT);  digitalWrite(PIN_DC, HIGH);
  pinMode(PIN_RST, OUTPUT); digitalWrite(PIN_RST, HIGH);
  // TFT_eSPI owns VSPI; do NOT call the global SPI.begin() (HSPI).
  hwReset();
  tft.begin();
  tft.initDMA(); // without this pushPixels is a silent no-op
  tft.setRotation(0);
  csReclaim();
  // Long per-panel settle: short settles only reach panels 1, 5, 6.
  for (int p = 0; p < 6; p++) { csSelectOne(CS[p]); tft.fillScreen(TFT_WHITE); csSelectOne(-1); delay(3000); }
  for (int p = 0; p < 6; p++) { csSelectOne(CS[p]); tft.fillScreen(TFT_BLACK); csSelectOne(-1); delay(200); }
}
static void applyBacklight(const struct tm *t) {
  uint8_t duty = cfgBrightness;
  if (t && cfgNightMode) {
    int now = t->tm_hour * 60 + t->tm_min;
    int start = cfgNightStartH * 60 + cfgNightStartM;
    int stop  = cfgNightStopH * 60 + cfgNightStopM;
    bool active = (start < stop) ? (now >= start && now < stop) : (now >= start || now < stop);
    if (active && start != stop) duty = (uint8_t)((cfgNightBrightness * 255u) / 100u);
  }
  // With GPIO21 as SDA (idle high) the backlight is on when GPIO4 is
  // LOW (stage C/D test: duty 200 dim, duty 255 dark), so invert:
  // brightness 200 -> LEDC duty 55 (78% low = bright).
  uint8_t ledcDuty = (uint8_t)(255 - duty);
  static uint8_t lastDuty = 256;
  if (ledcDuty != lastDuty) { Serial.printf("applyBacklight brightness=%d ledcDuty=%d\n", (int)duty, (int)ledcDuty); lastDuty = ledcDuty; }
  ledcWriteChannel(1, ledcDuty); // channel 1 attached to GPIO4 in setup()
}

// ---------------- drawing -------------------------------------------
static void drawTextChar(int pos, char c) {
  // Fallback glyph for non-digit chars and missing JPGs. Text size 4
  // is 24x32 px, centred on an 80x160 panel at (28, 64).
  if (pos < 0 || pos > 5) return;
  csSelectOne(CS[pos]);
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(4);
  if (c == '.') { tft.fillCircle(40, 140, 8, TFT_WHITE); }
  else { tft.setCursor(28, 64); tft.print(c); }
  csSelectOne(-1);
}
static void drawDigitText(int pos, int digit) {
  drawTextChar(pos, (char)('0' + (digit % 10)));
}
static bool jpgBlock(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t *bitmap) {
  tft.pushImage(x, y, w, h, bitmap);
  return true;
}
static bool drawDigitJpg(int pos, int digit) {
  if (pos < 0 || pos > 5 || !fsOk) return false;
  String path = String("/jpg/mode") + cfgTheme + "_" + digit + ".jpg";
  if (!LittleFS.exists(path)) { Serial.printf("draw panel %d: %s MISSING\n", pos, path.c_str()); return false; }
  csSelectOne(CS[pos]);
  tft.fillScreen(TFT_BLACK);
  TJpgDec.setCallback(jpgBlock);
  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(true);
  bool ok = (TJpgDec.drawFsJpg(0, 0, path, LittleFS) == JDR_OK); // 80x160 == panel
  Serial.printf("draw panel %d digit %d -> %s\n", pos, digit, ok ? "jpg ok" : "jpg FAIL");
  csSelectOne(-1);
  return ok;
}
static void drawDigit(int pos, int digit) {
  if (drawDigitJpg(pos, digit)) return;
  drawDigitText(pos, digit);
}
static void drawCharSafe(int pos, char c) {
  if (c >= '0' && c <= '9') drawDigit(pos, c - '0');
  else drawTextChar(pos, c);
}
static void forceRedraw() { memset(lastDigits, -1, sizeof(lastDigits)); lastModeDrawn = -1; }

// GIF: 80x80 drawn at (0,40) on every panel.
static void *GIFOpenFile(const char *fname, int32_t *pSize) {
  gifFile = LittleFS.open(fname);
  if (!gifFile) return nullptr;
  *pSize = gifFile.size();
  return (void *)&gifFile;
}
static void GIFCloseFile(void *pHandle) { if (pHandle) static_cast<File *>(pHandle)->close(); }
static int32_t GIFReadFile(GIFFILE *pFile, uint8_t *pBuf, int32_t iLen) {
  int32_t n = iLen;
  if ((pFile->iSize - pFile->iPos) < iLen) n = pFile->iSize - pFile->iPos - 1;
  if (n <= 0) return 0;
  n = (int32_t)static_cast<File *>(pFile->fHandle)->read(pBuf, n);
  pFile->iPos = (int32_t)static_cast<File *>(pFile->fHandle)->position();
  return n;
}
static int32_t GIFSeekFile(GIFFILE *pFile, int32_t iPosition) {
  static_cast<File *>(pFile->fHandle)->seek(iPosition);
  pFile->iPos = (int32_t)static_cast<File *>(pFile->fHandle)->position();
  return pFile->iPos;
}
// Buffer the 80x80 GIF frame, then blit the identical frame to all six
// panels at once (line-by-line per-panel draws left panels out of sync).
static uint16_t gifFrameBuf[80 * 80];
static void GIFDraw(GIFDRAW *pDraw) {
  int x = pDraw->iX, y = pDraw->iY + pDraw->y, w = pDraw->iWidth;
  if (y < 0 || y >= 80 || x >= 80 || w < 1) return;
  if (x < 0) { w += x; x = 0; }
  if (x + w > 80) w = 80 - x;
  for (int i = 0; i < w; i++) {
    if (pDraw->ucHasTransparency && pDraw->pPixels[i] == pDraw->ucTransparent) continue;
    uint16_t px = pDraw->pPalette[pDraw->pPixels[i]];
    gifFrameBuf[y * 80 + x + i] = (px > 50) ? px : 0; // stock: near-black = transparent
  }
}
static int32_t gifAnimPos = 0; // stock: +10 px per decoded frame, wrap at 480
static void blitGifFrame() {
  // Slide the 80x80 sprite across the 480 px row (6 panels x 80 px),
  // as in stock 0x400D7520. Near-black pixels are transparent, so the
  // sprite composites over whatever is already on the panels.
  const int oy = 40; // centre the 80x80 frame on the 160-high panel
  int x0 = gifAnimPos;
  // Clear the sprite's previous footprint (80 px wide, on its old panels).
  int prevX = x0 - 10;
  if (prevX < 0) prevX = 0;
  for (int pi = prevX / 80; pi <= (prevX + 79) / 80 && pi < 6; pi++) {
    csSelectOne(CS[pi]);
    tft.fillRect(0, oy, 80, 80, TFT_BLACK);
  }
  // Draw the sprite, split across the panels it straddles.
  for (int pi = x0 / 80; pi <= (x0 + 79) / 80 && pi < 6; pi++) {
    int localX = x0 - pi * 80;
    int srcX = -localX;
    int w = 80 - (srcX > 0 ? srcX : 0);
    if (localX < 0) w = 80 + localX;
    if (w <= 0) continue;
    csSelectOne(CS[pi]);
    tft.pushImage(localX, oy, w, 80, gifFrameBuf + srcX * 80);
  }
  gifAnimPos += 10;
  if (gifAnimPos > 480) gifAnimPos = 0;
}
static bool openGif(uint8_t idx) {
  if (gifOpen) { gif.close(); gifOpen = false; }
  String path = String("/gif/") + idx + ".gif";
  if (!LittleFS.exists(path)) { Serial.printf("gif %s missing\n", path.c_str()); return false; }
  gif.begin(LITTLE_ENDIAN_PIXELS);
  if (!gif.open(path.c_str(), GIFOpenFile, GIFCloseFile, GIFReadFile, GIFSeekFile, GIFDraw)) { Serial.printf("gif %s open failed\n", path.c_str()); return false; }
  Serial.printf("gif %s opened\n", path.c_str());
  gifOpen = true;
  gifAnimPos = 0;
  for (int pi = 0; pi < 6; pi++) { csSelectOne(CS[pi]); tft.fillScreen(TFT_BLACK); }
  return true;
}
static void playGifFrame() {
  if (!gifOpen && !openGif(prefs.getUChar("gif", 1))) return;
  memset(gifFrameBuf, 0, sizeof(gifFrameBuf));
  int delayMs = 0;
  if (gif.playFrame(true, &delayMs) == 0) gifOpen = false;
  blitGifFrame();
  if (delayMs > 0) delay(delayMs);
}

static void drawSecondsDash(int pos, int digit);
static void drawTimeMode(const struct tm &t, bool force) {
  int d[6];
  int h = cfgHour12 ? ((t.tm_hour % 12) == 0 ? 12 : t.tm_hour % 12) : t.tm_hour;
  d[0] = h / 10; d[1] = h % 10; d[2] = t.tm_min / 10; d[3] = t.tm_min % 10;
  d[4] = t.tm_sec / 10; d[5] = t.tm_sec % 10;
  for (int i = 0; i < 4; i++)
    if (force || d[i] != lastDigits[i]) { drawDigit(i, d[i]); lastDigits[i] = d[i]; }
  // Panels 4-5 (seconds) in dash modes: small seconds + temp/hum.
  // 4 = Time+Dashboard (gauge arcs), 5 = Time+Digital (text readouts).
  if (cfgDisplayMode == 4 || cfgDisplayMode == 5) {
    if (force || d[4] != lastDigits[4] || d[5] != lastDigits[5] ||
        (millis() - lastSensor < 6000)) {
      drawSecondsDash(4, d[4]); drawSecondsDash(5, d[5]);
      lastDigits[4] = d[4]; lastDigits[5] = d[5];
    }
    return;
  }
  for (int i = 4; i < 6; i++)
    if (force || d[i] != lastDigits[i]) { drawDigit(i, d[i]); lastDigits[i] = d[i]; }
}
// Circular gauge: arc from -225deg to +45deg (270deg sweep), filled
// portion in cyan, remainder dim, value printed inside by the caller.
static void drawGauge(int cx, int cy, int r, float frac) {
  for (int a = 135; a <= 405; a += 6) { // 270deg sweep starting at 7:30
    float rad = a * PI / 180.0f;
    uint16_t col = ((a - 135) / 270.0f <= frac) ? TFT_CYAN : TFT_DARKGREY;
    tft.drawLine(cx + (int)(cos(rad) * (r - 5)), cy + (int)(sin(rad) * (r - 5)),
                 cx + (int)(cos(rad) * r), cy + (int)(sin(rad) * r), col);
  }
  tft.drawCircle(cx, cy, r + 2, TFT_DARKGREY);
}
// Time+Dash: panel 5 shows temperature, panel 6 shows humidity, with
// the small seconds digit below each.
static void drawSecondsDash(int pos, int digit) {
  if (pos < 0 || pos > 5) return;
  // Seconds digit in the selected theme, scaled to 50% and drawn in
  // the lower half of the panel so the gauge above stays readable.
  if (fsOk) {
    String path = String("/jpg/mode") + cfgTheme + "_" + digit + ".jpg";
    if (LittleFS.exists(path)) {
      csSelectOne(CS[pos]);
      tft.fillScreen(TFT_BLACK);
      TJpgDec.setCallback(jpgBlock);
      TJpgDec.setJpgScale(2); // 80x160 -> 40x80
      TJpgDec.setSwapBytes(true);
      if (TJpgDec.drawFsJpg(20, 80, path, LittleFS) == JDR_OK) {
        csSelectOne(-1);
        goto gauge;
      }
    }
  }
  csSelectOne(CS[pos]);
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(3);
  tft.setCursor(20, 96);
  tft.print((char)('0' + (digit % 10)));
gauge:
  csSelectOne(CS[pos]);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.setTextSize(2);
  char buf[16];
  if (cfgDisplayMode == 5) {
    // Time+Digital: plain digital readouts above the small seconds digit.
    tft.setTextSize(2);
    if (pos == 4 && !isnan(lastTempC)) {
      float shown = cfgCelsius ? lastTempC : (lastTempC * 9.0f / 5.0f + 32.0f);
      snprintf(buf, sizeof(buf), "%.1f%s", shown, cfgCelsius ? "C" : "F");
      tft.setCursor(8, 20); tft.print(buf);
    }
    if (pos == 5 && !isnan(lastHum)) {
      snprintf(buf, sizeof(buf), "%d%%RH", (int)lroundf(lastHum));
      tft.setCursor(8, 20); tft.print(buf);
    }
    csSelectOne(-1);
    return;
  }
  if (pos == 4 && !isnan(lastTempC)) {
    float shown = cfgCelsius ? lastTempC : (lastTempC * 9.0f / 5.0f + 32.0f);
    float frac = constrain((shown - (cfgCelsius ? 0.0f : 32.0f)) / (cfgCelsius ? 40.0f : 104.0f), 0.0f, 1.0f);
    drawGauge(40, 28, 26, frac);
    snprintf(buf, sizeof(buf), "%.0f", shown);
    tft.setCursor(30, 20); tft.print(buf);
    tft.setTextSize(1); tft.setCursor(30, 34); tft.print(cfgCelsius ? "C" : "F");
  }
  if (pos == 5 && !isnan(lastHum)) {
    float frac = constrain(lastHum / 100.0f, 0.0f, 1.0f);
    drawGauge(40, 28, 26, frac);
    snprintf(buf, sizeof(buf), "%.1f", lastHum);
    tft.setCursor(24, 20); tft.print(buf);
  }
  csSelectOne(-1);
}
static void drawTempHumMode(bool force) {
  char buf[16];
  if (isnan(lastTempC)) snprintf(buf, sizeof(buf), "----");
  else {
    float shown = cfgCelsius ? lastTempC : (lastTempC * 9.0f / 5.0f + 32.0f);
    shown = constrain(shown, 0.0f, 99.9f);
    snprintf(buf, sizeof(buf), "%.1f", shown); // e.g. "23.5" (4 panels)
  }
  char panelChars[4] = {'-', '-', '-', '-'};
  for (int i = 0; i < 4 && buf[i]; i++) panelChars[i] = buf[i];
  char humChars[2] = {'-', '-'};
  if (!isnan(lastHum)) snprintf(humChars, sizeof(humChars), "%02u", (unsigned)constrain((int)lroundf(lastHum), 0, 99));
  char all[6] = {panelChars[0], panelChars[1], panelChars[2], panelChars[3], humChars[0], humChars[1]};
  for (int i = 0; i < 6; i++)
    if (force || (int)(uint8_t)all[i] != lastDigits[i]) { drawCharSafe(i, all[i]); lastDigits[i] = (uint8_t)all[i]; }
}
static void drawDateMode(const struct tm &t, bool force) {
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d%02d%02d", t.tm_mday, t.tm_mon + 1, t.tm_year % 100);
  for (int i = 0; i < 6; i++)
    if (force || (int)(uint8_t)buf[i] != lastDigits[i]) { drawDigit(i, buf[i] - '0'); lastDigits[i] = (uint8_t)buf[i]; }
}
static void drawDisplay(const struct tm &t, bool force) {
  if (cfgDisplayMode != lastModeDrawn) force = true;
  lastModeDrawn = cfgDisplayMode;
  if (cfgDisplayMode == 0 || cfgDisplayMode == 4 || cfgDisplayMode == 5) drawTimeMode(t, force); // 4 = Dashboard, 5 = Digital
  else if (cfgDisplayMode == 1) drawTempHumMode(force);
  else if (cfgDisplayMode == 2) drawDateMode(t, force);
  else { if (force) for (int i = 0; i < 6; i++) { csSelectOne(CS[i]); tft.fillScreen(TFT_BLACK); } playGifFrame(); }
}
static void mountFs() {
  fsOk = LittleFS.begin(false); // never format: stock artwork lives here
  if (fsOk && !LittleFS.exists("/jpg/mode1_0.jpg")) fsOk = false;
  Serial.printf("LittleFS: %s\n", fsOk ? "mounted (stock graphics)" : "unavailable (text fallback)");
}

// ---------------- sensors / RTC (I2C hypothesis) ---------------------
static uint8_t bcdToDec(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }
static uint8_t decToBcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
static bool i2cPresent(uint8_t addr) { Wire.beginTransmission(addr); return Wire.endTransmission() == 0; }
static uint8_t shtCrc(const uint8_t *data, int len) {
  uint8_t crc = 0xFF;
  for (int i = 0; i < len; i++) { crc ^= data[i]; for (int j = 0; j < 8; j++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1); }
  return crc;
}
static bool readSht(float &tempC, float &hum) {
  Wire.beginTransmission(I2C_ADDR_SHT3X);
  Wire.write(0x2C); Wire.write(0x06); // high repeatability
  if (Wire.endTransmission() != 0) return false;
  delay(20);
  if (Wire.requestFrom(I2C_ADDR_SHT3X, 6) != 6) return false;
  uint8_t b[6]; for (int i = 0; i < 6; i++) b[i] = Wire.read();
  if (shtCrc(b, 2) != b[2] || shtCrc(b + 3, 2) != b[5]) return false;
  uint16_t rawT = ((uint16_t)b[0] << 8) | b[1], rawH = ((uint16_t)b[3] << 8) | b[4];
  tempC = -45.0f + 175.0f * rawT / 65535.0f;
  hum = 100.0f * rawH / 65535.0f;
  return true;
}
static bool rtcRead(struct tm &t) {
  Wire.beginTransmission(I2C_ADDR_DS3231); Wire.write(0x00);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(I2C_ADDR_DS3231, 7) != 7) return false;
  uint8_t b[7]; for (int i = 0; i < 7; i++) b[i] = Wire.read();
  t.tm_sec = bcdToDec(b[0] & 0x7F); t.tm_min = bcdToDec(b[1]);
  t.tm_hour = bcdToDec(b[2] & 0x3F); t.tm_wday = bcdToDec(b[3]) - 1;
  t.tm_mday = bcdToDec(b[4]); t.tm_mon = bcdToDec(b[5] & 0x1F) - 1;
  t.tm_year = bcdToDec(b[6]) + 100; t.tm_isdst = 0;
  return t.tm_year >= 120 && t.tm_mon >= 0 && t.tm_mon < 12 && t.tm_mday >= 1 && t.tm_mday <= 31;
}
static bool rtcWrite(const struct tm &t) {
  uint8_t b[7] = {decToBcd(t.tm_sec), decToBcd(t.tm_min), decToBcd(t.tm_hour),
                  decToBcd(t.tm_wday + 1), decToBcd(t.tm_mday),
                  decToBcd(t.tm_mon + 1), decToBcd((uint8_t)(t.tm_year - 100))};
  Wire.beginTransmission(I2C_ADDR_DS3231); Wire.write(0x00);
  for (int i = 0; i < 7; i++) Wire.write(b[i]);
  if (Wire.endTransmission() != 0) return false;
  Wire.beginTransmission(I2C_ADDR_DS3231); Wire.write(0x0F); Wire.write(0x00); // clear oscillator-stop
  return Wire.endTransmission() == 0;
}
static bool setSystemTimeFromRtc() {
  struct tm t = {};
  if (!rtcRead(t)) return false;
  time_t epoch = mktime(&t); if (epoch < 0) return false;
  struct timeval tv = {epoch, 0}; settimeofday(&tv, nullptr);
  timeValid = true; return true;
}
static bool setRtcFromSystem() {
  struct tm t = {}; if (!getLocalTime(&t, 1000)) return false;
  return rtcWrite(t);
}

// ---------------- WS2812 / buttons ----------------------------------
static uint32_t wheel(uint8_t pos) {
  uint8_t r = 0, g = 0, b = 0;
  if (pos < 85) { r = 255 - pos * 3; g = pos * 3; }
  else if (pos < 170) { pos -= 85; g = 255 - pos * 3; b = pos * 3; }
  else { pos -= 170; g = pos * 3; b = 255 - pos * 3; }
  return rgb.Color(r, g, b);
}
static void updateRgb() {
  static uint32_t last = 0; static uint16_t phase = 0;
  if (millis() - last < 40) return;
  last = millis(); phase += 8;
  for (int i = 0; i < WS2812_COUNT; i++) {
    uint32_t c = 0;
    switch (cfgLedMode) {
      case 1: c = cfgLedColour; break;
      case 2: { // breath
        uint16_t p = (uint16_t)(millis() % (cfgLedSpeed ? cfgLedSpeed : 1000));
        uint8_t v = (p < 500) ? (uint8_t)(p * 255 / 500) : (uint8_t)((1000 - p) * 255 / 500);
        c = rgb.Color(((cfgLedColour >> 16) & 0xFF) * v / 255,
                      ((cfgLedColour >> 8) & 0xFF) * v / 255, (cfgLedColour & 0xFF) * v / 255);
        break; }
      case 3: c = wheel((uint8_t)(phase + i * 42)); break;
      default: c = 0; break;
    }
    rgb.setPixelColor(i, c);
  }
  rgb.setBrightness(cfgBrightness);
  rgb.show();
}
static bool buttonPressed(Button &b) {
  bool now = digitalRead(b.pin);
  // 150 ms debounce: the input-only pads (34/35/36/39) have no internal
  // pull-up, so a floating pad must not retrigger every 30 ms.
  if (now != b.last && millis() - b.changed > 150) { b.changed = millis(); b.last = now; if (now == LOW) return true; }
  return false;
}
static void handleButtons() {
  // Menu button deliberately does not cycle the display mode: the
  // input-only pads (34/35/36/39) have no internal pull-up, so the
  // pin floats and a naive edge detector fires on its own.
  (void)btnMenu;
  if (buttonPressed(btnUp))   { cfgBrightness = min(255, cfgBrightness + 20); prefs.putUChar("bright", cfgBrightness); }
  if (buttonPressed(btnDown)) { cfgBrightness = max(0, cfgBrightness - 20);   prefs.putUChar("bright", cfgBrightness); }
  if (buttonPressed(btnEnter)) { cfgHour12 = !cfgHour12; prefs.putBool("hour12", cfgHour12); forceRedraw(); tone(PIN_BUZZER, 2000, 60); }
}

// ---------------- Wi-Fi / NTP ---------------------------------------
static void loadSavedTime() {
  uint64_t saved = prefs.getULong64("epoch", 0);
  if (saved < 1000000000ULL) return;
  struct timeval tv = {(time_t)saved, 0}; settimeofday(&tv, nullptr); timeValid = true;
}
static void saveTime() { time_t now = time(nullptr); if (now > 1000000000) prefs.putULong64("epoch", (uint64_t)now); }
static void connectWifi() {
  wifiSta = false;
  if (cfgSsid.length() == 0) {
    WiFi.mode(WIFI_AP); WiFi.softAP(AP_SSID);
    Serial.printf("WiFi AP: %s %s\n", AP_SSID, WiFi.softAPIP().toString().c_str()); return;
  }
  // STA first; if it does not come up in 15 s, keep BOTH up (AP_STA):
  // the config AP stays reachable and the STA radio keeps retrying, so
  // the clock joins the network when it appears (see loop()).
  WiFi.mode(WIFI_STA); WiFi.setHostname("hg6-clock");
  WiFi.begin(cfgSsid.c_str(), cfgPass.c_str());
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(250);
  if (WiFi.status() == WL_CONNECTED) {
    wifiSta = true;
    Serial.printf("WiFi STA: %s %s\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
  } else {
    WiFi.mode(WIFI_AP_STA); WiFi.softAP(AP_SSID);
    Serial.printf("WiFi STA not yet connected to %s; AP %s up, STA retrying\n",
                  cfgSsid.c_str(), WiFi.softAPIP().toString().c_str());
  }
}
static void pollWifi() {
  if (cfgSsid.length() == 0) return;
  if (!wifiSta) {
    if (WiFi.status() == WL_CONNECTED) {
      wifiSta = true;
      Serial.printf("WiFi STA: %s %s\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
      syncNtp();
    }
  } else if (WiFi.status() != WL_CONNECTED) {
    wifiSta = false;
    Serial.println("WiFi STA dropped; retrying in background");
  }
}
static bool tryNtpServer(const char *server) {
  configTzTime(TZ_STRING, server);
  struct tm t = {};
  return getLocalTime(&t, 10000);
}
static void syncNtp() {
  if (!wifiSta) return;
  Serial.printf("NTP server: %s\n", cfgNtp.c_str());
  bool ok = tryNtpServer(cfgNtp.c_str());
  if (!ok && strcmp(cfgNtp.c_str(), DEFAULT_NTP) != 0) {
    Serial.printf("NTP timeout on %s; trying %s\n", cfgNtp.c_str(), DEFAULT_NTP);
    ok = tryNtpServer(DEFAULT_NTP);
  }
  if (ok) {
    timeValid = true; lastNtpSync = millis(); saveTime();
    if (sensorOk) setRtcFromSystem();
    Serial.println("NTP synced");
  } else Serial.println("NTP timeout");
}

// ---------------- web UI --------------------------------------------
static String htmlEscape(const String &s) {
  String o = s; o.replace("&", "&amp;"); o.replace("<", "&lt;"); o.replace(">", "&gt;"); o.replace("\"", "&quot;"); return o;
}
static void handleRoot() {
  char tbuf[32] = "-"; struct tm t = {};
  if (getLocalTime(&t, 10)) strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", &t);
  String html = String(R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>HG6 Clock</title>
<style>body{font-family:system-ui,Arial;max-width:640px;margin:24px auto;padding:0 16px;background:#111;color:#eee}
input,select{width:100%;padding:8px;margin:4px 0 14px;background:#222;color:#eee;border:1px solid #444;border-radius:6px}
button{padding:10px 18px;background:#0a7;border:0;color:#fff;border-radius:6px;font-size:16px}
fieldset{border:1px solid #444;border-radius:8px;margin-bottom:18px}label{display:block;margin-top:8px}</style></head><body>
<h2>HG6 clock</h2><p id="st">time: %TIME% | %NET%</p>
<form method="post" action="/save"><fieldset><legend>Wi-Fi + NTP</legend>
<label>SSID</label><input name="ssid" value="%SSID%"><label>Password</label><input name="pass" type="password" value="%PASS%">
<label>NTP server</label><input name="ntp" value="%NTP%"><p>Leave SSID blank for the open AP <b>HG6CLOCK</b>. Timezone is Australia/Perth (AWST-8).</p></fieldset>
<fieldset><legend>Display</legend>
<label>Display mode</label><select name="displaymode"><option value="0">0 time</option><option value="1">1 temperature and humidity</option><option value="2">2 date</option><option value="3">3 GIF animation</option></select>
<label>Digit theme (1-9, live via /theme)</label><input name="theme" type="number" min="1" max="9" value="%THEME%">
<label>GIF (0-5)</label><input name="gif" type="number" min="0" max="5" value="%GIF%">
<label>Backlight brightness (0-255)</label><input name="bright" type="number" min="0" max="255" value="%BRIGHT%">
<label>LED mode (0 off, 1 static, 2 breath, 3 rainbow)</label><input name="ledmode" type="number" min="0" max="3" value="%LEDMODE%">
<label>LED colour (hex RRGGBB)</label><input name="ledcolour" value="%LEDCOLOUR%">
<label><input type="checkbox" name="celsius" value="1" %CELSIUS%> Celsius</label>
<label><input type="checkbox" name="hour12" value="1" %HOUR12%> 12-hour clock</label></fieldset>
<button type="submit">Save and restart</button></form>
<p><label>Digit theme (applies immediately, no reboot)</label>
<select id="livetheme" onchange="fetch('/themeselect?getstate='+(this.value-1))">
<option value="1">theme1</option><option value="2">theme2</option><option value="3">theme3</option><option value="4">theme4</option><option value="5">theme5</option><option value="6">theme6</option><option value="7">theme7</option><option value="8">theme8</option><option value="9">theme9</option><option value="10">custom (mode10)</option>
</select></p>
<p><button type="button" onclick="checkDigits()">Show digit 8 on all panels</button> <a style="color:#8df" href="/restart">Restart</a></p>
<script>document.getElementById('livetheme').value=%THEME%;function checkDigits(){fetch('/check').then(r=>r.text()).then(t=>document.getElementById('st').textContent=' '+t);}</script>
</body></html>)HTML");
  html.replace("%TIME%", tbuf);
  html.replace("%NET%", wifiSta ? String("Wi-Fi ") + WiFi.localIP().toString() : String("AP ") + AP_SSID);
  html.replace("%SSID%", htmlEscape(cfgSsid)); html.replace("%PASS%", htmlEscape(cfgPass));
  html.replace("%NTP%", htmlEscape(cfgNtp)); html.replace("%THEME%", String(cfgTheme));
  html.replace("%GIF%", String(prefs.getUChar("gif", 1)));
  html.replace("%BRIGHT%", String(cfgBrightness)); html.replace("%LEDMODE%", String(cfgLedMode));
  char col[8]; snprintf(col, sizeof(col), "%06X", cfgLedColour); html.replace("%LEDCOLOUR%", col);
  html.replace("%CELSIUS%", cfgCelsius ? "checked" : ""); html.replace("%HOUR12%", cfgHour12 ? "checked" : "");
  html.replace("<option value=\"0\">0 time</option>", String("<option value=\"0\"") + (cfgDisplayMode == 0 ? " selected" : "") + ">0 time</option>");
  html.replace("<option value=\"1\">1 temperature and humidity</option>", String("<option value=\"1\"") + (cfgDisplayMode == 1 ? " selected" : "") + ">1 temperature and humidity</option>");
  html.replace("<option value=\"2\">2 date</option>", String("<option value=\"2\"") + (cfgDisplayMode == 2 ? " selected" : "") + ">2 date</option><option value=\"4\"" + (cfgDisplayMode == 4 ? " selected" : "") + ">4 Time+Dash (time + temp/humidity)</option>");
  html.replace("<option value=\"3\">3 GIF animation</option>", String("<option value=\"3\"") + (cfgDisplayMode == 3 ? " selected" : "") + ">3 GIF animation</option>");
  server.send(200, "text/html", html);
}
static void handleSave() {
  if (server.hasArg("ssid")) cfgSsid = server.arg("ssid");
  if (server.hasArg("pass")) cfgPass = server.arg("pass");
  if (server.hasArg("ntp")) { cfgNtp = server.arg("ntp"); if (cfgNtp.length() == 0) cfgNtp = DEFAULT_NTP; }
  if (server.hasArg("theme")) cfgTheme = constrain(server.arg("theme").toInt(), 1, 10);
  if (server.hasArg("displaymode")) cfgDisplayMode = constrain(server.arg("displaymode").toInt(), 0, 4);
  if (server.hasArg("gif")) prefs.putUChar("gif", constrain(server.arg("gif").toInt(), 0, 5));
  if (server.hasArg("bright")) cfgBrightness = constrain(server.arg("bright").toInt(), 0, 255);
  if (server.hasArg("ledmode")) cfgLedMode = constrain(server.arg("ledmode").toInt(), 0, 3);
  if (server.hasArg("ledcolour")) { uint32_t v = strtoul(server.arg("ledcolour").c_str(), nullptr, 16); if (v <= 0xFFFFFF) cfgLedColour = v; }
  cfgCelsius = server.hasArg("celsius"); cfgHour12 = server.hasArg("hour12");
  prefs.putString("ssid", cfgSsid); prefs.putString("pass", cfgPass); prefs.putString("ntp", cfgNtp);
  prefs.putInt("theme", cfgTheme); prefs.putUChar("displaymode", cfgDisplayMode);
  prefs.putUChar("bright", cfgBrightness); prefs.putUChar("ledmode", cfgLedMode);
  prefs.putUInt("ledcolour", cfgLedColour); prefs.putBool("celsius", cfgCelsius); prefs.putBool("hour12", cfgHour12);
  server.send(200, "text/plain", "saved; restarting"); delay(500); ESP.restart();
}
// Reconnect STA live (no reboot): join cfgSsid, fall back to AP+STA.
static void reconnectSta() {
  wifiSta = false;
  if (cfgSsid.length() == 0) {
    WiFi.mode(WIFI_AP); WiFi.softAP(AP_SSID);
    Serial.printf("WiFi AP: %s %s\n", AP_SSID, WiFi.softAPIP().toString().c_str()); return;
  }
  WiFi.mode(WIFI_STA); WiFi.setHostname("hg6-clock");
  WiFi.begin(cfgSsid.c_str(), cfgPass.c_str());
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(250);
  if (WiFi.status() == WL_CONNECTED) {
    wifiSta = true;
    Serial.printf("WiFi STA: %s %s\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
    syncNtp();
  } else {
    WiFi.mode(WIFI_AP_STA); WiFi.softAP(AP_SSID);
    Serial.printf("WiFi STA not yet connected to %s; AP %s up, STA retrying\n",
                  cfgSsid.c_str(), WiFi.softAPIP().toString().c_str());
  }
}
// GET /wifi?ssid=X&pass=Y  - save Wi-Fi, reconnect live (no reboot).
static void handleWifi() {
  if (server.hasArg("ssid")) cfgSsid = server.arg("ssid");
  if (server.hasArg("pass")) cfgPass = server.arg("pass");
  prefs.putString("ssid", cfgSsid); prefs.putString("pass", cfgPass);
  server.send(200, "text/plain", "wifi saved; reconnecting");
  delay(200); reconnectSta();
}
// GET /connect?new_ssid=X&password=Y  (stock indexwifi.html form).
static void handleConnect() {
  if (server.hasArg("new_ssid")) cfgSsid = server.arg("new_ssid");
  if (server.hasArg("password")) cfgPass = server.arg("password");
  if (server.hasArg("ssid")) cfgSsid = server.arg("ssid");
  if (server.hasArg("pass")) cfgPass = server.arg("pass");
  prefs.putString("ssid", cfgSsid); prefs.putString("pass", cfgPass);
  server.send(200, "text/html", "<html><body>Wi-Fi saved, reconnecting... <a href='/'>Settings</a></body></html>");
  delay(200); reconnectSta();
}
// GET /ntp?server=HOST  - save NTP server; sync now if STA is up, else on boot.
static void handleNtp() {
  if (server.hasArg("server")) { cfgNtp = server.arg("server"); if (cfgNtp.length() == 0) cfgNtp = DEFAULT_NTP; }
  prefs.putString("ntp", cfgNtp);
  if (wifiSta) syncNtp();
  server.send(200, "text/plain", String("ntp=") + cfgNtp);
}
// GET /scanwifi - nearby networks as <option> elements (stock wifi_list).
static void handleScanWifi() {
  int n = WiFi.scanNetworks();
  String out;
  for (int i = 0; i < n; i++)
    out += "<option value='" + htmlEscape(WiFi.SSID(i)) + "'>" + htmlEscape(WiFi.SSID(i)) + " (" + String(WiFi.RSSI(i)) + ")</option>\n";
  if (n == 0) out = "<option value=''>no networks found</option>\n";
  server.send(200, "text/html", out);
}
static void handleTheme() {
  // Live, no reboot: /theme?theme=1..10 or /theme?getstate=0..9 (stock UI).
  if (server.hasArg("theme")) {
    int th = server.arg("theme").toInt();
    if (th >= 1 && th <= 10) { cfgTheme = th; prefs.putInt("theme", cfgTheme); forceRedraw(); }
  } else if (server.hasArg("getstate")) {
    int th = server.arg("getstate").toInt() + 1;
    if (th >= 1 && th <= 10) { cfgTheme = th; prefs.putInt("theme", cfgTheme); forceRedraw(); }
  }
  server.send(200, "text/plain", String("theme=") + cfgTheme);
}
static void handleCheck() {
  for (int i = 0; i < 6; i++) { drawDigit(i, 8); lastDigits[i] = 8; }
  server.send(200, "text/plain", String("check theme=") + cfgTheme + " fs=" + (fsOk ? "jpg" : "text"));
}
static void handleStatus() {
  char tbuf[32] = "--"; struct tm t = {};
  if (getLocalTime(&t, 10)) strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", &t);
  String j = "{\"sta\":" + String(wifiSta ? "true" : "false");
  j += ",\"ip\":\"" + (wifiSta ? WiFi.localIP().toString() : String("")) + "\"";
  j += ",\"apip\":\"" + WiFi.softAPIP().toString() + "\"";
  j += ",\"time\":\"" + String(tbuf) + "\"";
  j += ",\"ssid\":\"" + htmlEscape(cfgSsid) + "\"";
  j += ",\"ntpServer\":\"" + htmlEscape(cfgNtp) + "\"";
  j += ",\"ntp\":\"" + String(timeValid ? "synced" : "waiting") + "\"";
  j += ",\"sensor\":" + String(sensorOk ? "true" : "false");
  j += ",\"temp\":" + String(isnan(lastTempC) ? 0 : lastTempC, 1);
  j += ",\"hum\":" + String(isnan(lastHum) ? 0 : lastHum, 1);
  j += ",\"displaymode\":" + String(cfgDisplayMode) + ",\"theme\":" + String(cfgTheme) + "}";
  server.send(200, "application/json", j);
}
static void setFromGetstate(uint8_t &target, uint8_t lo, uint8_t hi, const char *prefKey) {
  if (server.hasArg("getstate")) { target = constrain(server.arg("getstate").toInt(), lo, hi); prefs.putUChar(prefKey, target); forceRedraw(); }
  server.send(200, "text/plain", String(target));
}
static void boolFromGetstate(bool &target, const char *prefKey) {
  if (server.hasArg("getstate")) { target = (server.arg("getstate").toInt() != 0); prefs.putBool(prefKey, target); }
  server.send(200, "text/plain", target ? "1" : "0");
}
static void handleStaticFile(const char *path) {
  if (LittleFS.exists(path)) { File f = LittleFS.open(path, "r"); if (f) { server.streamFile(f, "application/octet-stream"); f.close(); return; } }
  server.send(404, "text/plain", "not found");
}
// GET / - stock V1.0.9 settings page from app0.bin.
static void handleIndex() {
  server.send_P(200, "text/html", INDEX_APP0);
}
static void handleHomeNum() { // app0-extract JS polls /home?num=N
  int num = server.arg("num").toInt(); String out;
  struct tm t = {};
  bool haveTime = getLocalTime(&t, 10);
  switch (num) {
    case 1: out = String(cfgDisplayMode); break; // display 0-2
    case 2: out = String(cfgTheme - 1); break; // theme select 0..9
    case 3: out = String(prefs.getUChar("gif", 1)); break; // gif 0..6
    case 4: out = haveTime ? String(t.tm_year + 1900 - 2000) : "0"; break; // year-2000
    case 5: out = haveTime ? String(t.tm_mon + 1) : "1"; break;
    case 6: out = haveTime ? String(t.tm_mday) : "1"; break;
    case 7: out = haveTime ? String(t.tm_hour) : "0"; break;
    case 8: out = haveTime ? String(t.tm_min) : "0"; break;
    case 9: out = haveTime ? String(t.tm_sec) : "0"; break;
    case 10: out = cfgHour12 ? "true" : "false"; break; // switch12_24
    case 11: out = prefs.getBool("timefromt", false) ? "true" : "false"; break;
    case 12: out = cfgCelsius ? "true" : "false"; break;
    case 13: out = cfgAlarmOn ? "true" : "false"; break;
    case 14: out = String(cfgAlarmH); break;
    case 15: out = String(cfgAlarmM); break;
    case 16: out = String(cfgLedMode); break;
    case 17: out = String(cfgBrightness); break; // ws2812brightness range
    case 18: out = String(cfgLedSpeed); break; // ws2812speed range
    case 19: out = String(cfgBrightness); break; // screen range
    case 20: out = cfgNightMode ? "true" : "false"; break;
    case 21: out = String(cfgNightStartH); break;
    case 22: out = String(cfgNightStartM); break;
    case 23: out = String(cfgNightStopH); break;
    case 24: out = String(cfgNightStopM); break;
    case 25: out = String(cfgNightBrightness); break;
    default: out = ""; break;
  }
  server.send(200, "text/plain", out);
}
static void confirmOtaIfPending() {
  const esp_partition_t *p = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  if (p && esp_ota_get_state_partition(p, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
    esp_ota_mark_app_valid_cancel_rollback();
    Serial.println("OTA image marked valid");
  }
}

// ---------------- setup / loop --------------------------------------
void setup() {
  Serial.begin(115200); delay(300);
  Serial.println("\nHG6 customer firmware (app1)");
  setenv("TZ", TZ_STRING, 1); tzset();

  prefs.begin("hg6cust", false);
  cfgSsid = prefs.getString("ssid", ""); cfgPass = prefs.getString("pass", "");
  cfgNtp = prefs.getString("ntp", DEFAULT_NTP); if (cfgNtp.length() == 0) cfgNtp = DEFAULT_NTP;
  // One-time migration from hg6_clock's namespace: keep the network /
  // NTP the user already configured there instead of dropping to AP.
  if (cfgSsid.length() == 0) {
    Preferences legacy; legacy.begin("hg6clock", true);
    String lSsid = legacy.getString("ssid", ""), lPass = legacy.getString("pass", "");
    String lNtp = legacy.getString("ntp", "");
    legacy.end();
    if (lSsid.length() > 0) {
      cfgSsid = lSsid; cfgPass = lPass;
      if (lNtp.length() > 0) cfgNtp = lNtp;
      prefs.putString("ssid", cfgSsid); prefs.putString("pass", cfgPass); prefs.putString("ntp", cfgNtp);
      Serial.printf("WiFi: migrated %s from hg6_clock\n", cfgSsid.c_str());
    }
  }
  Serial.printf("WiFi config: ssid='%s' ntp='%s'\n", cfgSsid.c_str(), cfgNtp.c_str());
  Serial.printf("Brightness: cfgBrightness=%d nightMode=%d displayMode=%d theme=%d\n",
                (int)cfgBrightness, (int)cfgNightMode, (int)cfgDisplayMode, (int)cfgTheme);
  cfgTheme = prefs.getInt("theme", 1); if (cfgTheme < 1 || cfgTheme > 10) cfgTheme = 1;
  cfgDisplayMode = prefs.getUChar("displaymode", 4); // Time+Dash, like stock
  if (!prefs.getBool("v2", false)) { cfgDisplayMode = 4; prefs.putUChar("displaymode", 4); prefs.putBool("v2", true); }
#ifdef HG6_FORCE_GIF_TEST
  cfgDisplayMode = 3; // test build only
#endif
  cfgBrightness = prefs.getUChar("bright", 200);
  cfgLedMode = prefs.getUChar("ledmode", 0); cfgLedColour = prefs.getUInt("ledcolour", 0xFF8040);
  cfgLedSpeed = prefs.getUShort("ledspeed", 1000);
  cfgCelsius = prefs.getBool("celsius", true); cfgHour12 = prefs.getBool("hour12", false);
  cfgNightMode = prefs.getBool("nightmode", false); cfgNightBrightness = prefs.getUChar("nightbright", 20);
  cfgNightStartH = prefs.getUChar("nightsh", 23); cfgNightStartM = prefs.getUChar("nightsm", 0);
  cfgNightStopH = prefs.getUChar("nighteh", 6);   cfgNightStopM = prefs.getUChar("nightem", 0);
  cfgAlarmOn = prefs.getBool("alarmon", false); cfgAlarmH = prefs.getUChar("alarmh", 7);
  cfgAlarmM = prefs.getUChar("alarmm", 0);

  backlightOn();
  Serial.println("stage: panels");
  initPanels(); // includes the 3 s per-panel settle; takes ~20 s by design
  confirmOtaIfPending(); // panels proven - confirm before Wi-Fi/NTP

  mountFs();

  // I2C after the display is up: GPIO21 (SDA hypothesis) is also a
  // gpio_seq pin, so log the scan and let the user verify the result.
  Wire.begin(PIN_SDA, PIN_SCL); Wire.setClock(100000);
  Serial.printf("I2C: SHT3x(0x44)=%d DS3231(0x68)=%d\n", i2cPresent(I2C_ADDR_SHT3X), i2cPresent(I2C_ADDR_DS3231));
  sensorOk = i2cPresent(I2C_ADDR_DS3231);

  // LEDC backlight on GPIO4 (channel 1 in core 3; stock used ch 15).
  // Inverted: backlight is on when GPIO4 is low (see applyBacklight).
  ledcAttachChannel(PIN_BL_A, 5000, 8, 1);
  ledcWriteChannel(1, (uint8_t)(255 - cfgBrightness));
  // Deliberately do NOT re-drive GPIO21 LOW here: Wire.begin() just made
  // it SDA. If the scan above found a sensor, 21 is the bus; if panels
  // 2-4 go dark, 21 was a backlight gate and SDA is another pin.

  // Input-only pads (34/35/39/36): use internal pull-ups - floating pads
  // otherwise read LOW constantly and the menu button cycles the mode.
  pinMode(PIN_BTN_UP, INPUT_PULLUP); pinMode(PIN_BTN_DOWN, INPUT_PULLUP);
  pinMode(PIN_BTN_MENU, INPUT_PULLUP); pinMode(PIN_BTN_ENTER, INPUT_PULLUP);
  rgb.begin(); rgb.setBrightness(cfgBrightness); rgb.clear(); rgb.show();

  // Time priority: DS3231 -> saved epoch -> NTP (overwrites both).
  setSystemTimeFromRtc();
  loadSavedTime();

  Serial.println("stage: wifi");
  connectWifi();
  server.on("/", HTTP_GET, handleIndex); // stock /html/index.html
  server.on("/config", HTTP_GET, handleRoot); // our Wi-Fi/NTP form
  server.on("/save", HTTP_POST, handleSave);
  server.on("/wifi", HTTP_GET, handleWifi);
  server.on("/connect", HTTP_GET, handleConnect); // stock indexwifi form
  server.on("/wifi-page", HTTP_GET, []() { handleStaticFile("/html/indexwifi.html"); });
  server.on("/led-state", HTTP_GET, []() {
    if (server.hasArg("getstate")) { cfgCelsius = (server.arg("getstate").toInt() != 0); prefs.putBool("celsius", cfgCelsius); }
    server.send(200, "application/json", String("{\"state\":") + (cfgCelsius ? "true" : "false") + "}");
  });
  server.on("/hourtime-state", HTTP_GET, []() { if (server.hasArg("getstate")) { cfgHour12 = (server.arg("getstate").toInt() != 0); prefs.putBool("hour12", cfgHour12); forceRedraw(); } server.send(200, "text/plain", "ok"); });
  server.on("/Mile-state", HTTP_GET, []() { server.send(200, "text/plain", "ok"); });
  server.on("/post-timezone-offset", HTTP_GET, []() { server.send(200, "text/plain", "ok"); });
  server.on("/sync-with-phone", HTTP_GET, []() { server.send(200, "text/plain", "ok"); });
  server.on("/keysound", HTTP_GET, []() { server.send(200, "text/plain", "ok"); });
  server.on("/timefromt", HTTP_GET, []() { server.send(200, "text/plain", "ok"); });
  server.on("/updateCity", HTTP_GET, []() { if (server.hasArg("city")) prefs.putString("city", server.arg("city")); server.send(200, "text/plain", "ok"); });
  server.on("/ws2812", HTTP_POST, []() { server.send(200, "text/plain", "ok"); });
  server.on("/led", HTTP_POST, []() { server.send(200, "text/plain", "ok"); });
  server.on("/ntp", HTTP_GET, handleNtp);
  server.on("/scanwifi", HTTP_GET, handleScanWifi);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/theme", HTTP_GET, handleTheme);
  server.on("/check", HTTP_GET, handleCheck);
  server.on("/restart", HTTP_GET, []() { server.send(200, "text/plain", "restarting"); delay(300); ESP.restart(); });
  server.on("/home", HTTP_GET, handleHomeNum);
  server.on("/display", HTTP_GET, []() { // web values: 0 Only Time, 1 Dashboard, 2 Digital
    if (server.hasArg("getstate")) {
      int v = server.arg("getstate").toInt();
      cfgDisplayMode = (v == 0) ? 0 : (v == 1) ? 4 : (v == 2) ? 5 : cfgDisplayMode;
      prefs.putUChar("displaymode", cfgDisplayMode); forceRedraw();
    }
    server.send(200, "text/plain", String(cfgDisplayMode == 0 ? 0 : cfgDisplayMode == 4 ? 1 : 2));
  });
  server.on("/themeselect", HTTP_GET, []() { // stock select: 0..9 -> theme 1..10, live, no reboot
    if (server.hasArg("getstate")) { cfgTheme = constrain(server.arg("getstate").toInt() + 1, 1, 10); prefs.putInt("theme", cfgTheme); forceRedraw(); }
    server.send(200, "text/plain", String(cfgTheme - 1));
  });
  server.on("/giflist", HTTP_GET, []() { uint8_t g = prefs.getUChar("gif", 1); if (server.hasArg("getstate")) { g = constrain(server.arg("getstate").toInt(), 0, 5); prefs.putUChar("gif", g); cfgDisplayMode = 3; prefs.putUChar("displaymode", 3); if (gifOpen) { gif.close(); gifOpen = false; } forceRedraw(); } server.send(200, "text/plain", String(g)); });
  server.on("/save", HTTP_GET, []() { // stock JS: /save?option=N selects a GIF and switches to animation mode
    if (server.hasArg("option")) { uint8_t g = constrain(server.arg("option").toInt(), 0, 5); prefs.putUChar("gif", g); cfgDisplayMode = 3; prefs.putUChar("displaymode", 3); if (gifOpen) { gif.close(); gifOpen = false; } forceRedraw(); }
    server.send(200, "text/plain", "ok");
  });
  server.on("/timeformat", HTTP_GET, []() { if (server.hasArg("option")) { cfgDisplayMode = constrain(server.arg("option").toInt(), 0, 4); prefs.putUChar("displaymode", cfgDisplayMode); forceRedraw(); } server.send(200, "text/plain", "ok"); });
  server.on("/photo-setting", HTTP_GET, []() { handleStaticFile("/html/photo-setting.html"); });
  server.on("/switch12_24", HTTP_GET, []() { boolFromGetstate(cfgHour12, "hour12"); forceRedraw(); });
  server.on("/Celsius", HTTP_GET, []() { boolFromGetstate(cfgCelsius, "celsius"); });
  server.on("/Alarmopen", HTTP_GET, []() { boolFromGetstate(cfgAlarmOn, "alarmon"); });
  server.on("/alarmhour", HTTP_GET, []() { if (server.hasArg("getstate")) { cfgAlarmH = constrain(server.arg("getstate").toInt(), 0, 23); prefs.putUChar("alarmh", cfgAlarmH); } server.send(200, "text/plain", String(cfgAlarmH)); });
  server.on("/alarmminute", HTTP_GET, []() { if (server.hasArg("getstate")) { cfgAlarmM = constrain(server.arg("getstate").toInt(), 0, 59); prefs.putUChar("alarmm", cfgAlarmM); } server.send(200, "text/plain", String(cfgAlarmM)); });
  server.on("/lightmode", HTTP_GET, []() { setFromGetstate(cfgLedMode, 0, 3, "ledmode"); });
  server.on("/Ws2812", HTTP_GET, []() { if (server.hasArg("ledBrightness")) { cfgBrightness = constrain(server.arg("ledBrightness").toInt(), 0, 255); prefs.putUChar("bright", cfgBrightness); } server.send(200, "text/plain", "ok"); });
  server.on("/Ws2812Speed", HTTP_GET, []() { if (server.hasArg("speed")) { cfgLedSpeed = constrain(server.arg("speed").toInt(), 100, 65535); prefs.putUShort("ledspeed", cfgLedSpeed); } server.send(200, "text/plain", "ok"); });
  server.on("/updateLEDBrightness", HTTP_GET, []() { if (server.hasArg("ledBrightness")) { cfgBrightness = constrain(server.arg("ledBrightness").toInt(), 0, 255); prefs.putUChar("bright", cfgBrightness); } server.send(200, "text/plain", "ok"); });
  for (int n = 0; n < 6; n++) {
    String route = String("/sendColor") + n;
    server.on(route.c_str(), HTTP_GET, [n]() {
      if (server.hasArg("r") && server.hasArg("g") && server.hasArg("b")) {
        cfgLedColour = rgb.Color(constrain(server.arg("r").toInt(), 0, 255), constrain(server.arg("g").toInt(), 0, 255), constrain(server.arg("b").toInt(), 0, 255));
        prefs.putUInt("ledcolour", cfgLedColour);
      }
      server.send(200, "text/plain", "ok");
    });
  }
  server.on("/Nightmode", HTTP_GET, []() { boolFromGetstate(cfgNightMode, "nightmode"); });
  server.on("/starttimeh", HTTP_GET, []() { if (server.hasArg("getstate")) { cfgNightStartH = constrain(server.arg("getstate").toInt(), 0, 23); prefs.putUChar("nightsh", cfgNightStartH); } server.send(200, "text/plain", String(cfgNightStartH)); });
  server.on("/starttimem", HTTP_GET, []() { if (server.hasArg("getstate")) { cfgNightStartM = constrain(server.arg("getstate").toInt(), 0, 59); prefs.putUChar("nightsm", cfgNightStartM); } server.send(200, "text/plain", String(cfgNightStartM)); });
  server.on("/stoptimeh", HTTP_GET, []() { if (server.hasArg("getstate")) { cfgNightStopH = constrain(server.arg("getstate").toInt(), 0, 23); prefs.putUChar("nighteh", cfgNightStopH); } server.send(200, "text/plain", String(cfgNightStopH)); });
  server.on("/stoptimem", HTTP_GET, []() { if (server.hasArg("getstate")) { cfgNightStopM = constrain(server.arg("getstate").toInt(), 0, 59); prefs.putUChar("nightem", cfgNightStopM); } server.send(200, "text/plain", String(cfgNightStopM)); });
  server.on("/NightBrightness", HTTP_GET, []() { if (server.hasArg("getstate")) { cfgNightBrightness = constrain(server.arg("getstate").toInt(), 0, 99); prefs.putUChar("nightbright", cfgNightBrightness); } server.send(200, "text/plain", String(cfgNightBrightness)); });
  server.on("/javascript.js", HTTP_GET, []() { server.send_P(200, "text/javascript", JS_APP0); });
  server.on("/style.css", HTTP_GET, []() { server.send_P(200, "text/css", CSS_APP0); });
  server.on("/html/index.html", HTTP_GET, []() { handleStaticFile("/html/index.html"); });
  server.on("/photo-setting.html", HTTP_GET, []() { handleStaticFile("/html/photo-setting.html"); });
  server.on("/indexwifi.html", HTTP_GET, []() { handleStaticFile("/html/indexwifi.html"); });
  server.on("/indexkey.html", HTTP_GET, []() { handleStaticFile("/html/indexkey.html"); });
  server.on("/start.jpg", HTTP_GET, []() { handleStaticFile("/start.jpg"); });
  server.on("/littlefs", HTTP_GET, []() { server.send(200, "text/plain", "LittleFS ok"); });
  server.on("/startup", HTTP_GET, []() { server.send(200, "text/plain", "ok"); });
  server.on("/ledc", HTTP_GET, []() { server.send(200, "text/plain", "ok"); });
  server.onNotFound([]() { server.send(404, "text/plain", "not found"); });
  server.begin();

  Serial.println("stage: ntp");
  syncNtp();

  struct tm t = {};
  if (!getLocalTime(&t, 10)) {
    time_t now = time(nullptr);
    if (now > 1000000000) localtime_r(&now, &t); else memset(&t, 0, sizeof(t));
  }
  Serial.printf("stage: first draw (fsOk=%d haveTime=%d)\n", (int)fsOk, (int)getLocalTime(&t, 100));
  drawDisplay(t, true);
  Serial.println("stage: first draw done");
  confirmOtaIfPending();
  Serial.println("HG6 customer firmware ready");
}
void loop() {
  server.handleClient();
  pollWifi(); // join STA when it appears; sync NTP on (re)connect
  handleButtons();
  struct tm t = {};
  bool haveTime = getLocalTime(&t, 10);
  if (!haveTime) { time_t now = time(nullptr); if (now > 1000000000) localtime_r(&now, &t); }
  if (haveTime) applyBacklight(&t);
  if (haveTime && cfgAlarmOn && t.tm_hour == cfgAlarmH && t.tm_min == cfgAlarmM && !cfgAlarmFired) {
    cfgAlarmFired = true;
    for (int i = 0; i < 3; i++) { tone(PIN_BUZZER, 2000, 150); delay(200); noTone(PIN_BUZZER); delay(100); }
  }
  if (haveTime && (t.tm_min != cfgAlarmM || t.tm_hour != cfgAlarmH)) cfgAlarmFired = false;

  if (millis() - lastSensor >= 5000) {
    lastSensor = millis();
    float tc, hh;
    if (readSht(tc, hh)) { lastTempC = tc; lastHum = hh; if (cfgDisplayMode == 1) forceRedraw(); }
  }
  if (cfgDisplayMode == 3) {
    playGifFrame();
  } else if (millis() - lastDraw >= 1000) {
    lastDraw = millis();
    if (haveTime) drawDisplay(t, false);
  }
  updateRgb();
  if (wifiSta && lastNtpSync && millis() - lastNtpSync > 6UL * 3600UL * 1000UL) syncNtp();
  if (millis() - lastSave >= 600000UL) { lastSave = millis(); saveTime(); }
  delay(2);
}
