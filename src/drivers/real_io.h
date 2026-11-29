#pragma once

namespace hardware {

// LDR light in lux. False when GPIO 35 reads 3.3 V (10k missing). Covered = 0 lux (dark).
// raw_out, when given, gets the 0-4095 ADC count, for the monitor.
bool light_read(float& lux, int* raw_out = nullptr);

// HC-SR04. distance_begin() once in setup(), then read_distance_cm(): cm, or NAN = no echo.
// echo_us, when given, gets the raw echo time (0 = no echo), for the monitor.
void distance_begin();
float read_distance_cm(unsigned long* echo_us = nullptr);

}
