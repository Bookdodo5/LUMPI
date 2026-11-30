// Our own OLED driver (E8): 128 x 64 SSD1306 or SH1106 over raw I2C, no library.
// Used by the nest (teacher screen) and the doll (feedback + IPA).
//
// HOW THE CHIP WORKS (SSD1306 datasheet section 8.7 + 10; SH1106 datasheet section 8 + 9):
//   - The screen memory is 8 "pages" of 8 pixel rows. One data byte = one column of 8 pixels,
//     bit 0 at the top. So a 128 x 64 screen is 8 pages x 128 bytes = 1024 bytes.
//   - Every I2C message starts with a control byte: 0x00 = "commands follow", 0x40 = "data follows".
//   - We keep a 1024-byte copy (buf), draw into it, then send it page by page with show().
//   - SH1106 differences: its memory is 132 columns wide with the glass starting at column 2,
//     and it only supports page addressing. We use page addressing for both chips, so the only
//     differences are the column offset and two power commands. Build flag -DUSE_SH1106 picks it.
//
// FIRMWARE ONLY NEEDS 4 CALLS:
//   oled::begin(sda, scl)             true = screen answered at 0x3C (also sets oled::ok)
//   oled::card(title, l1, l2, l3, l4) bordered card: title bar + up to 4 lines, sent at once
//   oled::word_card(word, ipa, heard) the doll's mistake screen: big word, its IPA, what it heard
//   oled::blank()                     everything off
// Text is UTF-8: printable ASCII plus the British English IPA symbols in ipa_glyphs below.
#pragma once
#include <Arduino.h>
#include <Wire.h>

namespace oled {

constexpr uint8_t address = 0x3C;
constexpr int width = 128, height = 64;
#ifdef OLED_VIEW_WIDTH
constexpr int view_width = OLED_VIEW_WIDTH;  // columns this glass really shows; drawings fit inside it
#else
constexpr int view_width = width;
#endif
#if defined(OLED_COLUMN_OFFSET)
constexpr uint8_t column_offset = OLED_COLUMN_OFFSET;  // set per board in platformio.ini (clones differ)
#elif defined(USE_SH1106)
constexpr uint8_t column_offset = 2;  // SH1106: glass starts at RAM column 2. Left edge cut? try 3
#else
constexpr uint8_t column_offset = 0;
#endif

inline bool ok = false;
inline uint8_t buf[width * height / 8];  // page-major: byte (page * 128 + x), bit (y % 8)

// ---- Fonts ----------------------------------------------------------------------------------
// ASCII 0x20-0x7E, 5 x 7, one byte per column, bit 0 = top row (the classic public-domain 5x7 font).
inline const uint8_t ascii_font[95][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5F, 0x00, 0x00}, {0x00, 0x07, 0x00, 0x07, 0x00},  //   ! "
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, {0x24, 0x2A, 0x7F, 0x2A, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62},  // # $ %
    {0x36, 0x49, 0x55, 0x22, 0x50}, {0x00, 0x05, 0x03, 0x00, 0x00}, {0x00, 0x1C, 0x22, 0x41, 0x00},  // & ' (
    {0x00, 0x41, 0x22, 0x1C, 0x00}, {0x08, 0x2A, 0x1C, 0x2A, 0x08}, {0x08, 0x08, 0x3E, 0x08, 0x08},  // ) * +
    {0x00, 0x50, 0x30, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x60, 0x60, 0x00, 0x00},  // , - .
    {0x20, 0x10, 0x08, 0x04, 0x02}, {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00},  // / 0 1
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31}, {0x18, 0x14, 0x12, 0x7F, 0x10},  // 2 3 4
    {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},  // 5 6 7
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E}, {0x00, 0x36, 0x36, 0x00, 0x00},  // 8 9 :
    {0x00, 0x56, 0x36, 0x00, 0x00}, {0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14},  // ; < =
    {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06}, {0x32, 0x49, 0x79, 0x41, 0x3E},  // > ? @
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22},  // A B C
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 0x09, 0x09, 0x09, 0x01},  // D E F
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00},  // G H I
    {0x20, 0x40, 0x41, 0x3F, 0x01}, {0x7F, 0x08, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40},  // J K L
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E},  // M N O
    {0x7F, 0x09, 0x09, 0x09, 0x06}, {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 0x09, 0x19, 0x29, 0x46},  // P Q R
    {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F},  // S T U
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F}, {0x63, 0x14, 0x08, 0x14, 0x63},  // V W X
    {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}, {0x00, 0x7F, 0x41, 0x41, 0x00},  // Y Z [
    {0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x7F, 0x00}, {0x04, 0x02, 0x01, 0x02, 0x04},  // \ ] ^
    {0x40, 0x40, 0x40, 0x40, 0x40}, {0x00, 0x01, 0x02, 0x04, 0x00}, {0x20, 0x54, 0x54, 0x54, 0x78},  // _ ` a
    {0x7F, 0x48, 0x44, 0x44, 0x38}, {0x38, 0x44, 0x44, 0x44, 0x20}, {0x38, 0x44, 0x44, 0x48, 0x7F},  // b c d
    {0x38, 0x54, 0x54, 0x54, 0x18}, {0x08, 0x7E, 0x09, 0x01, 0x02}, {0x0C, 0x52, 0x52, 0x52, 0x3E},  // e f g
    {0x7F, 0x08, 0x04, 0x04, 0x78}, {0x00, 0x44, 0x7D, 0x40, 0x00}, {0x20, 0x40, 0x44, 0x3D, 0x00},  // h i j
    {0x7F, 0x10, 0x28, 0x44, 0x00}, {0x00, 0x41, 0x7F, 0x40, 0x00}, {0x7C, 0x04, 0x18, 0x04, 0x78},  // k l m
    {0x7C, 0x08, 0x04, 0x04, 0x78}, {0x38, 0x44, 0x44, 0x44, 0x38}, {0x7C, 0x14, 0x14, 0x14, 0x08},  // n o p
    {0x08, 0x14, 0x14, 0x18, 0x7C}, {0x7C, 0x08, 0x04, 0x04, 0x08}, {0x48, 0x54, 0x54, 0x54, 0x20},  // q r s
    {0x04, 0x3F, 0x44, 0x40, 0x20}, {0x3C, 0x40, 0x40, 0x20, 0x7C}, {0x1C, 0x20, 0x40, 0x20, 0x1C},  // t u v
    {0x3C, 0x40, 0x30, 0x40, 0x3C}, {0x44, 0x28, 0x10, 0x28, 0x44}, {0x0C, 0x50, 0x50, 0x50, 0x3C},  // w x y
    {0x44, 0x64, 0x54, 0x4C, 0x44}, {0x00, 0x08, 0x36, 0x41, 0x00}, {0x00, 0x00, 0x7F, 0x00, 0x00},  // z { |
    {0x00, 0x41, 0x36, 0x08, 0x00}, {0x08, 0x04, 0x08, 0x10, 0x08},                                    // } ~
};

