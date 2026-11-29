// FULL WIRING CHECK: THE NEST (GATEWAY). Tests every part with ALL of them wired.
//
// Upload environment: s4_nest_check  (s4_nest_check_sh1106 if your OLED is an SH1106).
// Then open the monitor so you can type answers:
//   pio device monitor -b 115200 --echo --eol LF --filter send_on_enter
//
// It runs top to bottom, about 1 minute. Some steps ask you to act (cover the LDR,
// hold your hand in front of the distance sensor, press ACK) or to answer y/n.
// Type s + Enter to skip a step. A summary of every part is printed at the end.
// Then LIVE DATA every 0.5 s: light (lux + DARK/bright at room::dark_lux),
// distance in cm, and ACK presses since the last row.
//
// Wiring (guide: https://lumpi-build-guide.vercel.app/reference/pins):
//   LDR light            3.3 V -> LDR -> GPIO 35 -> 10k -> GND
//   OLED                 SDA 21, SCL 22, VCC 3.3 V
//   HC-SR04 distance     TRIG 26, ECHO -> 1k -> GPIO 27 -> 2k -> GND, VCC 5 V
//   ACK button           GPIO 32 -> button -> GND
// Named here so PlatformIO links them; check_tools.h (src/drivers/) uses them.
#include <WiFi.h>
#include <Wire.h>
#include "check_tools.h"
#include "monitor.h"
#include "real_io.h"  // the nest firmware's own LDR and HC-SR04 code

using namespace check;

// ---------------------------------------------------------------------------
// LDR light sensor (GPIO 35)
// ---------------------------------------------------------------------------
void check_light() {
    Serial.println("\n== LDR light sensor (GPIO 35) ==");
    float bright = 0;
    int raw = 0;
    if (!hardware::light_read(bright, &raw)) {
        fail("LDR reading", "GPIO 35 reads 3.3 V: the 10k resistor from GPIO 35 to GND is missing");
        return;
    }
    Serial.printf("   Light now: %.0f lux (ADC %d)\n", bright, raw);
    if (bright < 10) {
        fail("LDR reading", "under 10 lux: turn on the room light, check the LDR's 3.3 V leg, and run again");
        return;
    }
    if (!ready("Cover the LDR completely with your finger")) {
        skip("LDR reading", String(bright, 0) + " lux, cover test skipped");
        return;
    }
    float covered = bright;
    if (wait_until([&] { return hardware::light_read(covered) && covered < room::dark_lux; }, 10)) {
        pass("LDR reading", String(bright, 0) + " lux open, " + String(covered, 0) + " lux covered");
    } else {
        fail("LDR reading", String("still ") + String(covered, 0) + " lux when covered: is the LDR fully covered?");
    }
}

// ---------------------------------------------------------------------------
// HC-SR04 distance sensor (src/drivers/real_io.cpp)
// ---------------------------------------------------------------------------
float distance_cm() {  // -1 = no echo (nothing closer than about 5 m)
    const float cm = hardware::read_distance_cm();
    return isnan(cm) ? -1 : cm;
}

void check_distance() {
    Serial.println("\n== HC-SR04 distance sensor (TRIG 26, ECHO 27) ==");
    hardware::distance_begin();
    delay(60);
    if (digitalRead(gateway_pins::echo) == HIGH) {
        fail("HC-SR04 echo", "ECHO is HIGH while idle: check the 1k/2k divider (2k must go to GND) and the GND wire");
        return;
    }
    int echoes = 0;
    for (int i = 0; i < 5; ++i) {
        const float d = distance_cm();
        Serial.printf("   try %d: %s\n", i + 1, d < 0 ? "no echo" : (String(d, 1) + " cm").c_str());
        echoes += d > 0;
        delay(60);  // let the last echo die away
    }
    if (echoes == 0) {
        fail("HC-SR04 echo", "no echo in 5 tries: VCC must be 5 V (not 3.3 V), TRIG on 26, ECHO through the divider to 27");
        return;
    }
    pass("HC-SR04 echo", String(echoes) + " of 5 tries got an echo");

    if (!ready("Hold your hand flat about 20 cm in front of the sensor")) {
        skip("HC-SR04 distance", "hand test skipped");
        return;
    }
    float last = -1;
    if (wait_until([&] { last = distance_cm(); delay(60); return last > 10 && last < 35; }, 10)) {
        pass("HC-SR04 distance", String(last, 1) + " cm with a hand at about 20 cm");
    } else {
        fail("HC-SR04 distance", String("last reading ") + (last < 0 ? String("no echo") : String(last, 1) + " cm") +
                                     ", expected 10-35 cm: is the sensor pointing at your hand, eyes uncovered?");
    }
}

