#pragma once
// THE NEST'S PLUMBING. nest.cpp (the story) calls these by plain names.
//
//   1. Flash storage   recordings + word clips: fixed areas of the "rec" partition (no file system);
//                      outbox /out/<n>.txt on LittleFS
//   2. Outbox          dashboard events wait here (they survive Wi-Fi, cloud and power loss)
//   3. Cloud calls     download a word clip into flash
//   4. Doll replies    send a file (a WAV clip) to a doll
//   5. Teacher screen  OLED: src/drivers/oled.h (SSD1306, or SH1106 with -DUSE_SH1106)
//   6. ACK button      interrupt -> wakes the room task
//   7. Wi-Fi watchdog and CSV lines for the tester
#include <Arduino.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <esp_partition.h>
#include <esp_system.h>

#include "lumpi_net.h"
#include "oled.h"
#include "settings.h"
#include "tiny_http.h"

namespace nest_parts {

// ---- 1. Flash storage ----------------------------------------------------------------------
// Recordings and word clips do NOT use the file system. On 2026-11-30 LittleFS refused 8 KB
// recording writes on a nest with 1184 KB free, and crashed inside its own read code on the doll.
// Here each recording and clip owns a fixed area of the "rec" partition (partitions.csv), used
// like a tape: erase a 4 KB sector just before writing into it, write, read it straight back to
// check. Every failure says exactly which step failed, where, and the ESP-IDF error name.

constexpr int clips_per_doll = 3;
constexpr size_t max_clip_bytes = 48000;   // 1.5 s of 16 kHz 16-bit audio: one word is shorter
constexpr uint32_t sector = 4096;          // smallest erasable piece of flash
constexpr uint32_t recording_area = 0x50000;  // 320 KB per doll: Session::max_bytes (320000) fits
constexpr uint32_t clip_area = 0xC000;        // 48 KB per clip slot

inline uint32_t recording_offset(int node) { return uint32_t(node - 1) * recording_area; }
inline uint32_t clip_offset(int node, int slot) {
    return 2 * recording_area + uint32_t((node - 1) * clips_per_doll + slot) * clip_area;
}

inline const esp_partition_t* rec_partition() {
    static const esp_partition_t* part =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, esp_partition_subtype_t(0x40), "rec");
    return part;
}

// One area used like a file: write() appends, then read it back as a Stream (for uploads).
class FlashSlot : public Stream {
public:
    String error;  // "" = fine; else what failed, e.g. "erase at 0x51000: ESP_ERR_FLASH_OP_TIMEOUT"

    FlashSlot(uint32_t offset, uint32_t capacity, uint32_t length = 0)
        : offset_(offset), capacity_(capacity), length_(length) {}

    uint32_t length() const { return length_; }

    size_t write(const uint8_t* data, size_t n) override {
        const esp_partition_t* part = rec_partition();
        if (!part) {
            return fail("no \"rec\" partition: upload this env again (it writes partitions.csv)");
        }
        if (length_ + n > capacity_) {
            return fail("area full at " + String(length_) + " bytes");
        }
        while (erased_to_ < length_ + n) {  // erase each sector just before the first write into it
            const esp_err_t e = esp_partition_erase_range(part, offset_ + erased_to_, sector);
            if (e != ESP_OK) {
                return fail("erase at 0x" + String(offset_ + erased_to_, HEX) + ": " + esp_err_to_name(e));
            }
            erased_to_ += sector;
        }
        esp_err_t e = esp_partition_write(part, offset_ + length_, data, n);
        if (e != ESP_OK) {
            return fail("write at 0x" + String(offset_ + length_, HEX) + ": " + esp_err_to_name(e));
        }
        uint8_t back[256];  // read it straight back: a weak power supply shows up here, not at the AI
        for (size_t done = 0; done < n; done += sizeof(back)) {
            const size_t k = min(sizeof(back), n - done);
            e = esp_partition_read(part, offset_ + length_ + done, back, k);
            if (e != ESP_OK || memcmp(back, data + done, k) != 0) {
                return fail("read-back differs at 0x" + String(offset_ + length_ + done, HEX) +
                            (e != ESP_OK ? String(": ") + esp_err_to_name(e) : String(" (flash or power fault)")));
            }
        }
        length_ += n;
        return n;
    }
    size_t write(uint8_t c) override { return write(&c, 1); }

    int available() override { return int(length_ - read_at_); }
    size_t readBytes(char* buffer, size_t n) override {
        n = min<size_t>(n, length_ - read_at_);
        const esp_partition_t* part = rec_partition();
        if (n == 0 || !part) {
            return 0;
        }
        const esp_err_t e = esp_partition_read(part, offset_ + read_at_, buffer, n);
        if (e != ESP_OK) {
            fail("read at 0x" + String(offset_ + read_at_, HEX) + ": " + esp_err_to_name(e));
            return 0;
        }
        read_at_ += n;
        return n;
    }
    int read() override {
        char c;
        return readBytes(&c, 1) == 1 ? uint8_t(c) : -1;
    }
    int peek() override {
        char c;
        const esp_partition_t* part = rec_partition();
        return (read_at_ < length_ && part && esp_partition_read(part, offset_ + read_at_, &c, 1) == ESP_OK)
                   ? uint8_t(c) : -1;
    }
    void flush() override {}

private:
    uint32_t offset_, capacity_, length_, erased_to_ = 0, read_at_ = 0;
    size_t fail(const String& why) {
        error = why;
        return 0;
    }
};