// IPA symbols, 6 x 8, one byte per ROW, bit 7 = left column (drawn by us, 2026-11).
struct IpaGlyph { uint16_t code; uint8_t rows[8]; };
inline const IpaGlyph ipa_glyphs[] = {
    {0x00E6, {0x00, 0x00, 0xD8, 0x24, 0x7C, 0xA0, 0x6C, 0x00}},  // æ
    {0x00F0, {0x50, 0x20, 0x50, 0x10, 0x70, 0x90, 0x60, 0x00}},  // ð
    {0x014B, {0x00, 0x00, 0xF0, 0x90, 0x90, 0x90, 0x10, 0x20}},  // ŋ
    {0x0250, {0x00, 0x00, 0xB0, 0x88, 0x78, 0x08, 0x70, 0x00}},  // ɐ
    {0x0251, {0x00, 0x00, 0x78, 0x88, 0x88, 0x98, 0x68, 0x00}},  // ɑ
    {0x0252, {0x00, 0x00, 0xB0, 0xC8, 0x88, 0x88, 0x78, 0x00}},  // ɒ
    {0x0254, {0x00, 0x00, 0x70, 0x88, 0x08, 0x88, 0x70, 0x00}},  // ɔ
    {0x0259, {0x00, 0x00, 0x70, 0x08, 0x78, 0x88, 0x70, 0x00}},  // ə
    {0x025A, {0x00, 0x00, 0x74, 0x08, 0x78, 0x88, 0x70, 0x00}},  // ɚ (ə with a hook, inside 6 columns)
    {0x025B, {0x00, 0x00, 0x70, 0x80, 0x70, 0x80, 0x70, 0x00}},  // ɛ
    {0x025C, {0x00, 0x00, 0x70, 0x08, 0x70, 0x08, 0x70, 0x00}},  // ɜ
    {0x025D, {0x00, 0x00, 0x74, 0x08, 0x70, 0x08, 0x70, 0x00}},  // ɝ (ɜ with a hook, inside 6 columns)
    {0x0261, {0x00, 0x00, 0x78, 0x88, 0x88, 0x78, 0x08, 0x70}},  // ɡ
    {0x026A, {0x00, 0x00, 0x70, 0x20, 0x20, 0x20, 0x70, 0x00}},  // ɪ
    {0x026B, {0x20, 0x20, 0x20, 0x50, 0x20, 0x20, 0x30, 0x00}},  // ɫ
    {0x0279, {0x00, 0x00, 0x10, 0x10, 0x10, 0x50, 0x20, 0x00}},  // ɹ
    {0x027E, {0x00, 0x00, 0x30, 0x48, 0x40, 0x40, 0x40, 0x00}},  // ɾ
    {0x0283, {0x18, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x60}},  // ʃ
    {0x028A, {0x00, 0x00, 0xD8, 0x88, 0x88, 0x88, 0x70, 0x00}},  // ʊ
    {0x028C, {0x00, 0x00, 0x20, 0x50, 0x50, 0x88, 0x88, 0x00}},  // ʌ
    {0x0292, {0x00, 0x00, 0xF8, 0x10, 0x30, 0x08, 0x88, 0x70}},  // ʒ
    {0x0294, {0x70, 0x88, 0x08, 0x30, 0x20, 0x20, 0x20, 0x00}},  // ʔ
    {0x02C8, {0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00}},  // ˈ
    {0x02CC, {0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x20, 0x20}},  // ˌ
    {0x02D0, {0x00, 0x20, 0x20, 0x00, 0x20, 0x20, 0x00, 0x00}},  // ː
    {0x03B8, {0x70, 0x88, 0x88, 0xF8, 0x88, 0x88, 0x70, 0x00}},  // θ
    {0x1D7B, {0x00, 0x00, 0x70, 0x20, 0xF8, 0x20, 0x70, 0x00}},  // ᵻ
};

