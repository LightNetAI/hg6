/* hg6_diag_grid — measure the visible window offset.
 * All panels: black fill, then vertical colour strips at driver x:
 *   0-19 RED, 20-39 GREEN, 40-59 BLUE, 60-79 WHITE
 * plus a 2px yellow border frame around the driver area (0,0,80,160).
 * If the frame is shifted/cut, the panel window is offset from driver 0,0.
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
static void drawGrid(int pos) {
  csSelectOne(CS[pos]);
  tft.fillScreen(TFT_BLACK);
  tft.fillRect(0, 0, 20, 160, TFT_RED);
  tft.fillRect(20, 0, 20, 160, TFT_GREEN);
  tft.fillRect(40, 0, 20, 160, TFT_BLUE);
  tft.fillRect(60, 0, 20, 160, TFT_WHITE);
  tft.drawRect(0, 0, 80, 160, TFT_YELLOW);
  tft.drawRect(1, 1, 78, 158, TFT_YELLOW);
  csSelectOne(-1);
  delay(1000);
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
  Serial.println("DIAG_GRID: x strips R/G/B/W + yellow frame, all panels");
  for (int p = 0; p < 6; p++) drawGrid(p);
}
void loop() { delay(30000); for (int p = 0; p < 6; p++) drawGrid(p); }
