// HC-SR04 distance sensor, on the gateway.
// VCC -> USB 5V, GND -> GND, TRIG -> GPIO26.
// ECHO -> 1k resistor -> GPIO27 -> 2k resistor -> GND.
// GPIO27 is the junction between the two resistors.
// NEVER connect 5V ECHO straight to an ESP32 GPIO.
// Upload environment: s2c_distance. Monitor: 115200.
// Hold a flat target at 20, 50, 100 cm. Reading should follow the target.
// "No echo" means timeout, not a distance of zero.
// Output: a row every 500 ms: time | echo time in us | distance in cm | verdict.
// distance = echo time / 58 us per cm (speed of sound, there and back).
// Uses the same driver as the nest firmware (src/drivers/real_io.cpp).
// Guide: https://lumpi-build-guide.vercel.app/gateway/distance
#include <Arduino.h>
#include "settings.h"  // all pins live in config/settings.h
#include "monitor.h"
#include "real_io.h"  // hardware::read_distance_cm(), the same code the nest firmware runs

int rows = 0;  // table rows printed; the header repeats every 20

void setup() {
    Serial.begin(115200);
    delay(500);
    hardware::distance_begin();

    monitor::title("STAGE 2c: DISTANCE SENSOR",
                   "the HC-SR04 measures how far away a flat object is.",
                   "a target held at 20, 50, 100 cm reads about 20, 50, 100 cm.");
    monitor::section("WIRING (HC-SR04 -> ESP32)");
    monitor::item("VCC", "USB 5V");
    monitor::item("GND", "GND");
    monitor::item("TRIG", "GPIO%d", gateway_pins::trig);
    monitor::item("ECHO", "1k resistor -> GPIO%d -> 2k resistor -> GND", gateway_pins::echo);
    monitor::item("Never", "ECHO straight to a GPIO (it is 5V)");

    monitor::section("STARTUP CHECK (point it at a wall within 1 m)");
    unsigned long first = 0;
    hardware::read_distance_cm(&first);
    monitor::item("First echo", "%lu us", first);
    if (first == 0) {
        monitor::fail("no echo came back",
                      "check 5V, GND, TRIG, ECHO and both divider resistors; or nothing is in front");
    }
    monitor::section("LIVE (move a flat target nearer and further)");
}

void loop() {
    unsigned long echoTime = 0;
    const float distanceCm = hardware::read_distance_cm(&echoTime);
    if (rows % 20 == 0) {
        Serial.println("\n  time s |  echo us | distance | verdict");
        Serial.println("  -------+----------+----------+--------------------------------------");
    }
    rows++;
    if (isnan(distanceCm)) {
        Serial.printf("  %6.1f |        0 |        - | NO ECHO: nothing in range, or check wires\n",
                      millis() / 1000.0);
    } else {
        Serial.printf("  %6.1f | %8lu | %5.1f cm | target seen\n", millis() / 1000.0, echoTime, distanceCm);
    }
    delay(500);
}