// ---- Talking to the chip --------------------------------------------------------------------
inline bool send_commands(const uint8_t* cmds, size_t count) {
    Wire.beginTransmission(address);
    Wire.write(0x00);  // control byte: commands follow
    Wire.write(cmds, count);
    return Wire.endTransmission() == 0;
}

// Sends the whole buffer: per page, point the chip at (page, first column), then 128 data bytes.
inline void show() {
    if (!ok) {
        return;
    }
    for (uint8_t page = 0; page < height / 8; ++page) {
        const uint8_t at[] = {uint8_t(0xB0 | page),                   // set page
                              uint8_t(0x00 | (column_offset & 0x0F)),  // column, low 4 bits
                              uint8_t(0x10 | (column_offset >> 4))};   // column, high 4 bits
        send_commands(at, sizeof(at));
        for (int x = 0; x < width; x += 32) {  // 32 at a time: the ESP32 Wire buffer holds 128
            Wire.beginTransmission(address);
            Wire.write(0x40);  // control byte: data follows
            Wire.write(&buf[page * width + x], 32);
            Wire.endTransmission();
        }
    }
}

inline bool begin(int sda, int scl) {
    Wire.begin(sda, scl);
    Wire.setClock(400000);  // 400 kHz "fast mode" (both chips allow it): a full screen takes ~25 ms
    Wire.beginTransmission(address);
    if (Wire.endTransmission() != 0) {
        return ok = false;  // nothing answered at 0x3C
    }
    const uint8_t setup[] = {
        0xAE,        // display off while we set it up
        0xD5, 0x80,  // clock divider: datasheet default
        0xA8, 0x3F,  // 64 rows
        0xD3, 0x00,  // no vertical shift
        0x40,        // start at RAM row 0
#ifdef USE_SH1106
        0xAD, 0x8B,  // SH1106: built-in DC-DC converter on
#else
        0x8D, 0x14,  // SSD1306: charge pump on
        0x20, 0x02,  // SSD1306: page addressing (the SH1106 only has this mode)
#endif
        0xA1,        // mirror columns, 0xC8 mirror rows: right way up with the pins on top
        0xC8,
        0xDA, 0x12,  // row wiring of 128 x 64 modules
        0x81, 0xCF,  // contrast
        0xD9, 0xF1,  // pre-charge period
        0xDB, 0x40,  // VCOMH level
        0xA4,        // show the RAM (not all pixels on)
        0xA6,        // normal, not inverted
    };
    ok = send_commands(setup, sizeof(setup));
    delay(100);  // let the power circuit settle before switching on (SH1106 datasheet power-up order)
    const uint8_t display_on = 0xAF;
    ok = ok && send_commands(&display_on, 1);
    // Wipe all 132 RAM columns once: show() only writes 128 from column_offset, so the SH1106's
    // edge columns would keep power-on noise (a lit, never-changing strip at the side).
    for (uint8_t page = 0; page < height / 8; ++page) {
        const uint8_t at[] = {uint8_t(0xB0 | page), 0x00, 0x10};  // page, column 0
        send_commands(at, sizeof(at));
        for (int x = 0; x < 132; x += 33) {
            Wire.beginTransmission(address);
            Wire.write(0x40);
            for (int i = 0; i < 33; ++i) {
                Wire.write(0);
            }
            Wire.endTransmission();
        }
    }
    memset(buf, 0, sizeof(buf));
    show();
    return ok;
}

