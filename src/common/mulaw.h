#pragma once
// mu-law (G.711): 16-bit audio sample <-> 1 byte, the telephone standard. Loud samples keep
// fewer exact bits, quiet ones keep more, so speech stays clear at half the size.
//
// Why LUMPI uses it (2026-11-30): the doll holds only 10 x 8 KB of audio while Wi-Fi catches up.
// As 16-bit that is 2.6 s, and a slow phone hotspot filled it, cutting readings off. As mu-law
// the same memory holds 5.1 s and Wi-Fi carries half as much. The doll encodes, the nest decodes
// before storing, so the cloud and the AI still get plain 16-bit audio.
#include <cstdint>

namespace mulaw {

inline uint8_t encode(int16_t sample) {
    constexpr int bias = 0x84, clip = 32635;
    int pcm = sample;  // int: -(-32768) does not fit in int16_t
    const int sign = pcm < 0 ? 0x80 : 0;
    if (sign) {
        pcm = -pcm;
    }
    if (pcm > clip) {
        pcm = clip;
    }
    pcm += bias;
    int exponent = 7;
    for (int mask = 0x4000; (pcm & mask) == 0 && exponent > 0; mask >>= 1) {
        --exponent;
    }
    const int mantissa = (pcm >> (exponent + 3)) & 0x0F;
    return uint8_t(~(sign | (exponent << 4) | mantissa));
}

inline int16_t decode(uint8_t code) {
    constexpr int bias = 0x84;
    code = uint8_t(~code);
    const int exponent = (code >> 4) & 0x07;
    const int sample = (((code & 0x0F) << 3) + bias) << exponent;
    return int16_t((code & 0x80) ? bias - sample : sample - bias);
}

}  // namespace mulaw