// Mounts the file system for the outbox. A brand-new board has none yet, so it is made once.
inline bool begin_storage() {
    const bool format_if_missing = true;
    if (!LittleFS.begin(format_if_missing)) {
        return false;
    }
    LittleFS.mkdir("/out");
    // Recordings and clips left by the old firmware: free their blocks for the outbox (once:
    // the folders go too). Listed, not guessed, so no "does not exist" lines on the monitor.
    File root = LittleFS.open("/");
    String old_folders[2];
    int n = 0;
    for (File f = root.openNextFile(); f && n < 2; f = root.openNextFile()) {
        const String name = f.name();
        if (f.isDirectory() && (name == "rec" || name == "clip")) {
            old_folders[n++] = "/" + name;
        }
    }
    root.close();
    for (int k = 0; k < n; ++k) {
        const String& folder = old_folders[k];
        File dir = LittleFS.open(folder);
        for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
            const String path = folder + "/" + f.name();
            f.close();
            LittleFS.remove(path);
        }
        dir.close();
        LittleFS.rmdir(folder);
    }
    return true;
}

inline uint32_t free_kb() {
    return (LittleFS.totalBytes() - LittleFS.usedBytes()) / 1024;
}

// Boot check of the recording flash, under the same rules as a real reading: 64 KB in 8 KB
// pieces into doll 2's area, each read back. "" = fine; else the exact failure. Also the speed.
inline String flash_self_test(uint32_t& kb_per_s) {
    static uint8_t piece[8192];
    for (size_t i = 0; i < sizeof(piece); ++i) {
        piece[i] = uint8_t(i * 7 + 3);  // not all zeros: a stuck bit would hide in zeros
    }
    FlashSlot test(recording_offset(2), recording_area);
    const uint32_t started_ms = millis();
    for (int i = 0; i < 8; ++i) {
        if (test.write(piece, sizeof(piece)) != sizeof(piece)) {
            kb_per_s = 0;
            return test.error;
        }
    }
    const uint32_t took_ms = max<uint32_t>(1, millis() - started_ms);
    kb_per_s = 64 * 1000 / took_ms;
    return "";
}

// ---- 2. Outbox: one file per batch of events, one JSON event per line --------------------

// Flash is 304 blocks of 4 KB; every file takes at least one. 2 recordings (158) + 6 clips (72)
// + folders (~8) + 40 batches = 278, leaving room for the file system's own copies.
// 40 batches = about 6 minutes of a Wi-Fi outage with both dolls on.
constexpr int max_outbox_files = 40;

struct Outbox {
    uint32_t oldest = 1;  // file number of the oldest waiting batch
    uint32_t next = 1;    // file number the next batch gets
    uint32_t count() const { return next - oldest; }
};

inline String outbox_path(uint32_t number) {
    return "/out/" + String(number) + ".txt";
}

// After a restart: find the waiting files again, so nothing is lost.
inline void outbox_find(Outbox& outbox) {
    File folder = LittleFS.open("/out");
    uint32_t lowest = UINT32_MAX, highest = 0;
    for (File file = folder.openNextFile(); file; file = folder.openNextFile()) {
        const uint32_t number = String(file.name()).toInt();
        lowest = min(lowest, number);
        highest = max(highest, number);
    }
    if (highest > 0) {
        outbox.oldest = lowest;
        outbox.next = highest + 1;
    }
}

// false = the flash is full or broken (the caller says so on the monitor).
inline bool outbox_write(Outbox& outbox, const String& lines) {
    if (outbox.count() >= max_outbox_files) {
        Serial.printf("  nest    outbox     full (%d batches): the oldest is dropped\n", max_outbox_files);
        LittleFS.remove(outbox_path(outbox.oldest));
        outbox.oldest += 1;
    }
    File file = LittleFS.open(outbox_path(outbox.next), "w");
    const bool written = file && file.print(lines) == lines.length();
    file.close();
    if (written) {
        outbox.next += 1;
    }
    return written;
}

inline String outbox_read_oldest(const Outbox& outbox) {
    File file = LittleFS.open(outbox_path(outbox.oldest), "r");
    const String lines = file ? file.readString() : String();
    file.close();
    return lines;
}

inline void outbox_remove_oldest(Outbox& outbox) {
    LittleFS.remove(outbox_path(outbox.oldest));
    outbox.oldest += 1;
}

// ---- 3. Cloud calls ------------------------------------------------------------------------

