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
#include "hg6_app0_js.h" // V1.0.9 javascript.js from app0.bin
#include "hg6_app0_css.h" // V1.0.9 style.css from app0.bin
#include "hg6_compact_ui.h" // small settings page served at /
#include <esp_ota_ops.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <stdarg.h>
#include <nvs_flash.h>
#include <esp_task_wdt.h>
#include <HTTPClient.h>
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

// Sprite overlay geometry, matching stock 0x400D7520: one 80x80 GIF frame
// slides along the 480 px row of six panels and is composited *over* the
// picture that is already there (never over a black box).
// (GIF_W / GIF_H / GIF_Y / GIF_STEP / GIF_SPAN are defined next to PANEL_W.)
#define GIF_W     80
#define GIF_H     80
static int gifY = 80;           // sprite band top: 0 = top, 40 = middle, 80 = bottom
#define GIF_Y gifY               // band top (variable, see cfgGifPos)
#define GIF_STEP  5               // px advanced per decoded frame (small = smooth)
#define GIF_SPAN  (6 * 80)        // 480 px = the six panels end to end

// 480x80 base image of the sprite band, in panel byte order (RGB565 LE).
// Captured whenever a panel is drawn, so the sprite can be erased by
// repainting what was underneath it.
static uint16_t *gifBand = nullptr;
static int csActive = -1;         // panel index currently selected by CS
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
uint8_t cfgLedBrightness = 128; // WS2812 brightness (separate from the screen!)
uint8_t cfgLedMode = 0;        // 0 Off, 1 Static, 2 Breath, 3 Rainbow
uint32_t cfgLedColour = 0xFF8040;
uint16_t cfgLedSpeed = 1000;   // ms per breath/rainbow cycle
bool cfgCelsius = true, cfgHour12 = false;
bool cfgGifOn = true;          // animate the selected /gif/N.gif over the clock
// How long the sprite takes to cross all six panels, in ms. Pacing is derived
// from this, so slowing the animation down also frees CPU for the web server.
uint16_t cfgGifPassMs = 5000;
uint8_t  cfgGifPos = 2;       // sprite band: 0 top, 1 middle, 2 bottom
bool     cfgGifRand = false;   // rotate through the animations
uint8_t  cfgGifLoops = 3;     // passes before switching to another one
uint16_t cfgGifGapMs = 0;     // pause after the sprite leaves the last panel
bool cfgDateMDY = false;       // date order on the panels: true = MM/DD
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

// ---------------- serial log ring buffer ------------------------------
// Every log line is also kept in RAM so a hidden page (/serial) can show the
// console without a serial cable. logf()/logln() replace logf()/
// logln(); Serial.begin() still goes to the real UART.
#define LOG_RING 3072
static char     logRing[LOG_RING];
static volatile uint16_t logHead = 0;      // next write position
static volatile uint16_t logUsed = 0;      // bytes valid (<= LOG_RING)
static void logRingAdd(const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    logRing[logHead] = s[i];
    logHead = (uint16_t)((logHead + 1) % LOG_RING);
    if (logUsed < LOG_RING) logUsed++;
  }
}
static void logf(const char *fmt, ...) {
  char tmp[192];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if (n > (int)sizeof(tmp) - 1) n = (int)sizeof(tmp) - 1;
  Serial.write((const uint8_t *)tmp, (size_t)n);
  logRingAdd(tmp, (size_t)n);
}
static void logln(const char *s) { logf("%s\n", s); }

// ---------------- panel / backlight (proven driver) ------------------
static void hwReset() {
  digitalWrite(PIN_RST, HIGH); delay(10);
  digitalWrite(PIN_RST, LOW);  delay(10);
  digitalWrite(PIN_RST, HIGH); delay(150);
}
static void csSelectOne(int pin) {
  // Flush the async DMA tail BEFORE the CS pins change.
  tft.dmaWait();
  csActive = -1;
  for (int i = 0; i < 6; i++) {
    bool sel = (CS[i] == pin);
    digitalWrite(CS[i], sel ? LOW : HIGH);
    if (sel) csActive = i;
  }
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
  // The panels are write-only here, so one that misses its init table cannot be
  // detected - it just stays dark. Give every panel several chances to latch it.
  delay(400);                    // let the ST7735s finish their own power-on reset
  // TFT_eSPI owns VSPI; do NOT call the global SPI.begin() (HSPI).
  hwReset();
  delay(120);
  hwReset();                     // second reset pulse
  tft.begin();
  delay(60);
  tft.begin();                   // and the init table twice
  tft.initDMA(); // without this pushPixels is a silent no-op
  tft.setRotation(0);
  csReclaim();
  // Per-panel settle (1 s). The stock used ~3 s per panel; if a panel comes up
  // dark on cold boot, raise this again.
  for (int p = 0; p < 6; p++) {
    csSelectOne(CS[p]); tft.fillScreen(TFT_WHITE); csSelectOne(-1);
    delay(1000);
    esp_task_wdt_reset();          // the settle alone is 6 s
  }
  for (int p = 0; p < 6; p++) { csSelectOne(CS[p]); tft.fillScreen(TFT_BLACK); csSelectOne(-1); delay(200); }
  // NOTE: do not re-run tft.begin()/initDMA() here. A second SPI/DMA
  // re-initialisation after the settle left only the first panel drawing.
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
  // The backlight only runs while the PWM is actually switching: duty 0 and
  // duty 255 both leave the panels dark. Never hit either end, otherwise
  // brightness 255 (-> duty 0) blanks the whole clock.
  if (ledcDuty < 1) ledcDuty = 1;
  if (ledcDuty > 254) ledcDuty = 254;
  static uint8_t lastDuty = 256;
  if (ledcDuty != lastDuty) { logf("applyBacklight brightness=%d ledcDuty=%d\n", (int)duty, (int)ledcDuty); lastDuty = ledcDuty; }
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWriteChannel(1, ledcDuty);   // channel 1 attached to GPIO4 in setup()
#else
  ledcWrite(1, ledcDuty);
#endif
}

// ---------------- drawing -------------------------------------------
static void bandClear(int panel);   // defined with the GIF overlay below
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
  bandClear(pos);              // text glyphs are not captured by jpgBlock
  csSelectOne(-1);
}
static void drawDigitText(int pos, int digit) {
  drawTextChar(pos, (char)('0' + (digit % 10)));
}
static bool jpgBlock(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t *bitmap) {
  // TJpgDec hands us RGB565 in big-endian order. Stash the rows that fall
  // inside the sprite band so the animation can repaint what it covers.
  if (gifBand && csActive >= 0 && x >= 0 && (int)x + (int)w <= PANEL_W) {
    for (int row = 0; row < (int)h; row++) {
      int py = y + row;
      if (py < GIF_Y || py >= GIF_Y + GIF_H) continue;
      uint16_t *dst = gifBand + (size_t)(py - GIF_Y) * GIF_SPAN + csActive * PANEL_W + x;
      const uint16_t *src = bitmap + (size_t)row * w;
      // Copy verbatim: this is byte-for-byte what pushImage() is about to
      // send, so a restored pixel is identical to the original digit pixel.
      // (Swapping here made the numbers change colour as the sprite passed.)
      for (int i = 0; i < (int)w; i++) dst[i] = src[i];
    }
  }
  tft.pushImage(x, y, w, h, bitmap);
  return true;
}

