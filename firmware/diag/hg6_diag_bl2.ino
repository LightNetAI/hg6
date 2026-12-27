/* hg6_diag_bl2 — LEDC backlight polarity test.
 * Text digits "8" on all panels throughout. Cycles:
 *   A: GPIO4 held LOW (both LOW)          - 15 s
 *   B: LEDC duty 0 on GPIO4               - 15 s
 *   C: LEDC duty 255 on GPIO4             - 15 s
 *   D: LEDC duty 128 on GPIO4             - 15 s
 * Serial prints the stage. Watch whether the glass is lit.
 */
#include <Arduino.h>
#include <TFT_eSPI.h>

#define PIN_DC 25
#define PIN_RST 26
static const int CS[6] = {13, 15, 5, 14, 27, 33};
TFT_eSPI tft;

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
static void drawDigits() {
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
void setup() {
  Serial.begin(115200); delay(300);
  setBl(4, false); setBl(21, false);
  for (int i = 0; i < 6; i++) { pinMode(CS[i], OUTPUT); digitalWrite(CS[i], LOW); }
  pinMode(PIN_DC, OUTPUT); digitalWrite(PIN_DC, HIGH);
  pinMode(PIN_RST, OUTPUT); digitalWrite(PIN_RST, HIGH);
  hwReset();
  tft.begin(); tft.initDMA(); tft.setRotation(0);
  csReclaim();
  Serial.println("STAGE A: GPIO4 LOW (both LOW) - lit?");
  drawDigits(); delay(15000);

  Serial.println("STAGE B: LEDC duty 0 - lit?");
  ledcAttachChannel(4, 5000, 8, 1);
  ledcWriteChannel(1, 0);
  drawDigits(); delay(15000);

  Serial.println("STAGE C: LEDC duty 255 - lit?");
  ledcWriteChannel(1, 255);
  drawDigits(); delay(15000);

  Serial.println("STAGE D: LEDC duty 128 - lit?");
  ledcWriteChannel(1, 128);
  drawDigits(); delay(15000);

  Serial.println("DIAG_BL2 done - back to GPIO4 LOW");
  setBl(4, false);
  drawDigits();
}
void loop() { delay(30000); }
