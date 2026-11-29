// The nest's two room sensors: LDR light and HC-SR04 distance.
#include <Arduino.h>

#include "real_io.h"
#include "settings.h"  // gateway_pins::ldr, ::trig, ::echo

namespace hardware {

// LDR: 3.3 V -> LDR -> GPIO 35 -> 10k -> GND, so more light = higher reading.
// ponytail: rough lux from a typical LDR curve, R = r10 * (10 lx / lux)^0.7. Enough for the 5/8 lx
// dark limit. Calibrate with a phone light-meter app by tuning ldr_r10_ohm.
constexpr float ldr_fixed_ohm = 10000.0f;  // the 10k resistor to GND
constexpr float ldr_r10_ohm = 150000.0f;   // CALIBRATE: LDR resistance at 10 lx. Ours: 108k at ~16 lx

bool light_read(float& lux, int* raw_out) {
    const int raw = analogRead(gateway_pins::ldr);  // 0-4095 = 0-3.3 V
    if (raw_out) {
        *raw_out = raw;
    }
    if (raw >= 4095) {
        return false;  // 3.3 V: the 10k is missing (or a torch on the LDR). No reading, never dark
    }
    const float ldr_ohm = ldr_fixed_ohm * (4095.0f / raw - 1.0f);  // raw 0 (covered) -> infinite -> 0 lux
    lux = 10.0f * powf(ldr_r10_ohm / ldr_ohm, 1.0f / 0.7f);
    return true;
}

void distance_begin() {
    pinMode(gateway_pins::trig, OUTPUT);
    pinMode(gateway_pins::echo, INPUT);
}

float read_distance_cm(unsigned long* echo_us) {
    digitalWrite(gateway_pins::trig, HIGH);  // a 10 us pulse starts one measurement
    delayMicroseconds(10);
    digitalWrite(gateway_pins::trig, LOW);
    const unsigned long us = pulseIn(gateway_pins::echo, HIGH, 30000);  // 0 = no echo within ~5 m
    if (echo_us) {
        *echo_us = us;
    }
    return us ? us / 58.0f : NAN;  // sound there and back: 58 us per cm
}

}  // namespace hardware