// Forget a panel's cached band when it was painted by something we do not
// capture (text glyphs, gauge arcs); the overlay then restores black there.
static void bandClear(int panel) {
  if (!gifBand || panel < 0 || panel >= 6) return;
  for (int y = 0; y < GIF_H; y++)
    memset(gifBand + (size_t)y * GIF_SPAN + panel * PANEL_W, 0, PANEL_W * 2);
}
static bool drawDigitJpg(int pos, int digit) {
  if (pos < 0 || pos > 5 || !fsOk) return false;
  String path = String("/jpg/mode") + cfgTheme + "_" + digit + ".jpg";
  csSelectOne(CS[pos]);
  tft.fillScreen(TFT_BLACK);
  TJpgDec.setCallback(jpgBlock);
  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(true);
  // Decode straight away instead of probing with LittleFS.exists(): two file
  // operations per panel per redraw ran the (small) VFS descriptor table dry
  // under load, after which exists() returned false and the digit silently
  // fell back to a text glyph. One retry covers a transient FD shortfall.
  bool ok = (TJpgDec.drawFsJpg(0, 0, path, LittleFS) == JDR_OK);
  if (!ok) { delay(20); ok = (TJpgDec.drawFsJpg(0, 0, path, LittleFS) == JDR_OK); }
  logf("draw panel %d digit %d -> %s\n", pos, digit, ok ? "jpg ok" : "jpg FAIL");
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

// Animated GIF. Stock behaviour (0x400D7520): one 80x80 frame is decoded
// per playFrame() call and blitted onto the 480 px row of six panels at a
// position that advances GIF_STEP px per frame and wraps at 6*80 = 480, so
// the animation travels across the whole clock and off the end.
// (geometry: see GIF_W/GIF_H/GIF_Y/GIF_STEP/GIF_SPAN next to PANEL_W)

static void *GIFOpenFile(const char *fname, int32_t *pFileSize) {
  gifFile = LittleFS.open(fname);
  if (!gifFile) return nullptr;
  *pFileSize = gifFile.size();
  return (void *)&gifFile;
}
static void GIFCloseFile(void *pHandle) { if (pHandle) static_cast<File *>(pHandle)->close(); }
static int32_t GIFReadFile(GIFFILE *pFile, uint8_t *pBuf, int32_t iLen) {
  int32_t remain = pFile->iSize - pFile->iPos;
  if (iLen > remain) iLen = remain;          // never read past EOF
  if (iLen <= 0) return 0;
  int32_t n = (int32_t)static_cast<File *>(pFile->fHandle)->read(pBuf, iLen);
  pFile->iPos = (int32_t)static_cast<File *>(pFile->fHandle)->position();
  return n;
}
static int32_t GIFSeekFile(GIFFILE *pFile, int32_t iPosition) {
  static_cast<File *>(pFile->fHandle)->seek(iPosition);
  pFile->iPos = (int32_t)static_cast<File *>(pFile->fHandle)->position();
  return pFile->iPos;
}

static uint16_t gifFrameBuf[GIF_W * GIF_H];  // decoded frame, row-major, stride 80
static uint16_t gifSegBuf[GIF_W * GIF_H];    // staging when a frame straddles two panels
static int32_t  gifAnimPos = 0;              // current x on the 0..479 row
static int32_t  gifDrawnPos = -1;           // where the previous frame was drawn
static int      gifStep = GIF_STEP;         // px per frame (fixed; speed = cfgGifPassMs)
static uint16_t gifPassCount = 0;      // passes played by the current animation
static uint32_t gifGapUntil = 0;       // while now < this, the sprite is parked

// Raw 8-bit pixels + RGB565 palette (AnimatedGIF default GIF_DRAW_RAW).
static void GIFDraw(GIFDRAW *pDraw) {
  int x = pDraw->iX, y = pDraw->iY + pDraw->y, w = pDraw->iWidth;
  if (y < 0 || y >= GIF_H || x >= GIF_W || w < 1) return;
  if (x < 0) { w += x; x = 0; }
  if (x + w > GIF_W) w = GIF_W - x;
  for (int i = 0; i < w; i++) {
    uint8_t px = pDraw->pPixels[i];
    if (pDraw->ucHasTransparency && px == pDraw->ucTransparent) continue;
    uint16_t rgb = pDraw->pPalette[px];
    // AnimatedGIF's palette is byte-swapped relative to what pushImage()
    // sends (the JPEG path is already native), so orange arrived as purple.
    // Swap it back here; the stock "near-black is transparent" rule still
    // applies to the unswapped value.
    if (rgb <= 50) continue;
    gifFrameBuf[y * GIF_W + x + i] = (uint16_t)((rgb >> 8) | (rgb << 8));
  }
}

// Recompose the band [x, x+w) from the cached base image and, when overlay
// is set, stamp the sprite on top of it. Transparent sprite pixels (0) let
// the digit underneath show through, so the animation never erases it.
// Push the columns [x, x+w) of the band. spriteX >= 0 also stamps that frame's
// sprite on top of the base image; spriteX < 0 restores the base alone. One
// pass per panel, so the cost does not depend on where the sprite sits.
static void pushBand(int x, int w, int spriteX) {
  if (w <= 0) return;
  for (int pi = x / 80; pi <= (x + w - 1) / 80 && pi < 6; pi++) {
    int s = x > pi * 80 ? x : pi * 80;
    int e = (x + w < pi * 80 + 80) ? x + w : pi * 80 + 80;
    int ws = e - s;                         // width of this panel's slice
    if (ws <= 0) continue;
    for (int y = 0; y < GIF_H; y++) {
      uint16_t *dst = gifSegBuf + (size_t)y * ws;
      if (gifBand) memcpy(dst, gifBand + (size_t)y * GIF_SPAN + s, (size_t)ws * 2);
      else         memset(dst, 0, (size_t)ws * 2);
      if (spriteX >= 0) {
        const uint16_t *spr = gifFrameBuf + (size_t)y * GIF_W;
        int a = s > spriteX ? s : spriteX;                  // sprite columns in this slice
        int b = (s + ws) < (spriteX + GIF_W) ? (s + ws) : (spriteX + GIF_W);
        for (int xa = a; xa < b; xa++) {
          uint16_t v = spr[xa - spriteX];
          if (v) dst[xa - s] = v;                           // 0 = transparent
        }
      }
    }
    csSelectOne(CS[pi]);
    tft.setSwapBytes(false);   // the band is already in panel byte order
    tft.pushImage(s - pi * 80, GIF_Y, ws, GIF_H, gifSegBuf);
  }
}

static void blitGifFrame() {
  const int x0 = gifAnimPos;
  const int xOld = gifDrawnPos;
  // One composed pass over the union of the previous and new footprints. The
  // whole old footprint must be rewritten because the new frame may be
  // transparent where the old one was not, otherwise the sprite smears.
  int lo = (xOld < 0) ? x0 : (xOld < x0 ? xOld : x0);
  int hi = (xOld < 0) ? (x0 + GIF_W) : ((xOld > x0 ? xOld : x0) + GIF_W);
  if (hi > GIF_SPAN) hi = GIF_SPAN;
  pushBand(lo, hi - lo, x0);
  gifDrawnPos = x0;
  gifAnimPos += gifStep;
  if (gifAnimPos >= GIF_SPAN) {
    gifAnimPos = 0;
    gifDrawnPos = -1;
    if (cfgGifGapMs) {                            // wait before re-entering
      gifGapUntil = millis() + cfgGifGapMs;
      logf("gif: sweep done, parking %ums\n", (unsigned)cfgGifGapMs);
    }
    // A pass just finished: rotate the animation if asked to.
    if (cfgGifRand) {
      if (++gifPassCount >= (cfgGifLoops ? cfgGifLoops : 1)) {
        gifPassCount = 0;
        uint8_t cur = prefs.getUChar("gif", 1);
        uint8_t nxt = gifRandomNext(cur);
        if (nxt != cur) {
          prefs.putUChar("gif", nxt);
          if (gifOpen) { gif.close(); gifOpen = false; }
          logf("gif: %u passes done, switching %u -> %u\n", cfgGifLoops, cur, nxt);
        }
      }
    }
    // End of a sweep: repaint the whole band from the base so no residue can
    // survive on any panel even if the sprite was clipped at the edge.
    for (int x = 0; x < GIF_SPAN; x += PANEL_W) pushBand(x, PANEL_W, -1);
  }
  csSelectOne(-1);
}

// Stop the overlay and wipe the sprite off the panels (restores the base).
static void stopGifOverlay() {
  cfgGifOn = false;
  if (gifOpen) { gif.close(); gifOpen = false; }
  gifDrawnPos = -1;
  for (int x = 0; x < GIF_SPAN; x += PANEL_W) pushBand(x, PANEL_W, -1);
  csSelectOne(-1);
}

// Diagnostic: how many real pixels the base cache holds for each panel.
static void gifBandStats(const char *tag) {
  if (!gifBand) { logf("band stats (%s): band is NULL\n", tag); return; }
  logf("band stats (%s):", tag);
  for (int p = 0; p < 6; p++) {
    int nz = 0;
    for (int y = 0; y < GIF_H; y++) {
      const uint16_t *row = gifBand + (size_t)y * GIF_SPAN + p * PANEL_W;
      for (int i = 0; i < PANEL_W; i++) if (row[i]) nz++;
    }
    logf(" p%d=%d", p, nz);
  }
  logf(" (of %d)\n", GIF_W * GIF_H);
}

// Diagnostic: render the cached base / decoded sprite as ASCII so the picture
// the firmware is about to push can be inspected over the serial console.
static void gifBandAscii() {
  if (!gifBand) { logln("base: none"); return; }
  for (int p = 0; p < 6; p++) {
    logf("base p%d:\n", p);
    for (int y = 0; y < GIF_H; y += 5) {
      char line[PANEL_W / 2 + 1];
      for (int x = 0, i = 0; x + 1 < PANEL_W; x += 2, i++) {
        uint16_t a = gifBand[(size_t)y * GIF_SPAN + p * PANEL_W + x];
        uint16_t b = gifBand[(size_t)y * GIF_SPAN + p * PANEL_W + x + 1];
        line[i] = (a || b) ? '#' : '.';
      }
      line[PANEL_W / 2] = 0;
      logln(line);
    }
  }
  logln("sprite:");
  for (int y = 0; y < GIF_H; y += 5) {
    char line[GIF_W / 2 + 1];
    for (int x = 0, i = 0; x + 1 < GIF_W; x += 2, i++) {
      uint16_t a = gifFrameBuf[(size_t)y * GIF_W + x];
      uint16_t b = gifFrameBuf[(size_t)y * GIF_W + x + 1];
      line[i] = (a || b) ? '#' : '.';
    }
    line[GIF_W / 2] = 0;
    logln(line);
  }
}

static int gifIdxOpen = -1;

// Pick another animation (the stock set is 0..5, some may be absent).
static uint8_t gifRandomNext(uint8_t cur) {
  uint8_t cand[6];
  int n = 0;
  for (int i = 0; i < 9; i++) {
    if (i == cur) continue;
    if (gifExists(i)) cand[n++] = i;
  }
  if (n == 0) return cur;
  return cand[random(n)];
}


// ---------------- installed animations (cached) ------------------------
// LittleFS.exists() is only called on boot, after an upload and on demand; the
// web handlers use the bitmask so page loads do not touch the filesystem.
static uint32_t gifExistMask = 0;
static void gifRescan() {
  gifExistMask = 0;
  for (int i = 0; i < 9; i++)
    if (LittleFS.exists(String("/gif/") + i + ".gif")) gifExistMask |= (1u << i);
}
static bool gifExists(int i) {
  if (!gifExistMask) gifRescan();
  return (i >= 0 && i < 9) && (gifExistMask & (1u << i)) != 0;
}

static bool openGif(uint8_t idx) {
  if (gifOpen) { gif.close(); gifOpen = false; }
  String path = String("/gif/") + idx + ".gif";
  gif.begin(LITTLE_ENDIAN_PIXELS);
  if (!gif.open(path.c_str(), GIFOpenFile, GIFCloseFile, GIFReadFile, GIFSeekFile, GIFDraw)) {
    logf("gif %s open failed, err=%d\n", path.c_str(), gif.getLastError());
    return false;
  }
  gifOpen = true;
  if (idx != gifIdxOpen) {          // new animation: start clean at the left edge
    gifPassCount = 0;
    gifIdxOpen = idx;
    gifAnimPos = 0;
    gifDrawnPos = -1;
    // Repaint the band from the base image so a previous animation's
    // leftovers vanish without touching the digits underneath.
    for (int x = 0; x < GIF_SPAN; x += PANEL_W) pushBand(x, PANEL_W, -1);
    csSelectOne(-1);
  }
  logf("gif %s opened (%dx%d)\n", path.c_str(), gif.getCanvasWidth(), gif.getCanvasHeight());
  GIFINFO info;
  if (gif.getInfo(&info))
    logf("  frames=%d duration=%dms\n", (int)info.iFrameCount, (int)info.iDuration);
  return true;
}

static uint32_t gifFramesDrawn = 0;
static void playGifFrame() {
  // Parked between sweeps: keep serving the web UI, draw nothing.
  if (gifGapUntil) {
    while ((int32_t)(gifGapUntil - millis()) > 0) {
      server.handleClient();
      delay(5);
    }
    gifGapUntil = 0;
    return;
  }
  if (!gifOpen && !openGif(prefs.getUChar("gif", 1))) return;
  memset(gifFrameBuf, 0, sizeof(gifFrameBuf));
  // bSync = false: pace the frames ourselves so one pass takes cfgGifPassMs.
  uint32_t t0 = millis();
  int delayMs = 0;
  int rc = gif.playFrame(false, &delayMs);
  if (rc < 0) {                                   // decode error: start over
    logf("gif decode error %d\n", gif.getLastError());
    gif.close(); gifOpen = false;
    return;
  }
  blitGifFrame();                                 // rc==0 still drew the last frame
  if (rc == 0) { gif.close(); gifOpen = false; }  // end of animation: loop via re-open
  // One pass across the row is GIF_SPAN / GIF_STEP frames, so pace a frame at
  // cfgGifPassMs / framesPerPass. Subtract the decode+blit time already spent.
  (void)delayMs;                                  // pacing is driven by the pass time
  gifStep = GIF_STEP;
  const int framesPerPass = GIF_SPAN / GIF_STEP;  // 48
  int period = (int)cfgGifPassMs / framesPerPass;
  if (period < 15) period = 15;
  if (period > 1500) period = 1500;
  int d = period - (int)(millis() - t0);
  if (d < 0) d = 0;
  // Keep servicing HTTP while we wait: a fast animation used to starve the web
  // UI, which looked like the device locking up.
  uint32_t until = millis() + (uint32_t)d;
  while ((int32_t)(until - millis()) > 0) {
    server.handleClient();
    delay(5);
  }
  {
    uint32_t frameMs = millis() - t0;
    if ((++gifFramesDrawn % 20) == 0 || frameMs > 25)
      logf("gif frame %lu pos=%ld rc=%d period=%dms took=%lums heap=%u\n",
           (unsigned long)gifFramesDrawn, (long)gifAnimPos, rc, period,
           (unsigned long)frameMs, (unsigned)ESP.getFreeHeap());
  }
}

static int lastDashKey[2] = { -100000, -100000 };  // last drawn temp/hum value (x10)
static void drawSmallDigit(int pos, int digit);
static void drawDashInfo(int pos);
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
    // The seconds digit and the temp/hum readout are separate layers and are
    // repainted independently: only the one that changed is touched, so there
    // is no full-panel clear (and no black frame) every second.
    if (force) { lastDashKey[0] = lastDashKey[1] = -100000; }   // settings/mode changed
    if (force || d[4] != lastDigits[4]) drawSmallDigit(4, d[4]);
    if (force || d[5] != lastDigits[5]) drawSmallDigit(5, d[5]);
    lastDigits[4] = d[4]; lastDigits[5] = d[5];
    drawDashInfo(4);
    drawDashInfo(5);
    return;
  }
  for (int i = 4; i < 6; i++)
    if (force || d[i] != lastDigits[i]) { drawDigit(i, d[i]); lastDigits[i] = d[i]; }
}
// ---- overlay mirroring helpers --------------------------------------
// Panels 4-5 draw with TFT primitives, which the JPEG block callback never
// sees. Mirror those pixels into the overlay base image so a sprite passing
// over the panel repaints the gauge instead of a stale copy of it.
static void bandPixel(int pos, int x, int y, uint16_t c) {
  if (!gifBand || pos < 0 || pos > 5) return;
  if (y < GIF_Y || y >= GIF_Y + GIF_H || x < 0 || x >= PANEL_W) return;
  gifBand[(size_t)(y - GIF_Y) * GIF_SPAN + pos * PANEL_W + x] = c;
}
static void bandLine(int pos, int x0, int y0, int x1, int y1, uint16_t c) {
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    bandPixel(pos, x0, y0, c);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}
static void bandCircle(int pos, int cx, int cy, int r, uint16_t c) {
  for (int a = 0; a < 360; a += 2) {
    float rad = a * PI / 180.0f;
    bandPixel(pos, cx + (int)lroundf(cos(rad) * r), cy + (int)lroundf(sin(rad) * r), c);
  }
}
// Circular gauge: arc from -225deg to +45deg (270deg sweep), filled
// portion in cyan, remainder dim, value printed inside by the caller.
static void drawGauge(int pos, int cx, int cy, int r, float frac) {
  for (int a = 135; a <= 405; a += 6) { // 270deg sweep starting at 7:30
    float rad = a * PI / 180.0f;
    uint16_t col = ((a - 135) / 270.0f <= frac) ? TFT_CYAN : TFT_DARKGREY;
    int x0 = cx + (int)(cos(rad) * (r - 5)), y0 = cy + (int)(sin(rad) * (r - 5));
    int x1 = cx + (int)(cos(rad) * r),      y1 = cy + (int)(sin(rad) * r);
    tft.drawLine(x0, y0, x1, y1, col);
    bandLine(pos, x0, y0, x1, y1, col);
  }
  tft.drawCircle(cx, cy, r + 2, TFT_DARKGREY);
  bandCircle(pos, cx, cy, r + 2, TFT_DARKGREY);
}
// Panels 4-5 in Time+Dash / Time+Digital: two independent layers.
//   * small seconds digit, y 80..159 -> repainted only when the digit changes,
//     and decoded into RAM first so the panel is never blank while decoding
//   * gauge + value, y 0..59 -> repainted only when the reading changes
// Both layers mirror themselves into the overlay base image, so a sprite
// passing over these panels repaints them instead of erasing them.
// ---------------- small-digit cache (ten digits of the current theme) --
// The seconds digits are redrawn every second; decoding the 12-15 KB stock JPEG
// each time cost ~130 ms and stalled the sprite. Each digit is decoded once at
// 1/4 scale and kept as plain RGB565 (1600 B each, 16 KB for ten) so the colours
// stay exact - the earlier 8-bit palette shifted them on photographic themes.
#define SD4_W    20
#define SD4_H    40
#define SD4_PIX  (SD4_W * SD4_H)