// ---------------------------------------------------------------------------
// ACK button (teacher's "I'm coming" button)
// ---------------------------------------------------------------------------
void check_ack() {
    Serial.println("\n== ACK button (GPIO 32) ==");
    pinMode(gateway_pins::ack, INPUT_PULLUP);  // released = HIGH, pressed = LOW
    delay(5);
    if (digitalRead(gateway_pins::ack) == LOW) {
        fail("ACK button", "reads PRESSED while untouched: shorted to GND, or wired across 2 legs that are always joined (use diagonal legs)");
        return;
    }
    Serial.println("   Press the ACK button now (10 s).");
    unsigned long low_since = 0;  // debounce: count it only after 30 ms of LOW
    const bool pressed = wait_until([&] {
        if (digitalRead(gateway_pins::ack) == HIGH) {
            low_since = 0;
            return false;
        }
        if (low_since == 0) low_since = millis();
        return millis() - low_since >= 30;
    }, 10);
    if (pressed) {
        pass("ACK button", "press seen on GPIO 32");
    } else {
        fail("ACK button", "no press seen: check the wire to GPIO 32 and that the other leg goes to GND");
    }
}

void setup() {
    Serial.begin(115200);
    delay(1500);  // time to open the monitor
    monitor::title("STAGE 4: FULL NEST CHECK", "every nest part, with all of them wired at once.",
                   "the SUMMARY at the end has no FAIL lines.");
    monitor::section("WIRING (config/settings.h, gateway_pins)");
    monitor::item("LDR light", "3.3V -> LDR -> GPIO%d -> 10k -> GND", gateway_pins::ldr);
    monitor::item("I2C (OLED)", "SDA GPIO%d, SCL GPIO%d, VCC 3.3V", gateway_pins::sda, gateway_pins::scl);
    monitor::item("HC-SR04 TRIG", "GPIO%d, VCC 5V", gateway_pins::trig);
    monitor::item("HC-SR04 ECHO", "1k -> GPIO%d -> 2k -> GND", gateway_pins::echo);
    monitor::item("ACK button", "GPIO%d -> button -> GND", gateway_pins::ack);
    check_boot_power();
    check_wifi_radio();
    const Device devices[] = {
        {0x3C, "OLED", true},
        {0x76, "BME280 (optional)", false},
    };
    check_i2c_bus(gateway_pins::sda, gateway_pins::scl, devices);
    check_light();
    check_screen("NEST", gateway_pins::sda, gateway_pins::scl);
    check_distance();
    check_ack();
    print_summary("NEST");
    // From here on: live data, one line every 0.5 s. "--" = no reading.
    // Save it to a file with:  pio device monitor -b 115200 --filter log2file
    monitor::section("LIVE DATA (a row every 0.5 s; write down values you need for calibration)");
    Serial.printf("  light: DARK below %.0f lux (room::dark_lux). distance: no echo = nothing in range.\n",
                  room::dark_lux);
    Serial.println("  ACK: presses since the last row. -- = no reading.");
}

// The checks ran once in setup(). loop() keeps gathering sensor data.
void loop() {
    static unsigned long last_line = 0, low_since = 0;
    static int presses = 0;  // ACK presses since the last line
    static bool held = false;

    // ACK is polled every 10 ms so a short press between two lines is not missed.
    if (digitalRead(gateway_pins::ack) == LOW) {
        if (low_since == 0) low_since = millis();
        if (!held && millis() - low_since >= 30) {  // 30 ms debounce
            held = true;
            presses++;
        }
    } else {
        low_since = 0;
        held = false;
    }

    if (millis() - last_line >= 500) {
        static int line_number = 0;
        last_line = millis();
        if (line_number++ % 20 == 0) {  // repeat the column titles every 10 s
            Serial.printf("\n%8s | %-24s | %-13s | %s\n", "time", "light (lux)", "distance (cm)", "ACK");
            Serial.println("--------" "-+-" "------------------------" "-+-" "-------------" "-+-" "---------");
        }
        float lux = 0;
        const bool lit = hardware::light_read(lux);
        const String light = lit ? String(lux, 0) : String("--");
        const char* verdict = !lit ? "      " : lux < room::dark_lux ? "DARK  " : "bright";
        const float cm = distance_cm();
        const String distance = cm < 0 ? String("no echo") : String(cm, 1);
        const String ack = presses ? "PRESSED x" + String(presses) : String("-");
        Serial.printf("%7.1fs | %6s %s %s | %13s | %s\n", last_line / 1000.0f, light.c_str(),
                      bar(int(lux), 1000).c_str(), verdict, distance.c_str(), ack.c_str());
        presses = 0;
    }
    delay(10);
}
