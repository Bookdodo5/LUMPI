#pragma once
// PURE DOLL LOGIC: four rules, plain C++ (no Arduino), laptop-tested by tests/test_doll_logic.cpp.
//   1. parse_attempt()    reads the nest's /v1/attempt reply ("pending" or "result,..." + S/W/P)
//   2. MistakeCounts      tracks consecutive misses per word and sound (5 -> propose teacher)
//   3. PageKnob           turns relative potentiometer steps into page numbers 1..999
//   4. quietest_of_four() / peak_to_db()   one-second room noise summary
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "query.h"

namespace doll_logic {

constexpr int max_reply_words = 40;
constexpr int max_reply_sounds = 48;
constexpr int word_slots = 64;
constexpr int sound_slots = 48;
constexpr int teacher_limit = 5;

// ---- 1. Parse /v1/attempt reply ----------------------------------------------------------

struct WordLine {
    uint32_t page_index = 0;  // page word index (for /v1/word_clip)
    bool right = true;
    char word[24] = {};
    char ipa[32] = {};        // book sounds
    char heard[40] = {};      // what was heard ("-" = missed, "+x" = extra)
    bool has_clip = false;    // "1" = nest holds this word's clip
};

struct SoundLine {
    char sound[12] = {};
    bool right = true;
};

struct AttemptReply {
    bool valid = false, pending = false;
    uint32_t code = 0, worst_word = 0;
    WordLine words[max_reply_words] = {};
    int words_n = 0;
    SoundLine sounds[max_reply_sounds] = {};
    int sounds_n = 0;
};

using query::cut;

inline void store(char* dst, size_t cap, std::string_view src) {
    const size_t n = src.size() < cap - 1 ? src.size() : cap - 1;
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

inline AttemptReply parse_attempt(std::string_view rest) {
    AttemptReply r;

    std::string_view f = query::next_line(rest);
    if (f == "pending") {
        r.valid = r.pending = true;
        return r;
    }
    if (cut(f, ',') != "result" || !query::read_number(cut(f, ','), r.code) ||
        !query::read_number(cut(f, ','), r.worst_word)) {
        return r;
    }
    r.valid = true;

    while (!rest.empty()) {
        f = query::next_line(rest);
        const std::string_view tag = cut(f, ',');
        if (tag == "W" && r.words_n < max_reply_words) {
            WordLine& w = r.words[r.words_n];
            if (query::read_number(cut(f, ','), w.page_index)) {
                w.right = cut(f, ',') == "r";
                store(w.word, sizeof(w.word), cut(f, ','));
                store(w.ipa, sizeof(w.ipa), cut(f, ','));
                store(w.heard, sizeof(w.heard), cut(f, ','));
                w.has_clip = cut(f, ',') == "1";
                r.words_n += 1;
            }
        } else if (tag == "P" && r.sounds_n < max_reply_sounds) {
            SoundLine& p = r.sounds[r.sounds_n];
            store(p.sound, sizeof(p.sound), cut(f, ','));
            p.right = cut(f, ',') == "r";
            if (p.sound[0] != '\0') {
                r.sounds_n += 1;
            }
        }
    }
    return r;
}

// ---- 2. Mistake counts for one reading session -------------------------------------------
// Wrong -> +1, right -> 0, absent -> unchanged. Codes 3, 4, 6 change nothing.
// Repeated misses of the same word or sound inside one recording count once.

struct Slot {
    char key[24] = {};
    uint8_t count = 0;
    uint32_t run = 0;    // marks slots seen in the current recording so repeats count once
    bool wrong = false;
};

using CountLogger = void (*)(const char* key, uint8_t new_count);

// Marks one word or sound as seen in this recording; reuses any 0-count slot for new misses.
inline void mark_seen(Slot* table, int cap, const char* key, bool wrong, uint32_t run) {
    if (key[0] == '\0') {
        return;
    }
    int slot = -1, spare = -1;
    for (int i = 0; i < cap; ++i) {
        if (std::strcmp(table[i].key, key) == 0) {
            slot = i;
            break;
        }
        if (spare < 0 && table[i].count == 0) {
            spare = i;
        }
    }
    if (slot < 0) {
        if (!wrong || spare < 0) {
            return;
        }
        slot = spare;
        store(table[slot].key, sizeof(table[slot].key), key);
        table[slot].count = 0;
    }
    if (table[slot].run != run) {
        table[slot].run = run;
        table[slot].wrong = wrong;
    } else if (wrong) {
        table[slot].wrong = true;  // any wrong occurrence in this recording makes it wrong
    }
}

// Commits every slot seen in this recording: wrong -> +1, right -> 0. Returns true if any hit 5.
inline bool commit_run(Slot* table, int cap, uint32_t run, CountLogger log) {
    bool hit = false;
    for (int i = 0; i < cap; ++i) {
        if (table[i].run != run) {
            continue;
        }
        const uint8_t before = table[i].count;
        table[i].count = table[i].wrong ? static_cast<uint8_t>(before < 255 ? before + 1 : 255) : 0;
        if (log && table[i].count != before) {
            log(table[i].key, table[i].count);
        }
        if (table[i].wrong && table[i].count >= teacher_limit) {
            hit = true;
        }
    }
    return hit;
}

struct MistakeCounts {
    Slot words[word_slots] = {};
    Slot sounds[sound_slots] = {};
    uint32_t run = 0;

    void clear() {
        std::fill(std::begin(words), std::end(words), Slot{});
        std::fill(std::begin(sounds), std::end(sounds), Slot{});
        run = 0;
    }

    // Restarts any count that reached 5 (after a teacher call, or when reading on without calling).
    void reset_reached() {
        auto restart = [](Slot& s) { s.count = s.count >= teacher_limit ? 0 : s.count; };
        std::for_each(std::begin(words), std::end(words), restart);
        std::for_each(std::begin(sounds), std::end(sounds), restart);
    }

    bool apply(const AttemptReply& reply, CountLogger log = nullptr) {
        if (reply.code != 1 && reply.code != 2) {
            return false;
        }
        run += 1;
        for (int i = 0; i < reply.words_n; ++i) {
            mark_seen(words, word_slots, reply.words[i].word, !reply.words[i].right, run);
        }
        for (int i = 0; i < reply.sounds_n; ++i) {
            mark_seen(sounds, sound_slots, reply.sounds[i].sound, !reply.sounds[i].right, run);
        }
        const bool w_hit = commit_run(words, word_slots, run, log);
        const bool s_hit = commit_run(sounds, sound_slots, run, log);
        return w_hit || s_hit;
    }
};

// ---- 3. Page knob as a speed control (like a joystick) ------------------------------------
// Middle of the turn = stay on this page. Turn right = pages go up, left = down. The speed grows
// geometrically with the distance from the middle: min_rate at the edge of the middle zone, max_rate
// at the end of the turn. The exponent is t squared, so the first half stays gentle and the
// speed only really ramps up near the end. Pages build up as a fraction ("due"), so a short noise blip off-centre
// adds almost nothing and is thrown away the moment the knob is back in the middle.

struct PageKnob {
    int page = 1;
    // Calibration (ADC counts 0..4095, rates in pages per second). Wider `dead` = easier "stop".
    int centre = 2048, dead = 614;  // middle 30% of the turn
    float min_rate = 1.0f, max_rate = 60.0f;
    float due = 0;  // pages owed but not yet turned
    uint32_t last_ms = 0;

    bool step(int adc, int pages, uint32_t now_ms) {
        const int old = page;
        pages = std::max(1, pages);
        page = std::min(page, pages);  // the book turned out shorter
        const float dt = std::min(0.2f, (now_ms - last_ms) / 1000.0f);  // a stalled loop never jumps
        last_ms = now_ms;
        const int off = adc - centre;
        if (std::abs(off) <= dead) {
            due = 0;
            return page != old;
        }
        const float t = std::min(1.0f, float(std::abs(off) - dead) / float(2047 - dead));  // 0..1
        due += min_rate * std::pow(max_rate / min_rate, t * t) * dt;  // 1, 1.3, 2.8, 10, 60 pages/s
        const int n = int(due);
        due -= n;
        page = std::min(pages, std::max(1, page + (off > 0 ? n : -n)));
        return page != old;
    }
};

// ---- 4. Quiet-mode noise over one second -------------------------------------------------

inline uint32_t quietest_of_four(const uint32_t peaks[4]) {
    return *std::min_element(peaks, peaks + 4);
}

inline float peak_to_db(uint32_t peak) {
    return 20.0f * std::log10(static_cast<float>(peak > 0 ? peak : 1));
}

}  // namespace doll_logic