static uint16_t *sdPix[10] = {nullptr};
static uint16_t  sdDecBuf[SD4_PIX];
static int8_t    sdTheme = -1;
static bool      sdGaveUp = false;

static bool sdBlock(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t *bitmap) {
  for (int row = 0; row < h; row++) {
    int py = y + row;
    if (py < 0 || py >= SD4_H) continue;
    if (x < 0 || (int)x + (int)w > SD4_W) continue;
    memcpy(sdDecBuf + (size_t)py * SD4_W + x, bitmap + (size_t)row * w, (size_t)w * 2);
  }
  return true;
}

static bool sdDecode(int theme, int digit) {          // -> sdDecBuf, 20x40
  if (digit < 0 || digit > 9) return false;
  String path = String("/jpg/mode") + theme + "_" + digit + ".jpg";
  TJpgDec.setCallback(sdBlock);
  TJpgDec.setJpgScale(4);
  TJpgDec.setSwapBytes(true);
  bool ok = (TJpgDec.drawFsJpg(0, 0, path, LittleFS) == JDR_OK);
  TJpgDec.setCallback(jpgBlock);
  TJpgDec.setJpgScale(1);
  return ok;
}

static void sdFree() {
  for (int d = 0; d < 10; d++) { free(sdPix[d]); sdPix[d] = nullptr; }
  sdTheme = -1;
  sdGaveUp = false;
}

static bool sdEnsure(int theme) {
  if (sdGaveUp) return false;
  if (sdTheme == theme && sdPix[0]) return true;
  uint32_t t0 = millis();
  int got = 0;
  for (int d = 0; d < 10; d++) {
    if (!sdDecode(theme, d)) continue;
    if (!sdPix[d]) sdPix[d] = (uint16_t *)malloc(SD4_PIX * sizeof(uint16_t));
    if (!sdPix[d]) { sdGaveUp = true; logln("digit cache: no RAM"); return false; }
    memcpy(sdPix[d], sdDecBuf, SD4_PIX * sizeof(uint16_t));
    got++;
  }
  if (got == 0) { logf("digit cache: theme %d has no digits\n", theme); return false; }
  sdTheme = (int8_t)theme;
  logf("digit cache: theme %d built in %lums, heap %u\n", theme,
       (unsigned long)(millis() - t0), (unsigned)ESP.getFreeHeap());
  return true;
}

#define SD_DW 44                              // on-screen size of the small digit
#define SD_DH 88
static uint16_t sdStage[SD_DW * 44];          // one half, reused twice

