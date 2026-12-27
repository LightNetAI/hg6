/* hg6_diag_col — solid colour per panel test.
 * Panel 1..6 = RED, GREEN, BLUE, WHITE, YELLOW, MAGENTA.
 * Holds 30 s, then repeats. If colours show, SPI/CS/DMA are fine.
 */
#include <Arduino.h>
#include <TFT_eSPI.h>

#define PIN_DC 25
#define PIN_RST 26
static const int CS[6] = {13, 15, 5, 14, 27, 33};
static const uint16_t COLOURS[6] = {TFT_RED, TFT_GREEN, TFT_BLUE, TFT_WHITE, TFT_YELLOW, TFT_MAGENTA};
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
void setup() {
  Serial.begin(115200); delay(300);
  setBl(4, false); setBl(21, false); // both LOW = backlight on
  for (int i = 0; i < 6; i++) { pinMode(CS[i], OUTPUT); digitalWrite(CS[i], LOW); }
  pinMode(PIN_DC, OUTPUT); digitalWrite(PIN_DC, HIGH);
  pinMode(PIN_RST, OUTPUT); digitalWrite(PIN_RST, HIGH);
  hwReset();
  tft.begin(); tft.initDMA(); tft.setRotation(0);
  csReclaim();
  Serial.println("DIAG_COL: filling panels RED/GREEN/BLUE/WHITE/YELLOW/MAGENTA");
  for (int p = 0; p < 6; p++) {
    csSelectOne(CS[p]);
    tft.fillScreen(COLOURS[p]);
    csSelectOne(-1);
    delay(3000); // long settle, as in init
  }
  Serial.println("DIAG_COL: colours filled - check glass");
}
void loop() {
  delay(30000);
  // Re-fill in case something disturbed them.
  for (int p = 0; p < 6; p++) {
    csSelectOne(CS[p]);
    tft.fillScreen(COLOURS[p]);
    csSelectOne(-1);
    delay(500);
  }
}
