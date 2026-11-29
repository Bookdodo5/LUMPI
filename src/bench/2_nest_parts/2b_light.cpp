// LDR light sensor, on the gateway.
// 3.3V -> LDR -> GPIO35 -> 10k resistor -> GND. More light = higher reading.
// Upload environment: s2b_light. Monitor: 115200.
// Cover it: lux falls. Shine a light: lux rises.
// Uses hardware::light_read() from src/drivers/real_io.cpp, the same code the nest firmware runs.
// Calibrate: hold a phone light-meter app next to the LDR. Nest lux too high -> lower ldr_r10_ohm in
// real_io.cpp; too low -> raise it.
// Output: a row every 500 ms: time | ADC count 0-4095 | volts at GPIO35 | lux | dark or bright.
#include <Arduino.h>
#include "settings.h"
#include "monitor.h"
#include "real_io.h"

int rows = 0;  // table rows printed; the header repeats every 20

void setup() {
    Serial.begin(115200);
    delay(500);
    char pass[80];
    snprintf(pass, sizeof(pass), "covered: below %.0f lux (DARK). A lit room: a few hundred lux.", room::dark_lux);
    monitor::title("STAGE 2b: LDR LIGHT SENSOR", "the LDR measures how bright the room is.", pass);
    monitor::section("WIRING");
    monitor::item("LDR leg 1", "3.3V");
    monitor::item("LDR leg 2", "GPIO%d, and the 10k resistor", gateway_pins::ldr);
    monitor::item("10k other leg", "GND");
    monitor::item("Dark below", "%.0f lux (room::dark_lux in settings.h)", room::dark_lux);
    monitor::section("LIVE (cover the LDR, then shine a light on it)");
}

void loop() {
    if (rows % 20 == 0) {
        Serial.println("\n  time s | ADC count | volts |      lux | verdict");
        Serial.println("  -------+-----------+-------+----------+--------------------------");
    }
    rows++;
    float lux = 0;
    int raw = 0;
    const bool ok = hardware::light_read(lux, &raw);
    const float volts = raw * 3.3f / 4095.0f;
    if (ok) {
        Serial.printf("  %6.1f | %9d | %5.2f | %8.1f | %s\n", millis() / 1000.0, raw, volts, lux,
                      lux < room::dark_lux ? "DARK" : "bright");
    } else {
        Serial.printf("  %6.1f | %9d | %5.2f |        - | NO READING: 3.3 V: 10k or GND wire missing\n",
                      millis() / 1000.0, raw, volts);
    }
    delay(500);
}