static void drawSmallDigit(int pos, int digit) {
  if (pos < 0 || pos > 5) return;
  const int dx = (PANEL_W - SD_DW) / 2;       // 18
  const int dy = PANEL_H - SD_DH;             // 72 -> rows 72..159, below the gauge
  uint32_t tDraw = millis();

  bool ok = (fsOk && digit >= 0 && digit <= 9 && sdEnsure(cfgTheme) && sdPix[digit]);
  if (ok) {
    const uint16_t *src = sdPix[digit];
    csSelectOne(CS[pos]);
    // clear the whole band, not just the digit: anything left in the side strips
    // (ticker text, a remote page) would otherwise survive the return to the clock
    tft.fillRect(0, dy, PANEL_W, PANEL_H - dy, TFT_BLACK);
    tft.setSwapBytes(false);
    for (int half = 0; half < 2; half++) {
      for (int r = 0; r < 44; r++) {
        int sy = (half * 44 + r) * SD4_H / SD_DH;
        if (sy > SD4_H - 1) sy = SD4_H - 1;
        uint16_t *row = sdStage + (size_t)r * SD_DW;
        for (int x = 0; x < SD_DW; x++) {
          int sx = x * SD4_W / SD_DW;
          if (sx > SD4_W - 1) sx = SD4_W - 1;
          row[x] = src[(size_t)sy * SD4_W + sx];
        }
      }
      tft.pushImage(dx, dy + half * 44, SD_DW, 44, sdStage);
    }
    csSelectOne(-1);
  } else {
    csSelectOne(CS[pos]);
    tft.fillRect(dx, dy, SD_DW, SD_DH, TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(3);
    tft.setCursor(dx + 8, dy + 30);
    tft.print((char)('0' + (digit % 10)));
    csSelectOne(-1);
  }

  // Mirror the part of the digit that lies inside the sprite band.
  if (gifBand) {
    int y0 = dy > GIF_Y ? dy : GIF_Y;
    int y1 = (dy + SD_DH) < (GIF_Y + GIF_H) ? (dy + SD_DH) : (GIF_Y + GIF_H);
    for (int y = y0; y < y1; y++) {
      uint16_t *row = gifBand + (size_t)(y - GIF_Y) * GIF_SPAN + pos * PANEL_W;
      if (!ok || !sdPix[digit]) { memset(row, 0, PANEL_W * 2); continue; }
      int sy = (y - dy) * SD4_H / SD_DH;
      if (sy > SD4_H - 1) sy = SD4_H - 1;
      const uint16_t *src = sdPix[digit];
      memset(row, 0, PANEL_W * 2);          // the band is black outside the digit
      for (int x = 0; x < SD_DW; x++) {
        int sx = x * SD4_W / SD_DW;
        if (sx > SD4_W - 1) sx = SD4_W - 1;
        row[dx + x] = src[(size_t)sy * SD4_W + sx];
      }
    }
  }
  logf("drawSmallDigit pos=%d digit=%d took=%lums\n", pos, digit,
       (unsigned long)(millis() - tDraw));
}
static void drawDashInfo(int pos) {
  if (pos != 4 && pos != 5) return;
  float val = NAN;
  if (pos == 4 && !isnan(lastTempC)) val = cfgCelsius ? lastTempC : (lastTempC * 9.0f / 5.0f + 32.0f);
  if (pos == 5 && !isnan(lastHum))   val = lastHum;
  int key = isnan(val) ? -100000 : (int)lroundf(val * 10.0f);
  if (key == lastDashKey[pos - 4]) return;     // reading unchanged: do not repaint
  lastDashKey[pos - 4] = key;
  if (isnan(val)) return;

  csSelectOne(CS[pos]);
  // Clear everything above the seconds digit. This used to stop at row 60, which
  // left rows 60..71 unpainted - right where a ticker's text band sits.
  const int infoBot = PANEL_H - SD_DH;          // 72
  tft.fillRect(0, 0, PANEL_W, infoBot, TFT_BLACK);
  if (gifBand) {
    for (int y = GIF_Y; y < GIF_Y + GIF_H && y < infoBot; y++)
      memset(gifBand + (size_t)(y - GIF_Y) * GIF_SPAN + pos * PANEL_W, 0, PANEL_W * 2);
  }
  char buf[16];
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  if (cfgDisplayMode == 5) {
    // Time+Digital: plain readout above the small seconds digit.
    tft.setTextSize(2);
    if (pos == 4) snprintf(buf, sizeof(buf), "%.1f%s", val, cfgCelsius ? "C" : "F");
    else          snprintf(buf, sizeof(buf), "%d%%RH", (int)lroundf(val));
    tft.setCursor(8, 20);
    tft.print(buf);
  } else {
    float frac = (pos == 4)
      ? constrain((val - (cfgCelsius ? 0.0f : 32.0f)) / (cfgCelsius ? 40.0f : 104.0f), 0.0f, 1.0f)
      : constrain(val / 100.0f, 0.0f, 1.0f);
    drawGauge(pos, 40, 28, 26, frac);
    tft.setTextSize(2);
    if (pos == 4) { snprintf(buf, sizeof(buf), "%.0f", val); tft.setCursor(30, 20); }
    else          { snprintf(buf, sizeof(buf), "%.1f", val); tft.setCursor(24, 20); }
    tft.print(buf);
    if (pos == 4) { tft.setTextSize(1); tft.setCursor(30, 34); tft.print(cfgCelsius ? "C" : "F"); }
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
  if (cfgDateMDY) snprintf(buf, sizeof(buf), "%02d%02d%02d", t.tm_mon + 1, t.tm_mday, t.tm_year % 100);
  else            snprintf(buf, sizeof(buf), "%02d%02d%02d", t.tm_mday, t.tm_mon + 1, t.tm_year % 100);
  for (int i = 0; i < 6; i++)
    if (force || (int)(uint8_t)buf[i] != lastDigits[i]) { drawDigit(i, buf[i] - '0'); lastDigits[i] = (uint8_t)buf[i]; }
}
static void drawDisplay(const struct tm &t, bool force) {
  if (cfgDisplayMode != lastModeDrawn) force = true;
  lastModeDrawn = cfgDisplayMode;
  if (cfgDisplayMode == 0 || cfgDisplayMode == 4 || cfgDisplayMode == 5) drawTimeMode(t, force); // 4 = Dashboard, 5 = Digital
  else if (cfgDisplayMode == 1) drawTempHumMode(force);
  else if (cfgDisplayMode == 2) drawDateMode(t, force);
  else {
    if (force) {
      for (int i = 0; i < 6; i++) { csSelectOne(CS[i]); tft.fillScreen(TFT_BLACK); bandClear(i); }
      gifAnimPos = 0; gifDrawnPos = -1;   // enter the mode at the left edge
    }
    playGifFrame();
  }
}
static void mountFs() {
  fsOk = LittleFS.begin(false); // never format: stock artwork lives here
  if (fsOk && !LittleFS.exists("/jpg/mode1_0.jpg")) fsOk = false;
  logf("LittleFS: %s\n", fsOk ? "mounted (stock graphics)" : "unavailable (text fallback)");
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
  rgb.setBrightness(cfgLedBrightness);   // WS2812 own brightness, not the screen
  rgb.show();
}
static bool buttonPressed(Button &b) {
  bool now = digitalRead(b.pin);
  // 150 ms debounce: the input-only pads (34/35/36/39) have no internal
  // pull-up, so a floating pad must not retrigger every 30 ms.
  if (now != b.last && millis() - b.changed > 150) {
    b.changed = millis();
    b.last = now;
    if (now == LOW) return true;    // pressed pulls the pad LOW
  }
  return false;
}




// ---------------- remote pages (HTTP GET per panel) --------------------
// p0..p5.jpg are fetched from a base URL, decoded straight to the panels and kept
// on screen until told otherwise. Transient only: the JPEG buffer is allocated
// for the refresh and freed afterwards, so no flash is ever written.
#define PAGE_JPEG_MAX 20000

static uint8_t *pageBuf = nullptr;
static bool     pageActive = false;
static String   pageUrl = "";
static volatile bool pageRequest = false;
static volatile bool pageOffRequest = false;

// one HTTP GET into pageBuf; false on any failure
static bool pageHttpGet(const String &url, size_t *outLen) {
  HTTPClient http;
  http.setConnectTimeout(3000);
  http.setTimeout(4000);
  if (!http.begin(url)) { logf("page: cannot start %s\n", url.c_str()); return false; }
  int code = http.GET();
  if (code != 200) {
    logf("page: HTTP %d on %s\n", code, url.c_str());
    http.end();
    return false;
  }
  WiFiClient *st = http.getStreamPtr();
  int total = http.getSize();
  size_t got = 0;
  uint32_t t0 = millis();
  while (got < PAGE_JPEG_MAX && millis() - t0 < 6000) {
    size_t want = PAGE_JPEG_MAX - got;
    if (total > 0 && (size_t)total - got < want) want = (size_t)total - got;
    if (want == 0) break;                        // got everything announced
    if (want > 1024) want = 1024;
    int n = st->read(pageBuf + got, want);
    if (n > 0) { got += (size_t)n; continue; }
    if (total > 0 && got >= (size_t)total) break;
    if (!st->connected() && !st->available()) break;
    delay(1);
  }
  http.end();
  *outLen = got;
  if (got < 512) { logf("page: only %u bytes from %s\n", (unsigned)got, url.c_str()); return false; }
  return true;
}

static bool pageDrawPanel(int pos, const uint8_t *buf, size_t len) {
  csSelectOne(CS[pos]);
  tft.fillScreen(TFT_BLACK);
  TJpgDec.setCallback(jpgBlock);       // also mirrors rows into the band cache
  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(true);
  bool ok = (TJpgDec.drawJpg(0, 0, buf, (uint32_t)len) == JDR_OK);
  csSelectOne(-1);
  return ok;
}

static void pageShow(const String &baseIn) {
  String base = baseIn;
  base.trim();
  if (base.length() == 0) return;
  if (!base.endsWith("/")) base += "/";
  logf("page: fetching six panels from %s\n", base.c_str());

  // the seconds digits are not drawn while a page is up: release that cache so a
  // contiguous buffer can be found (it rebuilds lazily when we return to the clock)
  sdFree();
  logf("page: heap %u maxblk %u before alloc\n",
       (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
  if (!pageBuf) pageBuf = (uint8_t *)malloc(PAGE_JPEG_MAX);
  if (!pageBuf) pageBuf = (uint8_t *)malloc(16000);
  if (!pageBuf) pageBuf = (uint8_t *)malloc(12000);
  if (!pageBuf) { logln("page: no buffer RAM"); return; }
  if (gifOpen) { gif.close(); gifOpen = false; }
  gifDrawnPos = -1;

  int ok = 0;
  for (int p = 0; p < 6; p++) {
    String u = base + "p" + String(p) + ".jpg";
    size_t len = 0;
    if (pageHttpGet(u, &len) && pageDrawPanel(p, pageBuf, len)) {
      ok++;
    } else {
      csSelectOne(CS[p]); tft.fillScreen(TFT_BLACK); csSelectOne(-1);
    }
    esp_task_wdt_reset();
  }
  free(pageBuf);                       // nothing kept in RAM or flash
  pageBuf = nullptr;

  logf("page: %d/6 panels shown\n", ok);
  if (ok == 0) {                       // nothing worked: go back to the clock
    pageActive = false;
    forceRedraw();
    return;
  }
  pageActive = true;
  pageUrl = base;

  // make the whole refresh visible in one go
  applyBacklight(nullptr);
  tone(PIN_BUZZER, 2600, 40);
}

static void pageStop() {
  if (!pageActive) { pageOffRequest = false; return; }
  pageActive = false;
  pageOffRequest = false;
  lastDigits[0] = lastDigits[1] = lastDigits[2] = lastDigits[3] = -1;
  lastDigits[4] = lastDigits[5] = -1;
  lastDashKey[0] = lastDashKey[1] = -100000;
  forceRedraw();
  logln("page: back to the clock");
}

// ---------------- temporary IP display (right button) ------------------
// Shows the first half of the address for 3 s, then the second half for 3 s.
// Characters are right aligned in the six panels; the dot prints as a blank.
static bool     ipShow = false;
static uint8_t  ipStage = 0;
static uint32_t ipStageAt = 0;
static char     ipHalf[2][10] = {"", ""};

static void ipRenderHalf(const char *half) {
  int len = (int)strlen(half);
  if (len > 6) len = 6;
  int pad = 6 - len;
  for (int p = 0; p < 6; p++) {
    int idx = p - pad;
    char c = (idx >= 0 && idx < len) ? half[idx] : ' ';
    if (c >= '0' && c <= '9') {
      drawDigit(p, c - '0');                 // full-size theme digit + band capture
    } else {                                  // blank panel
      csSelectOne(CS[p]);
      tft.fillScreen(TFT_BLACK);
      csSelectOne(-1);
      if (gifBand) {
        int y0 = gifY, y1 = gifY + GIF_H;
        for (int y = y0; y < y1; y++)
          memset(gifBand + (size_t)(y - gifY) * GIF_SPAN + p * PANEL_W, 0, PANEL_W * 2);
      }
    }
  }
  csSelectOne(-1);
}

static void ipShowStart() {
  if (pageActive) pageStop();
  String ip = wifiSta ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  const char *d1 = strchr(ip.c_str(), '.');
  const char *d2 = d1 ? strchr(d1 + 1, '.') : nullptr;
  if (!d2) return;
  size_t n1 = (size_t)(d2 - ip.c_str());
  if (n1 > sizeof(ipHalf[0]) - 1) n1 = sizeof(ipHalf[0]) - 1;
  memcpy(ipHalf[0], ip.c_str(), n1);
  ipHalf[0][n1] = 0;
  snprintf(ipHalf[1], sizeof(ipHalf[1]), "%s", d2 + 1);
  for (int i = 0; i < 2; i++)                // dots become blanks
    for (char *p = ipHalf[i]; *p; p++) if (*p == '.') *p = ' ';
  // stop the sprite so it cannot paint over the address
  if (gifOpen) { gif.close(); gifOpen = false; }
  gifDrawnPos = -1;
  ipStage = 0;
  ipStageAt = millis();
  ipShow = true;
  ipRenderHalf(ipHalf[0]);
  logf("ip display: '%s' then '%s'\n", ipHalf[0], ipHalf[1]);
  tone(PIN_BUZZER, 2400, 40);
}

// returns true while the IP owns the display
static bool ipShowTick() {
  if (!ipShow) return false;
  if (millis() - ipStageAt < 3000) return true;
  ipStageAt = millis();
  if (ipStage == 0) {
    ipStage = 1;
    ipRenderHalf(ipHalf[1]);
    return true;
  }
  ipShow = false;
  lastDigits[0] = lastDigits[1] = lastDigits[2] = lastDigits[3] = -1;
  lastDigits[4] = lastDigits[5] = -1;
  lastDashKey[0] = lastDashKey[1] = -100000;
  forceRedraw();
  return false;
}





// ---------------- scrolling ticker -------------------------------------
// One message scrolling right-to-left across all six panels. Each tick clears
// only the text band and prints the characters that intersect each panel's
// window, so no strip buffer is needed.
#define TICKER_STEP_PX  8
#define TICKER_BAND_Y   50
#define TICKER_BAND_H   60

static bool     tickerActive = false;
static String   tickerText = "";
static uint32_t tickerOffset = 0;       // pixels scrolled
static uint32_t tickerLast = 0;
static uint8_t  tickerSize = 6;         // font scale (char = 6*size x 8*size)
static uint16_t tickerStepMs = 150;     // ms per step (persisted)
static uint16_t tickerColour = 0xFFFF;  // text colour (persisted)


// Ticker colour: #RRGGBB, a name, or a raw RGB565 number.
static uint16_t parseColour565(const String &in) {
  String v = in;
  v.trim();
  if (v.startsWith("#") && v.length() == 7) {
    long r = strtol(v.substring(1, 3).c_str(), nullptr, 16);
    long g = strtol(v.substring(3, 5).c_str(), nullptr, 16);
    long b = strtol(v.substring(5, 7).c_str(), nullptr, 16);
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  }
  if (v.equalsIgnoreCase("white"))   return TFT_WHITE;
  if (v.equalsIgnoreCase("red"))     return TFT_RED;
  if (v.equalsIgnoreCase("green"))   return TFT_GREEN;
  if (v.equalsIgnoreCase("blue"))    return TFT_BLUE;
  if (v.equalsIgnoreCase("cyan"))    return TFT_CYAN;
  if (v.equalsIgnoreCase("magenta")) return TFT_MAGENTA;
  if (v.equalsIgnoreCase("yellow"))  return TFT_YELLOW;
  if (v.equalsIgnoreCase("orange"))  return 0xFD20;
  if (v.equalsIgnoreCase("amber"))   return 0xFC00;
  if (v.equalsIgnoreCase("warm"))    return 0xFDE0;
  return (uint16_t)v.toInt();
}

static int tickerCharW() { return 6 * (int)tickerSize; }

static void tickerDraw() {
  int n = tickerText.length();
  if (n == 0) return;
  int cw = tickerCharW();
  int gh = 8 * (int)tickerSize;
  int bandH = gh + 8;
  if (bandH > PANEL_H) bandH = PANEL_H;
  int bandY = (PANEL_H - bandH) / 2;
  int y = bandY + (bandH - gh) / 2;
  for (int p = 0; p < 6; p++) {
    csSelectOne(CS[p]);
    tft.fillRect(0, bandY, PANEL_W, bandH, TFT_BLACK);
    tft.setTextColor(tickerColour, TFT_BLACK);
    tft.setTextSize(tickerSize);
    for (int i = 0; i < n; i++) {
      int sx = 480 - (int)tickerOffset + i * cw - p * PANEL_W;
      // only glyphs entirely inside this panel: a clipped one drew fragments
      if (sx < 0 || sx + cw > PANEL_W) continue;
      if (tickerText.charAt(i) == ' ') continue;
      tft.setCursor(sx, y);
      tft.print(tickerText.charAt(i));
    }
    csSelectOne(-1);
  }
}

static void tickerStart(const String &text) {
  String t = text;
  t.trim();
  if (t.length() == 0) { tickerStop(); return; }
  if (t.length() > 200) t = t.substring(0, 200);
  if (pageActive) pageStop();
  if (gifOpen) { gif.close(); gifOpen = false; }
  gifDrawnPos = -1;
  tickerText = t;
  // wipe every panel so nothing from the clock or a previous page is left behind
  for (int p = 0; p < 6; p++) { csSelectOne(CS[p]); tft.fillRect(0, 0, PANEL_W, PANEL_H, TFT_BLACK); csSelectOne(-1); }
  if (gifBand) memset(gifBand, 0, (size_t)GIF_SPAN * GIF_H * 2);
  tickerOffset = 480;          // message already at the left edge, no blank wait
  tickerLast = millis();
  tickerActive = true;
  logf("ticker: '%s' at %ums/step, size %u\n", tickerText.c_str(),
       (unsigned)tickerStepMs, (unsigned)tickerSize);
  tone(PIN_BUZZER, 2600, 40);
  tickerDraw();
}

static void tickerStop() {
  if (!tickerActive) return;
  tickerActive = false;
  lastDigits[0] = lastDigits[1] = lastDigits[2] = lastDigits[3] = -1;
  lastDigits[4] = lastDigits[5] = -1;
  lastDashKey[0] = lastDashKey[1] = -100000;
  forceRedraw();
  logln("ticker: back to the clock");
}

// returns true while the ticker owns the panels
static bool tickerTick() {
  if (!tickerActive) return false;
  if (millis() - tickerLast < tickerStepMs) return true;
  tickerLast = millis();
  tickerOffset += TICKER_STEP_PX;
  int travel = 480 + tickerText.length() * tickerCharW() + 480;
  if ((int)tickerOffset > travel) tickerOffset = 0;   // re-enter from the right
  tickerDraw();
  return true;
}




// ---------------- static two-line text across all panels ---------------
// A line is centred on the 480 px wall; each panel shows its 80 px slice. Panels
// are rendered through a temporary sprite so glyphs that cross a seam are clipped
// correctly instead of leaving artefacts.
static bool     textActive = false;
static String   textL1 = "", textL2 = "";

static void textPageDraw() {
  int cw = 6 * (int)tickerSize;                     // glyph advance
  int gh = 8 * (int)tickerSize;                     // glyph height
  int per = PANEL_W / cw;                           // slots per panel
  if (per < 1) per = 1;
  int cap = per * 6;                                // slots across the wall
  int x0 = (PANEL_W - per * cw) / 2;                // centre the slots in a panel
  int y1 = (PANEL_H / 2 - gh) / 2 + 4;              // upper line
  int y2 = PANEL_H / 2 + (PANEL_H / 2 - gh) / 2;    // lower line
  int n1 = textL1.length(), n2 = textL2.length();
  if (n1 > cap) n1 = cap;
  if (n2 > cap) n2 = cap;
  int s1 = (cap - n1) / 2;                          // centre the message
  int s2 = (cap - n2) / 2;

  for (int p = 0; p < 6; p++) {
    csSelectOne(CS[p]);
    tft.fillRect(0, 0, PANEL_W, PANEL_H, TFT_BLACK);
    tft.setTextColor(tickerColour, TFT_BLACK);
    tft.setTextSize(tickerSize);
    for (int col = 0; col < per; col++) {
      int slot = p * per + col;
      int x = x0 + col * cw;
      if (slot >= s1 && slot < s1 + n1) {
        char c = textL1.charAt(slot - s1);
        if (c != ' ') { tft.setCursor(x, y1); tft.print(c); }
      }
      if (slot >= s2 && slot < s2 + n2) {
        char c = textL2.charAt(slot - s2);
        if (c != ' ') { tft.setCursor(x, y2); tft.print(c); }
      }
    }
    csSelectOne(-1);
  }
  if (gifBand) memset(gifBand, 0, (size_t)GIF_SPAN * GIF_H * 2);
}

static void textPageStart(const String &payload) {
  String t = payload;
  String l1 = t, l2 = "";
  int sep = t.indexOf('|');
  if (sep < 0) sep = t.indexOf('\n');
  if (sep >= 0) { l1 = t.substring(0, sep); l2 = t.substring(sep + 1); t = l1; (void)t; }
  l1.trim();
  l2.trim();
  if (l1.length() == 0 && l2.length() == 0) { textPageStop(); return; }
  if (l1.length() > 40) l1 = l1.substring(0, 40);
  if (l2.length() > 40) l2 = l2.substring(0, 40);
  if (pageActive) pageStop();
  textL1 = l1;
  textL2 = l2;
  textActive = true;
  // wipe all six panels first so nothing of the clock shows through
  for (int p = 0; p < 6; p++) { csSelectOne(CS[p]); tft.fillRect(0, 0, PANEL_W, PANEL_H, TFT_BLACK); csSelectOne(-1); }
  if (gifOpen) { gif.close(); gifOpen = false; }
  gifDrawnPos = -1;
  textPageDraw();
  logf("text: '%s' / '%s'\n", textL1.c_str(), textL2.c_str());
  tone(PIN_BUZZER, 2600, 40);
}

static void textPageStop() {
  if (!textActive) return;
  textActive = false;
  lastDigits[0] = lastDigits[1] = lastDigits[2] = lastDigits[3] = -1;
  lastDigits[4] = lastDigits[5] = -1;
  lastDashKey[0] = lastDashKey[1] = -100000;
  forceRedraw();
  logln("text: back to the clock");
}

static void handleButtons() {
  // --- button mapping diagnostic: log every change on the four pads ---
  {
    static uint8_t lastBits = 0xFF;
    uint8_t bits = 0;
    if (digitalRead(PIN_BTN_UP)    == LOW) bits |= 0x01;
    if (digitalRead(PIN_BTN_DOWN)  == LOW) bits |= 0x02;
    if (digitalRead(PIN_BTN_MENU)  == LOW) bits |= 0x04;
    if (digitalRead(PIN_BTN_ENTER) == LOW) bits |= 0x08;
    if (bits != lastBits) {
      logf("btn raw: 0x%02X up=%d down=%d menu=%d enter=%d\n", bits,
           (bits & 0x01) ? 1 : 0, (bits & 0x02) ? 1 : 0,
           (bits & 0x04) ? 1 : 0, (bits & 0x08) ? 1 : 0);
      lastBits = bits;
    }
  }
  // Menu button deliberately does not cycle the display mode: the
  // input-only pads (34/35/36/39) have no internal pull-up, so the
  // pin floats and a naive edge detector fires on its own.
  (void)btnMenu;
  // While a page or the ticker owns the panels, any button returns to the clock
  // (a physical exit that works whatever the third pad turns out to be).
  if (pageActive || tickerActive || textActive) {
    if (buttonPressed(btnDown) || buttonPressed(btnEnter)) {
      if (pageActive) pageStop();
      if (tickerActive) tickerStop();
      if (textActive) textPageStop();
      tone(PIN_BUZZER, 2000, 40);
      return;
    }
  }
  // Right button (GPIO35): show the IP address on the panels for 6 s
  if (buttonPressed(btnDown)) ipShowStart();
  // Left button (GPIO36): short press toggles 12/24 h, a long press (>= 800 ms)
  // returns to the clock from anything.
  {
    static bool held = false, longFired = false;
    static uint32_t since = 0;
    bool level = (digitalRead(PIN_BTN_ENTER) == LOW);      // pressed = LOW
    if (level && !held) {
      held = true; longFired = false; since = millis();
    } else if (level && held && !longFired && millis() - since >= 800) {
      longFired = true;
      if (pageActive) pageStop();
      if (tickerActive) tickerStop();
      if (textActive) textPageStop();
      ipShow = false;
      lastDigits[0] = lastDigits[1] = lastDigits[2] = lastDigits[3] = -1;
      lastDigits[4] = lastDigits[5] = -1;
      lastDashKey[0] = lastDashKey[1] = -100000;
      forceRedraw();
      logln("button: long press - back to clock");
      tone(PIN_BUZZER, 1800, 60);
    } else if (!level && held) {
      held = false;
      if (!longFired) {
        cfgHour12 = !cfgHour12;
        prefs.putBool("hour12", cfgHour12);
        forceRedraw();
        tone(PIN_BUZZER, 2000, 40);
      }
    }
  }
}

// ---------------- Wi-Fi / NTP ---------------------------------------
static void loadSavedTime() {
  uint64_t saved = prefs.getULong64("epoch", 0);
  if (saved < 1000000000ULL) return;
  struct timeval tv = {(time_t)saved, 0}; settimeofday(&tv, nullptr); timeValid = true;
}
// Persist the clock for the no-RTC/no-WiFi case. NVS writes are the only flash
// writes this firmware makes, so keep them rare and skip unchanged values: a
// power loss during an NVS write is what produces "CRC error" NVS warnings.
static void saveTime() {
  time_t now = time(nullptr);
  static time_t last = 0;
  if (now > 1000000000 && now != last) {
    prefs.putULong64("epoch", (uint64_t)now);
    last = now;
  }
}
static void connectWifi() {
  wifiSta = false;
  if (cfgSsid.length() == 0) {
    WiFi.mode(WIFI_AP); WiFi.softAP(AP_SSID);
    logf("WiFi AP: %s %s\n", AP_SSID, WiFi.softAPIP().toString().c_str()); return;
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
    logf("WiFi STA: %s %s\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
  } else {
    WiFi.mode(WIFI_AP_STA); WiFi.softAP(AP_SSID);
    logf("WiFi STA not yet connected to %s; AP %s up, STA retrying\n",
                  cfgSsid.c_str(), WiFi.softAPIP().toString().c_str());
  }
}
static void pollWifi() {
  if (cfgSsid.length() == 0) return;
  if (!wifiSta) {
    if (WiFi.status() == WL_CONNECTED) {
      wifiSta = true;
      logf("WiFi STA: %s %s\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
      syncNtp();
    }
  } else if (WiFi.status() != WL_CONNECTED) {
    wifiSta = false;
    logln("WiFi STA dropped; retrying in background");
  }
}
static bool tryNtpServer(const char *server) {
  configTzTime(TZ_STRING, server);
  struct tm t = {};
  return getLocalTime(&t, 10000);
}
static void syncNtp() {
  if (!wifiSta) return;
  logf("NTP server: %s\n", cfgNtp.c_str());
  bool ok = tryNtpServer(cfgNtp.c_str());
  if (!ok && strcmp(cfgNtp.c_str(), DEFAULT_NTP) != 0) {
    logf("NTP timeout on %s; trying %s\n", cfgNtp.c_str(), DEFAULT_NTP);
    ok = tryNtpServer(DEFAULT_NTP);
  }
  if (ok) {
    timeValid = true; lastNtpSync = millis(); saveTime();
    if (sensorOk) setRtcFromSystem();
    logln("NTP synced");
  } else logln("NTP timeout");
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
    logf("WiFi AP: %s %s\n", AP_SSID, WiFi.softAPIP().toString().c_str()); return;
  }
  WiFi.mode(WIFI_STA); WiFi.setHostname("hg6-clock");
  WiFi.begin(cfgSsid.c_str(), cfgPass.c_str());
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(250);
  if (WiFi.status() == WL_CONNECTED) {
    wifiSta = true;
    logf("WiFi STA: %s %s\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
    syncNtp();
  } else {
    WiFi.mode(WIFI_AP_STA); WiFi.softAP(AP_SSID);
    logf("WiFi STA not yet connected to %s; AP %s up, STA retrying\n",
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
  j += ",\"rssi\":" + String(wifiSta ? WiFi.RSSI() : 0);
  j += ",\"heap\":" + String((unsigned)ESP.getFreeHeap());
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
  if (LittleFS.exists(path)) {
    File f = LittleFS.open(path, "r");
    if (f) {
      // A client that stops reading must not pin the loop inside streamFile().
  server.client().setTimeout(1200);              // bounded, but tolerant of a slow client
      server.streamFile(f, "application/octet-stream");
      f.close();
      return;
    }
  }
  server.send(404, "text/plain", "not found");
}
// ---- small pages -----------------------------------------------------
// Each page stays under ~2 KB: bigger responses lose their body on this link.

// GET / - menu with a live status line

// GET /disp - display + animation settings

// GET /net - Wi-Fi + NTP

// GET /led - LED strip controls

// GET /serial - hidden console page (no menu entry). The log itself comes from
// /log.txt in <=1.6 KB windows so it always fits one socket write.

// GET /log.txt?n=1400 - last n bytes of the RAM log ring
// ---- small pages -----------------------------------------------------
// Each page is a few hundred bytes: bigger responses lose their body on this
// link (single blocking write), so the UI is split.







// ---- small pages -----------------------------------------------------
// Pages are static shells (~700 B); their <option> lists come from /opts so no
// single response is big enough to lose its body on this link.
static void sendPageSmall(const String &s) {
  // No client().setTimeout() here: the handlers that never fail (/status,
  // /s.css) are exactly the ones that do not touch it.
  server.send(200, "text/html", s);
}

// <option> lists, one small response each
static void handleOpts() {
  String k = server.hasArg("k") ? server.arg("k") : "";
  String o;
  if (k == "mode") {
    const char *lbl[] = {"Only time", "Time + dashboard", "Time + digital"};
    const int val[] = {0, 4, 5};
    for (int i = 0; i < 3; i++) {
      o += "<option value=\"" + String(val[i]) + "\"";
      if (cfgDisplayMode == val[i]) o += " selected";
      o += ">" + String(lbl[i]) + "</option>";
    }
  } else if (k == "theme") {
    for (int i = 0; i < 10; i++) {
      o += "<option value=\"" + String(i) + "\"";
      if (cfgTheme == i + 1) o += " selected";
      o += ">" + String(i + 1) + "</option>";
    }
  } else if (k == "unit") {
    o += "<option value=\"C\"";
    if (cfgCelsius) o += " selected";
    o += ">C</option><option value=\"F\"";
    if (!cfgCelsius) o += " selected";
    o += ">F</option>";
  } else if (k == "gif") {
    uint8_t cur = prefs.getUChar("gif", 1);
    for (int i = 0; i < 9; i++) {
      if (!gifExists(i)) continue;
      o += "<option value=\"" + String(i) + "\"";
      if (cfgGifOn && cur == i) o += " selected";
      o += ">";
      if (i == 6)      o += "greyhound";
      else if (i == 7) o += "greyhound b";
      else             o += "gif" + String(i);
      o += "</option>";
    }
    o += "<option value=\"9\"";
    if (!cfgGifOn) o += " selected";
    o += ">off</option>";
  } else if (k == "pass") {
    o = gifPassOptions();
  } else if (k == "rand") {
    o = "<option value=\"0\"";
    if (!cfgGifRand) o += " selected";
    o += ">same animation</option><option value=\"1\"";
    if (cfgGifRand) o += " selected";
    o += ">randomise</option>";
  } else if (k == "pos") {
    const char *pl3[] = {"top", "middle", "bottom"};
    for (int i = 0; i < 3; i++) {
      o += "<option value=\"" + String(i) + "\"";
      if (cfgGifPos == i) o += " selected";
      o += ">" + String(pl3[i]) + " of the panel</option>";
    }
  } else if (k == "gap") {
    const uint16_t gc[] = {0, 1000, 2000, 3000, 5000, 8000, 10000, 15000};
    for (int i = 0; i < 8; i++) {
      o += "<option value=\"" + String(gc[i]) + "\"";
      if (cfgGifGapMs == gc[i]) o += " selected";
      o += ">" + (i == 0 ? String("no pause") : String(gc[i] / 1000) + " s pause") + "</option>";
    }
  } else if (k == "loops") {
    const uint8_t lc[] = {1, 2, 3, 5, 8, 10, 15, 20};
    for (int i = 0; i < 8; i++) {
      o += "<option value=\"" + String(lc[i]) + "\"";
      if (cfgGifLoops == lc[i]) o += " selected";
      o += ">" + String(lc[i]) + " passes</option>";
    }
  } else if (k == "led") {
    const char *lbl[] = {"Off", "Solid", "Breathe", "Rainbow"};
    for (int i = 0; i < 4; i++) {
      o += "<option value=\"" + String(i) + "\"";
      if (cfgLedMode == i) o += " selected";
      o += ">" + String(lbl[i]) + "</option>";
    }
  }
  server.client().setTimeout(1200);
  server.send(200, "text/html", o);
}

static void handleCompact() {                      // menu
  String s = FPSTR(MENU_UI);
  s.replace("%IP%", wifiSta ? WiFi.localIP().toString() : WiFi.softAPIP().toString());
  sendPageSmall(s);
}
static void handleDispPage() {
  String s = FPSTR(DISP_UI);
  s.replace("%BRIGHT%", String(cfgBrightness));
  sendPageSmall(s);
}
static void handleAnimPage() {
  sendPageSmall(FPSTR(ANIM_UI));
}
static void handleLedPage() {
  String s = FPSTR(LED_UI);
  char b[8];
  snprintf(b, sizeof(b), "%06X", (unsigned)cfgLedColour);
  s.replace("%LEDCOLOUR%", b);
  s.replace("%LEDBRIGHT%", String(cfgLedBrightness));
  snprintf(b, sizeof(b), "%u", (unsigned)cfgLedSpeed);
  s.replace("%LEDSPEED%", b);
  sendPageSmall(s);
}
static void handleNetPage() {
  String s = FPSTR(NET_UI);
  s.replace("%SSID%", htmlEscape(cfgSsid));
  s.replace("%NTP%", htmlEscape(cfgNtp));
  sendPageSmall(s);
}
static void handleSerialPage() {
  String s = FPSTR(SERIAL_UI);
  s.replace("%IP%", wifiSta ? WiFi.localIP().toString() : WiFi.softAPIP().toString());
  sendPageSmall(s);
}

static void handleLogTxt() {
  int want = server.hasArg("n") ? server.arg("n").toInt() : 1400;
  if (want < 100) want = 100;
  if (want > 1600) want = 1600;
  if ((int)logUsed < want) want = (int)logUsed;
  String out;
  if (want > 0) {
    out.reserve((unsigned)(want + 1));
    uint16_t start = (uint16_t)((logHead + LOG_RING - (uint16_t)want) % LOG_RING);
    for (int i = 0; i < want; i++) out += logRing[(uint16_t)((start + i) % LOG_RING)];
  }
  server.client().setTimeout(1200);
  server.send(200, "text/plain", out);
}

static String htmlEscape(const String &s);   // defined below, used by the page handlers
// GET / - compact page (~3 KB, fits in one TCP write, so the clock cannot wedge
// while a browser loads it). The full stock page is still served at /stock.
// GET /led - LED strip controls on their own page, so the main page stays small
// enough to fit one socket write on this link.
// Select options for how long one pass across the six panels takes.
static String gifPassOptions() {
  static const uint16_t ms[] = {2000, 3000, 5000, 8000, 12000, 20000};
  static const char *lbl[] = {"2 s", "3 s", "5 s (default)", "8 s", "12 s", "20 s"};
  String o;
  bool found = false;
  for (int i = 0; i < 6; i++) {
    if (cfgGifPassMs == ms[i]) found = true;
    o += "<option value=\"" + String(ms[i]) + "\"";
    if (cfgGifPassMs == ms[i]) o += " selected";
    o += ">" + String(lbl[i]) + "</option>";
  }
  if (!found)
    o += "<option value=\"" + String(cfgGifPassMs) + "\" selected>" +
         String(cfgGifPassMs / 1000.0f, 1) + " s</option>";
  return o;
}
// GET / - stock V1.0.9 settings page from app0.bin, with an Admin block
// (Wi-Fi credentials, current IP, NTP server, animation speed) injected.
// Push a flash string out in small chunks so no single write can block the
// loop for long (see handleIndex).
// The page is streamed in three chunks: building it as one String needs
// ~35 KB of peak heap and silently came back empty at runtime.
static void handleHomeNum() { // app0-extract JS polls /home?num=N
  int num = server.arg("num").toInt(); String out;
  struct tm t = {};
  bool haveTime = getLocalTime(&t, 10);
  switch (num) {
    case 1: out = String(cfgDisplayMode == 0 ? 0 : cfgDisplayMode == 4 ? 1 : 2); break; // display select 0-2
    case 2: out = String(cfgTheme - 1); break; // theme select 0..9
    case 3: out = cfgGifOn ? String(prefs.getUChar("gif", 1)) : String(6); break; // 6 = off
    case 4: out = haveTime ? String(t.tm_year + 1900 - 2000) : "0"; break; // year-2000
    case 5: out = haveTime ? String(t.tm_mon + 1) : "1"; break;
    case 6: out = haveTime ? String(t.tm_mday) : "1"; break;
    case 7: out = haveTime ? String(t.tm_hour) : "0"; break;
    case 8: out = haveTime ? String(t.tm_min) : "0"; break;
    case 9: out = haveTime ? String(t.tm_sec) : "0"; break;
    case 10: out = cfgHour12 ? "true" : "false"; break; // switch12_24
    case 11: out = cfgDateMDY ? "1" : "2"; break;   // MM/DD vs DD/MM select
    case 12: out = cfgCelsius ? "true" : "false"; break;
    case 13: out = cfgAlarmOn ? "true" : "false"; break;
    case 14: out = String(cfgAlarmH); break;
    case 15: out = String(cfgAlarmM); break;
    case 16: out = String(cfgLedMode); break;
    case 17: out = String(cfgLedBrightness); break; // ws2812brightness range
    case 18: out = String(cfgLedSpeed); break; // ws2812speed range
    case 19: out = String(cfgBrightness); break; // screen range
    case 20: out = cfgNightMode ? "true" : "false"; break;
    case 21: out = String(cfgNightStartH); break;
    case 22: out = String(cfgNightStartM); break;
    case 23: out = String(cfgNightStopH); break;
    case 24: out = String(cfgNightStopM); break;
    case 25: out = String(cfgNightBrightness); break;
    case 26: out = String(cfgGifPassMs); break;           // pass time, ms
    case 27: out = String(cfgGifPassMs / 1000); break;    // pass time, seconds
    case 28: out = cfgGifRand ? "true" : "false"; break;  // randomise
    case 29: out = String(cfgGifLoops); break;            // passes per animation
    case 30: out = String(cfgGifGapMs / 1000); break;     // pause between sweeps, seconds
    case 31: out = cfgGifPos == 0 ? "top" : (cfgGifPos == 1 ? "middle" : "bottom"); break;
    default: out = ""; break;
  }
  server.send(200, "text/plain", out);
}
// The stock settings page sets the clock field by field:
// /year?getstate=2026, /month?getstate=3, /Hour?getstate=14, ...
// field: 0 year, 1 month, 2 day, 3 hour, 4 minute, 5 second
static void setClockField(int field) {
  struct tm t = {};
  if (!getLocalTime(&t, 10)) {
    time_t now = time(nullptr);
    if (now > 1000000000) localtime_r(&now, &t); else memset(&t, 0, sizeof(t));
  }
  int v = server.arg("getstate").toInt();
  switch (field) {
    case 0: t.tm_year = constrain(v, 2000, 2099) - 1900; break;
    case 1: t.tm_mon  = constrain(v, 1, 12) - 1; break;
    case 2: t.tm_mday = constrain(v, 1, 31); break;
    case 3: t.tm_hour = constrain(v, 0, 23); break;
    case 4: t.tm_min  = constrain(v, 0, 59); break;
    case 5: t.tm_sec  = constrain(v, 0, 59); break;
  }
  t.tm_isdst = 0;
  time_t epoch = mktime(&t);
  struct timeval tv = { epoch, 0 };
  settimeofday(&tv, nullptr);
  timeValid = true;
  if (sensorOk) setRtcFromSystem();   // keep the DS3231 in step
  saveTime();                         // and the flash fallback
  forceRedraw();
  logf("web set field %d -> %d (epoch %ld)\n", field, v, (long)epoch);
  server.send(200, "text/plain", "ok");
}
static void confirmOtaIfPending() {
  const esp_partition_t *p = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  if (p && esp_ota_get_state_partition(p, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
    esp_ota_mark_app_valid_cancel_rollback();
    logln("OTA image marked valid");
  }
}

// ---------------- setup / loop --------------------------------------
// MQTT needs everything above (prefs, cfg*, the panel helpers), so it is
// included here rather than with the other headers.
static void restoreDefaults();     // defined below, used by the MQTT commands
#include "hg6_mqtt.h"



// ---------------- animation upload (multipart POST /gifup) ------------
// Writes the uploaded file straight into LittleFS, e.g.
//   curl -F "file=@greyhound.gif;filename=6.gif" http://<clock>/gifup
static File gifUpFile;
static bool gifUpOk = false;
static void handleGifUpDone() {
  if (gifUpFile) gifUpFile.close();
  logf("gifup: finished (%s)\n", gifUpOk ? "stored" : "failed");
  server.send(200, "text/plain", gifUpOk ? "stored" : "failed");
  gifUpOk = false;
}
static void handleGifUpData() {
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    if (gifUpFile) gifUpFile.close();
    String name = up.filename;
    if (!name.startsWith("/")) name = String("/gif/") + name;
    logf("gifup: start %s\n", name.c_str());
    gifUpFile = LittleFS.open(name, "w");
    gifUpOk = (bool)gifUpFile;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (gifUpFile) gifUpFile.write(up.buf, up.currentSize);
  } else if (up.status == UPLOAD_FILE_END) {
    if (gifUpFile) {
      gifUpFile.close();
      gifUpOk = true;
      gifRescan();   // a new animation may have arrived
      logf("gifup: wrote %u bytes\n", (unsigned)up.totalSize);
    }
  }
}

// ---------------- factory defaults (as configured 2026-12-31) ----------
#define DEF_THEME        7
#define DEF_DISPLAY_MODE 4
#define DEF_BRIGHTNESS   188
#define DEF_LED_MODE     2          // Breathe
#define DEF_LED_BRIGHT   140
#define DEF_LED_SPEED    800
#define DEF_LED_COLOUR   0x00A0FF
#define DEF_GIF          2
#define DEF_GIF_PASS     5000
#define DEF_GIF_POS      2          // bottom
#define DEF_GIF_LOOPS    3
#define DEF_GIF_GAP      2000
#define DEF_TICK_MS      150
#define DEF_TICK_SIZE    6
#define DEF_TICK_COLOUR  0xFFFF

// Reset the settings the user can change, without touching WiFi/MQTT/NTP.
static void restoreDefaults() {
  logln("settings: restoring defaults");
  prefs.putInt("theme", DEF_THEME);
  prefs.putUChar("displaymode", DEF_DISPLAY_MODE);
  prefs.putUChar("bright", DEF_BRIGHTNESS);
  prefs.putUChar("ledmode", DEF_LED_MODE);
  prefs.putUInt("ledcolour", DEF_LED_COLOUR);
  prefs.putUChar("ledbright", DEF_LED_BRIGHT);
  prefs.putUShort("ledspeed", DEF_LED_SPEED);
  prefs.putBool("celsius", true);
  prefs.putBool("hour12", true);
  prefs.putBool("timefromt", false);
  prefs.putBool("gifon", true);
  prefs.putUChar("gif", DEF_GIF);
  prefs.putUShort("gifpass", DEF_GIF_PASS);
  prefs.putUChar("gifpos", DEF_GIF_POS);
  prefs.putBool("gifrand", true);
  prefs.putUChar("gifloops", DEF_GIF_LOOPS);
  prefs.putUShort("gifgap", DEF_GIF_GAP);
  prefs.putUShort("tickms", DEF_TICK_MS);
  prefs.putUChar("ticksz", DEF_TICK_SIZE);
  prefs.putUShort("tickcol", DEF_TICK_COLOUR);
  prefs.putBool("nightmode", false);
  prefs.putBool("alarmon", false);
  delay(200);
  logln("settings: defaults saved, restarting");
  ESP.restart();
}

void setup() {
  // Backlight OFF before anything else. GPIO4 floats low at power-on, so the six
  // backlights are otherwise lit during the whole of setup - the biggest current
  // draw at the moment the supply is weakest. HIGH = off (see applyBacklight).
  pinMode(PIN_BL_A, OUTPUT);
  digitalWrite(PIN_BL_A, HIGH);
  pinMode(PIN_BL_B, OUTPUT);
  digitalWrite(PIN_BL_B, LOW);

  Serial.begin(115200); delay(300);

  // If boot ever hangs, reboot instead of sitting there dark until someone
  // unplugs it. Resets are posted around the long operations below.
  esp_task_wdt_init(45, true);
  esp_task_wdt_add(NULL);
  logln("\nHG6 customer firmware (app1)");
  // Why did we boot? BROWNOUT/PANIC/TASK_WDT here explain a "blank screen"
  // boot that a power cycle merely papers over.
  {
    const char *why = "OTHER";
    switch (esp_reset_reason()) {
      case ESP_RST_POWERON:   why = "POWERON";   break;
      case ESP_RST_EXT:       why = "EXT_PIN";   break;
      case ESP_RST_SW:        why = "SW_RESET";  break;
      case ESP_RST_PANIC:     why = "PANIC";     break;
      case ESP_RST_INT_WDT:   why = "INT_WDT";   break;
      case ESP_RST_TASK_WDT:  why = "TASK_WDT";  break;
      case ESP_RST_WDT:       why = "WDT";       break;
      case ESP_RST_DEEPSLEEP: why = "DEEPSLEEP"; break;
      case ESP_RST_BROWNOUT:  why = "BROWNOUT";  break;
      case ESP_RST_SDIO:      why = "SDIO";      break;
      default: break;
    }
    logf("boot: reset reason=%d (%s)\n", (int)esp_reset_reason(), why);
  }
  setenv("TZ", TZ_STRING, 1); tzset();

  // NVS can come back with a CRC error after a power loss mid-write; erase and
  // start clean rather than running on defaults with a broken namespace.
  if (!prefs.begin("hg6cust", false)) {
    logln("NVS: open failed (CRC?), erasing namespace");
    nvs_flash_erase();
    nvs_flash_init();
    prefs.begin("hg6cust", false);
  }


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
      logf("WiFi: migrated %s from hg6_clock\n", cfgSsid.c_str());
    }
  }
  logf("WiFi config: ssid='%s' ntp='%s'\n", cfgSsid.c_str(), cfgNtp.c_str());
  logf("Brightness: cfgBrightness=%d nightMode=%d displayMode=%d theme=%d\n",
                (int)cfgBrightness, (int)cfgNightMode, (int)cfgDisplayMode, (int)cfgTheme);
  cfgTheme = prefs.getInt("theme", 1); if (cfgTheme < 1 || cfgTheme > 10) cfgTheme = 1;
  cfgDisplayMode = prefs.getUChar("displaymode", 4); // Time+Dash, like stock
  if (!prefs.getBool("v2", false)) { cfgDisplayMode = 4; prefs.putUChar("displaymode", 4); prefs.putBool("v2", true); }
#ifdef HG6_FORCE_GIF_TEST
  cfgDisplayMode = 3; // test build only
#endif
  cfgBrightness = prefs.getUChar("bright", 128);
  // Brightness 0 and 255 land on the dead ends of the backlight PWM, so a
  // stored extreme (e.g. clobbered by the old shared LED slider) would boot
  // to a black screen. Recover to a sane mid value.
  if (cfgBrightness < 8 || cfgBrightness > 247) {
    logf("brightness %d is outside the usable range, using 128\n", (int)cfgBrightness);
    cfgBrightness = 128;
    prefs.putUChar("bright", cfgBrightness);
  }
  cfgLedBrightness = prefs.getUChar("ledbright", 128);
  cfgLedMode = prefs.getUChar("ledmode", 0); cfgLedColour = prefs.getUInt("ledcolour", 0xFF8040);
  cfgLedSpeed = prefs.getUShort("ledspeed", 1000);
  cfgCelsius = prefs.getBool("celsius", true); cfgHour12 = prefs.getBool("hour12", false);
  cfgGifOn = prefs.getBool("gifon", true);
  cfgGifPassMs = prefs.getUShort("gifpass", 5000);
  cfgGifPos = prefs.getUChar("gifpos", 2);
  if (cfgGifPos > 2) cfgGifPos = 2;
  gifY = (cfgGifPos == 0) ? 0 : (cfgGifPos == 1 ? 40 : 80);
  cfgGifRand = prefs.getBool("gifrand", false);
  cfgGifLoops = prefs.getUChar("gifloops", 3);
  if (cfgGifLoops < 1 || cfgGifLoops > 50) cfgGifLoops = 3;
  cfgGifGapMs = prefs.getUShort("gifgap", 0);
  tickerStepMs = prefs.getUShort("tickms", 150);
  if (tickerStepMs < 50 || tickerStepMs > 2000) tickerStepMs = 150;
  tickerSize = prefs.getUChar("ticksz", 6);
  if (tickerSize < 2 || tickerSize > 7) tickerSize = 6;
  tickerColour = prefs.getUShort("tickcol", 0xFFFF);
  if (cfgGifGapMs > 30000) cfgGifGapMs = 0;
  if (cfgGifPassMs < 1000 || cfgGifPassMs > 30000) cfgGifPassMs = 5000;
  cfgDateMDY = prefs.getBool("timefromt", false);
  cfgNightMode = prefs.getBool("nightmode", false); cfgNightBrightness = prefs.getUChar("nightbright", 20);
  cfgNightStartH = prefs.getUChar("nightsh", 23); cfgNightStartM = prefs.getUChar("nightsm", 0);
  cfgNightStopH = prefs.getUChar("nighteh", 6);   cfgNightStopM = prefs.getUChar("nightem", 0);
  cfgAlarmOn = prefs.getBool("alarmon", false); cfgAlarmH = prefs.getUChar("alarmh", 7);
  cfgAlarmM = prefs.getUChar("alarmm", 0);

  backlightOn();
  logln("stage: panels");
  initPanels(); // includes the 3 s per-panel settle; takes ~20 s by design
  confirmOtaIfPending(); // panels proven - confirm before Wi-Fi/NTP

  mountFs();
  gifRescan();

  // Base image for the GIF overlay: 480x80 RGB565 (76.8 KB). Prefer PSRAM;
  // without it the animation still runs, but erases to black between frames.
  {
    size_t need = (size_t)GIF_SPAN * GIF_H * 2;
    uint32_t heapBefore = ESP.getFreeHeap();
    gifBand = (uint16_t *)heap_caps_malloc(need, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!gifBand) gifBand = (uint16_t *)heap_caps_malloc(need, MALLOC_CAP_8BIT);
    if (gifBand) memset(gifBand, 0, need);
    logf("gif band %u B: %s (heap %u -> %u)\n", (unsigned)need,
                  gifBand ? "ok" : "FAILED", (unsigned)heapBefore,
                  (unsigned)ESP.getFreeHeap());
  }

  // I2C after the display is up: GPIO21 (SDA hypothesis) is also a
  // gpio_seq pin, so log the scan and let the user verify the result.
  Wire.begin(PIN_SDA, PIN_SCL); Wire.setClock(100000);
  logf("I2C: SHT3x(0x44)=%d DS3231(0x68)=%d\n", i2cPresent(I2C_ADDR_SHT3X), i2cPresent(I2C_ADDR_DS3231));
  sensorOk = i2cPresent(I2C_ADDR_DS3231);

  // LEDC backlight on GPIO4 (channel 1 in core 3; stock used ch 15).
  // Inverted: backlight is on when GPIO4 is low (see applyBacklight).
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttachChannel(PIN_BL_A, 5000, 8, 1);          // 3.x: pin, freq, res, channel
#else
  ledcSetup(1, 5000, 8);                            // 2.x: channel, freq, res
  ledcAttachPin(PIN_BL_A, 1);
#endif
  applyBacklight(nullptr);   // same clamped mapping as the loop uses
  // Deliberately do NOT re-drive GPIO21 LOW here: Wire.begin() just made
  // it SDA. If the scan above found a sensor, 21 is the bus; if panels
  // 2-4 go dark, 21 was a backlight gate and SDA is another pin.

  // Input-only pads (34/35/39/36): use internal pull-ups - floating pads
  // otherwise read LOW constantly and the menu button cycles the mode.
  pinMode(PIN_BTN_UP, INPUT_PULLUP); pinMode(PIN_BTN_DOWN, INPUT_PULLUP);
  pinMode(PIN_BTN_MENU, INPUT_PULLUP); pinMode(PIN_BTN_ENTER, INPUT_PULLUP);
  // the pads are input-only (no internal pull-up): remember their real idle level
  btnUp.last = digitalRead(PIN_BTN_UP);
  btnDown.last = digitalRead(PIN_BTN_DOWN);
  btnMenu.last = digitalRead(PIN_BTN_MENU);
  btnEnter.last = digitalRead(PIN_BTN_ENTER);
  rgb.begin(); rgb.setBrightness(cfgLedBrightness); rgb.clear(); rgb.show();

  // Time priority: DS3231 -> saved epoch -> NTP (overwrites both).
  setSystemTimeFromRtc();
  loadSavedTime();

  logln("stage: wifi");
  connectWifi();
  server.on("/", HTTP_GET, handleCompact);      // menu
  server.on("/disp", HTTP_GET, handleDispPage); // display + animation
  server.on("/net", HTTP_GET, handleNetPage);   // wi-fi + ntp
  server.on("/led", HTTP_GET, handleLedPage);   // led strip
  server.on("/anim", HTTP_GET, handleAnimPage); // animation + pass time
  server.on("/opts", HTTP_GET, handleOpts);      // <option> lists, tiny
  server.on("/s.css", HTTP_GET, []() { server.send_P(200, "text/css", CSS_UI); });
  server.on("/serial", HTTP_GET, handleSerialPage); // hidden console page
  server.on("/log.txt", HTTP_GET, handleLogTxt);    // console ring, small windows
  server.on("/mqttcfg", HTTP_GET, handleMqttCfg); // MQTT broker settings
  server.on("/mqtt", HTTP_GET, saveMqttCfg);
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
  server.on("/keysound", HTTP_GET, []() {
    if (server.hasArg("getstate")) prefs.putBool("keysound", server.arg("getstate").toInt() != 0);
    server.send(200, "text/plain", prefs.getBool("keysound", true) ? "1" : "0");
  });
  server.on("/timefromt", HTTP_GET, []() {   // stock values: 1 = MM/DD, 2 = DD/MM
    if (server.hasArg("getstate")) {
      int v = server.arg("getstate").toInt();
      cfgDateMDY = (v == 1);                 // 0/1 from a checkbox also works
      prefs.putBool("timefromt", cfgDateMDY);
      forceRedraw();
    }
    server.send(200, "text/plain", cfgDateMDY ? "1" : "2");
  });
  // Clock fields, as posted by the stock page (/year?getstate=...).
  server.on("/year",   HTTP_GET, []() { setClockField(0); });
  server.on("/month",  HTTP_GET, []() { setClockField(1); });
  server.on("/day",    HTTP_GET, []() { setClockField(2); });
  server.on("/Hour",   HTTP_GET, []() { setClockField(3); });
  server.on("/minute", HTTP_GET, []() { setClockField(4); });
  server.on("/second", HTTP_GET, []() { setClockField(5); });
  server.on("/updateCity", HTTP_GET, []() { if (server.hasArg("city")) prefs.putString("city", server.arg("city")); server.send(200, "text/plain", "ok"); });
  server.on("/ws2812", HTTP_POST, []() { server.send(200, "text/plain", "ok"); });
  server.on("/led", HTTP_POST, []() { server.send(200, "text/plain", "ok"); });
  server.on("/ntp", HTTP_GET, handleNtp);
  server.on("/scanwifi", HTTP_GET, handleScanWifi);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/theme", HTTP_GET, handleTheme);
  server.on("/check", HTTP_GET, handleCheck);
  server.on("/gifdiag", HTTP_GET, []() {   // print overlay state, repaint the band from cache
    logf("gifdiag: pos=%ld drawn=%ld on=%d open=%d\n", (long)gifAnimPos,
                  (long)gifDrawnPos, (int)cfgGifOn, (int)gifOpen);
    gifBandStats("gifdiag");
    gifBandAscii();
    for (int x = 0; x < GIF_SPAN; x += PANEL_W) pushBand(x, PANEL_W, -1);
    csSelectOne(-1);
    server.send(200, "text/plain", "ok");
  });
  server.on("/restart", HTTP_GET, []() { server.send(200, "text/plain", "restarting"); delay(300); ESP.restart(); });
  // Repaint everything without touching the SPI bus: recovers a display that
  // was left showing an old/partial frame.
  server.on("/redisplay", HTTP_GET, []() {
    server.send(200, "text/plain", "repainting");
    lastDashKey[0] = lastDashKey[1] = -100000;
    forceRedraw();
    applyBacklight(nullptr);
  });
  // Full panel re-init (reset pulse + tft.begin + 18 s settle). This is the
  // software equivalent of power-cycling for a panel that never initialised:
  // answer first, then spend ~20 s rebuilding the display.
  server.on("/reinit", HTTP_GET, []() {
    server.send(200, "text/plain", "re-initialising the panels (~20 s)");
    delay(200);
    initPanels();
    lastDashKey[0] = lastDashKey[1] = -100000;
    forceRedraw();
    logln("display re-initialised via /reinit");
  });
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

  server.on("/gifup", HTTP_POST, handleGifUpDone, handleGifUpData);
  server.on("/giflist", HTTP_GET, []() {   // animation select: 0..8, 9 = off
    uint8_t g = prefs.getUChar("gif", 1);
    if (server.hasArg("getstate")) {
      int v = server.arg("getstate").toInt();
      if (v >= 9) {                          // "close": no animation
        stopGifOverlay();
        prefs.putBool("gifon", false);
      } else {
        g = (uint8_t)constrain(v, 0, 8);
        prefs.putUChar("gif", g);
        cfgGifOn = true; prefs.putBool("gifon", true);
        if (gifOpen) { gif.close(); gifOpen = false; }
        gifIdxOpen = -1;                     // restart the new one at the left edge
        forceRedraw();
      }
    }
    server.send(200, "text/plain", String(g));
  });
  // Animation pass time: how long the sprite takes to cross all six panels.
  server.on("/gifpass", HTTP_GET, []() {
    if (server.hasArg("getstate")) {
      cfgGifPassMs = (uint16_t)constrain(server.arg("getstate").toInt(), 1000, 30000);
      prefs.putUShort("gifpass", cfgGifPassMs);
    }
    server.send(200, "text/plain", String(cfgGifPassMs));
  });
  // Legacy percent endpoint: 100 % = 5 s per pass, 200 % = 2.5 s, 50 % = 10 s.
  server.on("/text", HTTP_GET, []() {
    if (server.hasArg("off")) { textPageStop(); server.send(200, "text/plain", "clock"); return; }
    if (server.hasArg("t")) {
      textPageStart(server.arg("t"));
      server.send(200, "text/plain", "text: " + textL1 + " / " + textL2);
      return;
    }
    server.send(400, "text/plain", "t?");
  });
  server.on("/ticker", HTTP_GET, []() {
    if (server.hasArg("off")) {
      tickerStop();
      server.send(200, "text/plain", "clock");
      return;
    }
    if (server.hasArg("t")) {
      if (server.hasArg("ms")) {
        tickerStepMs = (uint16_t)constrain(server.arg("ms").toInt(), 50, 2000);
        prefs.putUShort("tickms", tickerStepMs);
      }
      if (server.hasArg("size")) {
        tickerSize = (uint8_t)constrain(server.arg("size").toInt(), 2, 7);
        prefs.putUChar("ticksz", tickerSize);
      }
      if (server.hasArg("colour")) {
        tickerColour = parseColour565(server.arg("colour"));
        prefs.putUShort("tickcol", tickerColour);
      }
      tickerStart(server.arg("t"));
      server.send(200, "text/plain", "ticker: " + server.arg("t"));
      return;
    }
    server.send(400, "text/plain", "t?");
  });
  server.on("/defaults", HTTP_GET, []() {
    server.send(200, "text/plain", "restoring defaults");
    delay(300);
    restoreDefaults();
  });
  server.on("/page", HTTP_GET, []() {
    if (server.hasArg("url")) {
      pageUrl = server.arg("url");
      pageRequest = true;
      server.send(200, "text/plain", "fetching " + pageUrl);
    } else {
      server.send(400, "text/plain", "url?");
    }
  });
  server.on("/pageoff", HTTP_GET, []() {
    pageOffRequest = true;
    server.send(200, "text/plain", "clock");
  });
  server.on("/gifpos", HTTP_GET, []() {
    if (server.hasArg("getstate")) {
      cfgGifPos = (uint8_t)constrain(server.arg("getstate").toInt(), 0, 2);
      prefs.putUChar("gifpos", cfgGifPos);
      gifY = (cfgGifPos == 0) ? 0 : (cfgGifPos == 1 ? 40 : 80);
      gifDrawnPos = -1;                 // band contents move: re-capture from scratch
      forceRedraw();
    }
    server.send(200, "text/plain", cfgGifPos == 0 ? "top" : (cfgGifPos == 1 ? "middle" : "bottom"));
  });
  server.on("/gifrand", HTTP_GET, []() {
    if (server.hasArg("getstate")) {
      cfgGifRand = (server.arg("getstate").toInt() != 0);
      prefs.putBool("gifrand", cfgGifRand);
      gifPassCount = 0;
    }
    server.send(200, "text/plain", cfgGifRand ? "randomise" : "same animation");
  });
  server.on("/gifgap", HTTP_GET, []() {
    if (server.hasArg("getstate")) {
      cfgGifGapMs = (uint16_t)constrain(server.arg("getstate").toInt(), 0, 30000);
      prefs.putUShort("gifgap", cfgGifGapMs);
    }
    server.send(200, "text/plain", String(cfgGifGapMs));
  });
  server.on("/gifloops", HTTP_GET, []() {
    if (server.hasArg("getstate")) {
      cfgGifLoops = (uint8_t)constrain(server.arg("getstate").toInt(), 1, 50);
      prefs.putUChar("gifloops", cfgGifLoops);
      gifPassCount = 0;
    }
    server.send(200, "text/plain", String(cfgGifLoops));
  });
  server.on("/gifspeed", HTTP_GET, []() {
    if (server.hasArg("getstate")) {
      int pct = constrain(server.arg("getstate").toInt(), 25, 400);
      cfgGifPassMs = (uint16_t)constrain(5000 * 100 / pct, 1000, 30000);
      prefs.putUShort("gifpass", cfgGifPassMs);
    }
    server.send(200, "text/plain", String(500000UL / cfgGifPassMs));
  });
  server.on("/save", HTTP_GET, []() { // stock JS: /save?option=N selects the animation
    if (server.hasArg("option")) {
      uint8_t g = constrain(server.arg("option").toInt(), 0, 5);
      prefs.putUChar("gif", g);
      cfgGifOn = true; prefs.putBool("gifon", true);
      if (gifOpen) { gif.close(); gifOpen = false; }
      gifIdxOpen = -1;
      forceRedraw();
    }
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
  server.on("/Ws2812", HTTP_GET, []() { if (server.hasArg("ledBrightness")) { cfgLedBrightness = constrain(server.arg("ledBrightness").toInt(), 0, 255); prefs.putUChar("ledbright", cfgLedBrightness); } server.send(200, "text/plain", "ok"); });
  server.on("/Ws2812Speed", HTTP_GET, []() { if (server.hasArg("speed")) { cfgLedSpeed = constrain(server.arg("speed").toInt(), 100, 65535); prefs.putUShort("ledspeed", cfgLedSpeed); } server.send(200, "text/plain", "ok"); });
  server.on("/Ws2812Mode", HTTP_GET, []() { if (server.hasArg("getstate")) { cfgLedMode = (uint8_t)constrain(server.arg("getstate").toInt(), 0, 3); prefs.putUChar("ledmode", cfgLedMode); } server.send(200, "text/plain", String(cfgLedMode)); });
  // Whole-strip colour (the stock page only had per-LED /sendColorN routes).
  server.on("/Ws2812Colour", HTTP_GET, []() {
    if (server.hasArg("r") && server.hasArg("g") && server.hasArg("b")) {
      cfgLedColour = rgb.Color(constrain(server.arg("r").toInt(), 0, 255),
                               constrain(server.arg("g").toInt(), 0, 255),
                               constrain(server.arg("b").toInt(), 0, 255));
      prefs.putUInt("ledcolour", cfgLedColour);
      // Picking a colour must be visible: solid/breathe use this colour, but
      // "off" and "rainbow" (which cycles its own colours) would ignore it.
      if (cfgLedMode != 1 && cfgLedMode != 2) {
        cfgLedMode = 1;
        prefs.putUChar("ledmode", cfgLedMode);
      }
    }
    char out[8];
    snprintf(out, sizeof(out), "%06X", (unsigned)cfgLedColour);
    updateRgb();
    server.send(200, "text/plain", out);
  });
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

  logln("stage: ntp");
  syncNtp();

  struct tm t = {};
  if (!getLocalTime(&t, 10)) {
    time_t now = time(nullptr);
    if (now > 1000000000) localtime_r(&now, &t); else memset(&t, 0, sizeof(t));
  }
  logf("stage: first draw (fsOk=%d haveTime=%d)\n", (int)fsOk, (int)getLocalTime(&t, 100));
  drawDisplay(t, true);
  gifBandStats("after first draw");
  logln("stage: first draw done");
  confirmOtaIfPending();
  mqttBegin();
  logln("HG6 customer firmware ready");
}
void loop() {
  esp_task_wdt_reset();
  server.handleClient();
  mqttLoop();
  pollWifi(); // join STA when it appears; sync NTP on (re)connect
  handleButtons();
  if (pageOffRequest) pageStop();
  if (pageRequest) { pageRequest = false; pageShow(pageUrl); }
  if (textActive) return;      // static text owns the panels
  if (tickerTick()) return;    // the ticker owns the panels
  if (pageActive) return;      // the fetched page owns the panels
  if (ipShowTick()) return;   // the address owns the panels for 6 s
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
    playGifFrame();                     // animation on its own, black background
  } else {
    if (millis() - lastDraw >= 1000) {
      lastDraw = millis();
      if (haveTime) drawDisplay(t, false);
    }
    if (cfgGifOn) playGifFrame();       // sprite composited over the digits
  }
  updateRgb();
  if (wifiSta && lastNtpSync && millis() - lastNtpSync > 6UL * 3600UL * 1000UL) syncNtp();
  // Every 30 min instead of every 10: fewer NVS writes, fewer chances of a
  // corrupted setting if the power is pulled mid-write.
  if (millis() - lastSave >= 1800000UL) { lastSave = millis(); saveTime(); }
  delay(2);
}
