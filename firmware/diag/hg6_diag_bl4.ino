/* hg6_diag_bl4 — find what kills the backlight in the customer build.
 * Baseline: Wire + LEDC duty 200 + text digits (known lit).
 * A: baseline
 * B: + Adafruit_NeoPixel rgb.begin()/show() on pin 12
 * C: + pinMode buttons 34/35/39/36
 * D: + WiFi STA connect (credentials from hg6cust Preferences)
 * E: + drawDigitJpg (mode1_8) instead of text
 * Each stage 40 s, text digits redrawn (except E). Serial prints stage.
 */
#include <Arduino.h>
#include <WiFi.h>
#include <Wire.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <TJpg_Decoder.h>
#include <Adafruit_NeoPixel.h>
#include <TFT_eSPI.h>

#define PIN_DC 25
#define PIN_RST 26
static const int CS[6] = {13, 15, 5, 14, 27, 33};
TFT_eSPI tft;
Adafruit_NeoPixel rgb(6, 12, NEO_GRB + NEO_KHZ800);
Preferences prefs;
String cfgSsid, cfgPass;

static void hwReset() {
  digitalWrite(PIN_RST, HIGH); delay(10);
  digitalWrite(PIN_RST, LOW);  delay(10);
  digitalWrite(PIN_RST, HIGH); delay(150);
}
static void csSelectOne(int pin) {
  tft.dmaWait();
  for (int i = 0; i < 6; i++) digitalWrite(CS[i], (CS[i] == pin) ? LOW : HIGH);
}
static void csReclaim() {
  for (int i = 0; i < 6; i++) {
    gpio_reset_pin((gpio_num_t)CS[i]); pinMode(CS[i], OUTPUT); digitalWrite(CS[i], HIGH);
  }
}
static void setBl(int pin, bool high) {
  gpio_reset_pin((gpio_num_t)pin); pinMode(pin, OUTPUT); digitalWrite(pin, high ? HIGH : LOW);
}
static void drawText() {
  for (int p = 0; p < 6; p++) {
    csSelectOne(CS[p]);
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(6);
    tft.setCursor(22, 56);
    tft.print('8');
    csSelectOne(-1);
    delay(200);
  }
}
static bool jpgBlock(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t *bitmap) {
  tft.pushImage(x, y, w, h, bitmap);
  return true;
}
static void drawJpgAll() {
  for (int p = 0; p < 6; p++) {
    csSelectOne(CS[p]);
    tft.fillScreen(TFT_BLACK);
    tft.dmaWait();
    TJpgDec.setCallback(jpgBlock);
    TJpgDec.setJpgScale(1);
    TJpgDec.setSwapBytes(true);
    TJpgDec.drawFsJpg(0, 0, "/jpg/mode1_8.jpg", LittleFS);
    csSelectOne(-1);
    delay(500);
  }
}
void setup() {
  Serial.begin(115200); delay(300);
  prefs.begin("hg6cust", true);
  cfgSsid = prefs.getString("ssid", ""); cfgPass = prefs.getString("pass", "");
  prefs.end();
  Serial.printf("diag_bl4 ssid='%s'\n", cfgSsid.c_str());
  setBl(4, false); setBl(21, false);
  for (int i = 0; i < 6; i++) { pinMode(CS[i], OUTPUT); digitalWrite(CS[i], LOW); }
  pinMode(PIN_DC, OUTPUT); digitalWrite(PIN_DC, HIGH);
  pinMode(PIN_RST, OUTPUT); digitalWrite(PIN_RST, HIGH);
  hwReset();
  tft.begin(); tft.initDMA(); tft.setRotation(0);
  csReclaim();
  Wire.begin(21, 22); Wire.setClock(100000);
  ledcAttachChannel(4, 5000, 8, 1);
  ledcWriteChannel(1, 200);

  Serial.println("STAGE A: Wire + LEDC 200, text - lit?");
  drawText(); delay(40000);

  Serial.println("STAGE B: + rgb.begin/show pin 12 - lit?");
  rgb.begin(); rgb.setBrightness(200); rgb.clear(); rgb.show();
  drawText(); delay(40000);

  Serial.println("STAGE C: + pinMode buttons - lit?");
  pinMode(34, INPUT); pinMode(35, INPUT); pinMode(39, INPUT); pinMode(36, INPUT);
  drawText(); delay(40000);

  Serial.println("STAGE D: + WiFi STA - lit?");
  if (cfgSsid.length()) {
    WiFi.mode(WIFI_STA); WiFi.setHostname("hg6-clock");
    WiFi.begin(cfgSsid.c_str(), cfgPass.c_str());
    uint32_t s = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - s < 15000) delay(250);
    Serial.printf("WiFi status %d ip %s\n", (int)WiFi.status(), WiFi.localIP().toString().c_str());
  }
  drawText(); delay(40000);

  Serial.println("STAGE E: + drawDigitJpg mode1_8 - lit?");
  if (!LittleFS.begin(false)) Serial.println("LittleFS FAILED");
  drawJpgAll();
  Serial.println("DIAG_BL4 done - holding JPGs");
}
void loop() { delay(30000); }