// GETs one word clip from the cloud into its flash area. Returns its length; 0 = not saved.
inline uint32_t download_clip(const String& url, int node, int slot, uint32_t timeout_ms) {
    static WiFiClient plain;
    static lumpi_net::SecureLine secure;
    HTTPClient http;
    if (!lumpi_net::open(http, plain, secure, url, nullptr, timeout_ms)) {
        return 0;
    }
    const int code = http.GET();
    const int size = http.getSize();
    FlashSlot clip(clip_offset(node, slot), clip_area);
    bool saved = false;
    if (code == 200 && size > 44 && size <= int(max_clip_bytes)) {
        saved = http.writeToStream(&clip) == size && clip.length() == uint32_t(size);
    }
    secure.stop();  // we hang up: see lumpi_net::open()
    http.end();
    if (!saved) {
        Serial.printf("  nest    clip       not saved: cloud answered %d, %d bytes (limit %u) %s\n", code, size,
                      unsigned(max_clip_bytes), clip.error.c_str());
    }
    return saved ? clip.length() : 0;
}

// ---- 4. Doll replies -----------------------------------------------------------------------

// Sends one stored clip with its Content-Length (the doll reads the 44-byte WAV header first).
inline bool reply_clip(WiFiClient& client, int node, int slot, uint32_t length) {
    FlashSlot clip(clip_offset(node, slot), clip_area, length);
    if (length == 0) {
        return false;
    }
    tiny_http::reply_head(client, 200, "audio/wav", length);
    char piece[1024];
    while (clip.available() > 0) {
        const size_t got = clip.readBytes(piece, sizeof(piece));
        if (got == 0) {
            Serial.printf("  nest    clip       %s\n", clip.error.c_str());
            return true;  // the head is sent: the doll sees a short clip and stops
        }
        client.write(reinterpret_cast<uint8_t*>(piece), got);
    }
    return true;
}

// ---- 5. Teacher screen: our own driver in src/drivers/oled.h (E8) -----------------------

// ---- 6. ACK button: the interrupt only wakes the room task; the task does the work --------

inline TaskHandle_t ack_task = nullptr;

// static (not inline): an IRAM function must live in this one file, or the linker refuses it.
static void IRAM_ATTR on_ack_press() {
    BaseType_t woke = pdFALSE;
    vTaskNotifyGiveFromISR(ack_task, &woke);
    portYIELD_FROM_ISR(woke);
}

inline void attach_ack_button(TaskHandle_t room_task) {
    ack_task = room_task;
    pinMode(gateway_pins::ack, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(gateway_pins::ack), on_ack_press, FALLING);
}

// ---- 7. Wi-Fi watchdog and CSV lines -------------------------------------------------------

constexpr uint32_t wifi_restart_after_ms = 5 * 60 * 1000;

inline uint32_t wifi_drops = 0;
inline uint32_t wifi_down_since_ms = 0;  // 0 = Wi-Fi is up

// Called every second. Wi-Fi reconnects by itself; down for 5 minutes with no reading
// in flight = restart the board (the outbox is kept in flash).
inline void wifi_watch(bool reading_in_flight) {
    if (lumpi_net::connected()) {
        wifi_down_since_ms = 0;
        return;
    }
    static uint32_t last_try_ms = 0;
    if (wifi_down_since_ms == 0) {
        wifi_down_since_ms = last_try_ms = millis();  // the first join (or Wi-Fi's own retry) gets 10 s alone
        wifi_drops += 1;
        Serial.println("  nest    wifi       not connected: retrying every 10 s");
    } else if (millis() - last_try_ms >= 10000) {
        last_try_ms = millis();
        // WiFi.status(): 1 = network not found, 4 = wrong password/refused, 6 = disconnected
        Serial.printf("  nest    wifi       still down (status %d, %lu s): trying again\n", int(WiFi.status()),
                      (unsigned long)((millis() - wifi_down_since_ms) / 1000));
        WiFi.disconnect();
        WiFi.begin(LUMPI_WIFI_SSID, LUMPI_WIFI_PASSWORD);
    }
    if (millis() - wifi_down_since_ms > wifi_restart_after_ms && !reading_in_flight) {
        Serial.println("  nest    wifi       down for 5 minutes: restarting the nest");
        ESP.restart();
    }
}

inline void csv_boot(uint32_t outbox_pending) {
    Serial.printf("CSV,boot,0,%s,%u,%u\n", lumpi_net::reset_reason(), unsigned(ESP.getFreeHeap()), unsigned(outbox_pending));
}

inline void csv_beat(uint32_t outbox_pending) {
    Serial.printf("CSV,beat,0,%lu,%d,%u,%u,%u,%u\n", millis() / 1000, lumpi_net::connected() ? WiFi.RSSI() : 0,
                  unsigned(wifi_drops), unsigned(ESP.getFreeHeap()), unsigned(ESP.getMinFreeHeap()),
                  unsigned(outbox_pending));
}

} // namespace nest_parts
