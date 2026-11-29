// Doll OLED screen (SSD1306, or SH1106 with the *_sh1106 environment), on the doll.
// VCC -> 3.3V, GND -> GND, SDA -> GPIO32, SCL -> GPIO33.
// Upload environment: s1f_screen (or s1f_screen_sh1106). Monitor: 115200.
// Uses our own driver (src/drivers/oled.h), the same one the doll firmware runs.
// Expect: a card with a lit title bar, a frame with round corners, a seconds count and IPA symbols.
// Shifted 2 pixels or a noisy strip at one edge = wrong chip type: try the other environment.
// If blank, run s1e_i2c_scan. Expect address 0x3C.
#include <Arduino.h>
#include <Wire.h>  // listed here so PlatformIO finds the library oled.h uses
#include "settings.h"
#include "monitor.h"
#include "oled.h"

void setup() {
    Serial.begin(115200);
    delay(500);
    monitor::title("STAGE 1f: SCREEN", "our own OLED driver draws a card on the screen.",
                   "the screen shows LUMPI, a seconds count matching the rows below, and IPA symbols.");
    monitor::section("WIRING (OLED -> ESP32)");
    monitor::item("SDA", "GPIO%d", doll_pins::oled_sda);
    monitor::item("SCL", "GPIO%d", doll_pins::oled_scl);
    monitor::item("Chip", "%s", oled::column_offset ? "SH1106" : "SSD1306");
    const bool found = oled::begin(doll_pins::oled_sda, doll_pins::oled_scl);
    monitor::item("Address 0x3C", "%s", found ? "answered" : "no answer");
    if (!found) {
        monitor::fail("no screen answers at 0x3C", "check VCC, GND, SDA, SCL; then run s1e_i2c_scan");
    }
    monitor::section("LIVE (a row every second)");
}

void loop() {
    const String seconds = "Seconds: " + String(millis() / 1000);
    oled::card("LUMPI", seconds.c_str(), "IPA: \u03b8\u026a\u014b \u0283\u0254\u02d0", "Frame: 4 edges");
    Serial.printf("  %6.1f | screen should show %s\n", millis() / 1000.0, seconds.c_str());
    delay(1000);
}