// ---- Drawing into the buffer ----------------------------------------------------------------
inline void pixel(int x, int y, bool on) {
    if (x < 0 || x >= width || y < 0 || y >= height) {
        return;
    }
    uint8_t& b = buf[(y / 8) * width + x];
    b = on ? (b | (1 << (y % 8))) : (b & ~(1 << (y % 8)));
}

inline void fill(int x, int y, int w, int h, bool on) {
    for (int i = x; i < x + w; ++i) {
        for (int j = y; j < y + h; ++j) {
            pixel(i, j, on);
        }
    }
}

// Next Unicode code point from UTF-8 (1 to 3 bytes is enough for IPA). 0 = broken byte.
inline uint16_t next_utf8(const char*& p) {
    const uint8_t b0 = uint8_t(*p++);
    if (b0 < 0x80) {
        return b0;
    }
    if ((b0 & 0xE0) == 0xC0 && p[0]) {
        return uint16_t(((b0 & 0x1F) << 6) | (*p++ & 0x3F));
    }
    if ((b0 & 0xF0) == 0xE0 && p[0] && p[1]) {
        const uint8_t b1 = uint8_t(*p++);
        return uint16_t(((b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (*p++ & 0x3F));
    }
    return 0;
}

// Is pixel (col, row) of this character's 6 x 8 cell lit? Unknown characters stay blank.
inline bool glyph_dot(uint16_t code, int col, int row) {
    if (code >= 0x20 && code <= 0x7E) {
        return col < 5 && (ascii_font[code - 0x20][col] >> row) & 1;
    }
    for (const IpaGlyph& g : ipa_glyphs) {
        if (g.code == code) {
            return (g.rows[row] >> (7 - col)) & 1;
        }
    }
    return false;
}

// Text at (x, y); every character is 6 x 8 pixels times scale. Cut off at the right edge.
inline void text(int x, int y, const char* utf8, bool on = true, int scale = 1) {
    for (const char* p = utf8; p && *p && x + 6 * scale <= view_width;) {
        const uint16_t code = next_utf8(p);
        if (code == 0) {
            continue;
        }
        for (int col = 0; col < 6; ++col) {
            for (int row = 0; row < 8; ++row) {
                if (glyph_dot(code, col, row)) {
                    fill(x + col * scale, y + row * scale, scale, scale, on);
                }
            }
        }
        x += 6 * scale;
    }
}

inline int text_width(const char* utf8, int scale = 1) {
    int n = 0;
    for (const char* p = utf8; p && *p;) {
        n += next_utf8(p) != 0;
    }
    return n * 6 * scale;
}

// A 1-pixel border with its 4 corner pixels left out, so the corners look rounded.
inline void border() {
    fill(1, 0, view_width - 2, 1, true);
    fill(1, height - 1, view_width - 2, 1, true);
    fill(0, 1, 1, height - 2, true);
    fill(view_width - 1, 1, 1, height - 2, true);
}

// ---- The screens the firmware uses ----------------------------------------------------------
//  ______________________
// |##### TITLE BAR ######|   title in dark letters on a lit bar, centred
// | line 1               |
// | line 2               |   up to 4 lines of 20 characters
// | line 3               |
// |_line 4_______________|
inline void card(const char* title, const char* l1 = "", const char* l2 = "", const char* l3 = "",
                 const char* l4 = "") {
    memset(buf, 0, sizeof(buf));
    border();
    fill(1, 0, view_width - 2, 1, true);  // title bar, top row without the corner pixels: corners stay round
    fill(0, 1, view_width, 10, true);
    const int tw = text_width(title);
    text(tw < view_width ? (view_width - tw) / 2 : 2, 2, title, false);
    const char* lines[] = {l1, l2, l3, l4};
    for (int i = 0; i < 4; ++i) {
        text(5, 15 + i * 12, lines[i]);
    }
    show();
}

//  ______________________
// |       W O R D        |   the word, big (small if longer than 10 letters)
// |  ------------------  |
// | IPA  /wɜːd/          |   how it should sound
// |_You__/wɔːd/__________|   what the doll heard
inline void word_card(const char* word, const char* ipa, const char* heard) {
    memset(buf, 0, sizeof(buf));
    border();
    const int scale = text_width(word) <= 6 * 10 ? 2 : 1;
    const int ww = text_width(word, scale);
    text(ww < view_width ? (view_width - ww) / 2 : 4, scale == 2 ? 4 : 8, word, true, scale);
    fill(6, 24, view_width - 12, 1, true);  // divider
    text(5, 31, "IPA");
    text(32, 31, ipa);
    text(5, 47, "You");
    text(32, 47, heard);
    show();
}

inline void blank() {
    memset(buf, 0, sizeof(buf));
    show();
}

}  // namespace oled
