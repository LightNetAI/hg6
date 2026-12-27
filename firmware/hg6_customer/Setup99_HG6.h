// --------------------------------------------------------------------
//  Setup99_HG6.h  —  HG6 six-panel clock (ESP32-WROOM, 6x ST7735 80x160)
//  Shared SPI bus: MOSI=23 SCLK=18, DC=25, RST=26. CS handled manually
//  by the sketch (one of six chip-selects pulled low per panel), so
//  TFT_CS is left undefined here and the sketch drives CS pins itself.
//  Conservative SPI clock: the stock firmware's panels are wired with
//  fairly long jumpers, so 27 MHz (the library default) overruns and
//  garbles the digits. 10 MHz is reliable on this hardware.
//
//  Already installed at /root/Arduino/libraries/TFT_eSPI/User_Setups/
//  on the build host (10.60.19.10); this copy is the record of it.
// --------------------------------------------------------------------
#define USER_SETUP_LOADED

#define ST7735_DRIVER              // ST7735 80x160 panels
#define ST7735_REDTAB160x80        // NFP096B-02AF: visible window at RAM col 24
#define TFT_WIDTH   80
#define TFT_HEIGHT  160
#define TFT_MISO  -1               // no MISO
#define TFT_MOSI  23
#define TFT_SCLK  18
#define TFT_DC    25
#define TFT_RST   26
// TFT_CS intentionally undefined: sketch selects one of six CS pins.
#define TFT_BL    -1               // backlight handled by sketch (GPIO4+21)

#define LOAD_GLCD
#define LOAD_FONT2
#define LOAD_FONT4
#define LOAD_FONT6
#define LOAD_FONT7
#define LOAD_FONT8
#define LOAD_GFXFF
#define SMOOTH_FONT

#define SPI_FREQUENCY  10000000    // 10 MHz — reliable on this wiring
#define SPI_READ_FREQUENCY  6000000
#define SPI_TOUCH_FREQUENCY  2500000
