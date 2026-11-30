// Laptop tests for src/common/doll_logic.h. No ESP32 needed.
// Run from the project folder:
//   g++ -std=c++17 -Wall -Wextra -I src/common tests/test_doll_logic.cpp -o build/test_doll_logic.exe && ./build/test_doll_logic.exe
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "doll_logic.h"
#include "mulaw.h"

using namespace doll_logic;

static int failures = 0;
static int logged_changes = 0;
static std::map<std::string, int> counts;  // the latest count of each word and sound, as logged

static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures += 1;
}

static void count_logger(const char* key, uint8_t count) {
    logged_changes += 1;
    counts[key] = count;
}

int main() {
    // 1. Parse "pending" and full S/W/P reply.
    {
        const AttemptReply p = parse_attempt("pending");
        check(p.valid && p.pending, "parse pending");

        const char* sample =
            "result,2,14\n"
            "S,12,3,67\n"
            "W,12,r,three,θ ɹ i,θ ɹ i,0\n"
            "W,13,w,green,ɡ ɹ i n,ɡ - i n +ə,1\n"
            "W,14,w,trees,t ɹ i z,tʃ ɹ i z,1\n"
            "P,θ,r\n"
            "P,ɹ,w\n"
            "P,t,w\n";
        const AttemptReply r = parse_attempt(sample);
        check(r.valid && !r.pending && r.code == 2 && r.worst_word == 14, "parse result line");
        check(r.words_n == 3 && r.words[0].right && !r.words[1].right && r.words[1].has_clip,
              "parse W lines and clip flags");
        check(std::strcmp(r.words[1].word, "green") == 0 &&
                  std::strcmp(r.words[1].ipa, "ɡ ɹ i n") == 0 &&
                  std::strcmp(r.words[1].heard, "ɡ - i n +ə") == 0,
              "parse W word, IPA and heard sounds");
        check(r.sounds_n == 3 && r.sounds[0].right && !r.sounds[1].right &&
                  std::strcmp(r.sounds[1].sound, "ɹ") == 0,
              "parse P lines");
    }

    counts.clear();
    // 2. Mistake counts: 4 misses then a recording without that word stays 4; 5th miss triggers.
    {
        MistakeCounts m;
        const AttemptReply miss_cat = parse_attempt(
            "result,2,0\nW,0,w,cat,k a t,k a -,1\nP,t,w\n");
        for (int i = 0; i < 4; ++i) {
            check(!m.apply(miss_cat, count_logger), "miss 1..4 does not trigger teacher proposal yet");
        }
        check(counts["cat"] == 4 && counts["t"] == 4, "counts reach 4");

        // Recording without "cat" or "t": both stay at 4.
        const AttemptReply other = parse_attempt(
            "result,1,0\nW,1,r,dog,d ɒ ɡ,d ɒ ɡ,0\nP,d,r\n");
        check(!m.apply(other, count_logger), "unrelated recording does not trigger");
        check(counts["cat"] == 4 && counts["t"] == 4, "absent word and sound stay at 4");

        // Codes 3 and 4 change nothing.
        check(!m.apply(parse_attempt("result,3,0"), count_logger) && !m.apply(parse_attempt("result,4,0"), count_logger),
              "codes 3 and 4 do not trigger");
        check(counts["cat"] == 4 && counts["t"] == 4, "codes 3 and 4 keep counts");

        // 5th miss triggers teacher proposal and logs the two changes.
        logged_changes = 0;
        check(m.apply(miss_cat, count_logger), "5th miss triggers teacher proposal");
        check(counts["cat"] == 5 && counts["t"] == 5 && logged_changes == 2,
              "count reaches 5 and calls logger for CSV");

        // Restarting reached counts clears 5 -> 0.
        m.reset_reached();
        m.apply(miss_cat, count_logger);
        check(counts["cat"] == 1 && counts["t"] == 1, "reset_reached restarts 5 -> 0 (the next miss is 1)");
    }

    counts.clear();
    // 3. Repeated word in one recording counts once; right resets to 0.
    {
        MistakeCounts m;
        const AttemptReply twice = parse_attempt(
            "result,2,0\nW,0,w,the,ð ə,d ə,1\nW,3,w,the,ð ə,d ə,1\nP,ð,w\n");
        m.apply(twice, count_logger);
        check(counts["the"] == 1, "two misses of same word in one recording count once");

        const AttemptReply fixed = parse_attempt(
            "result,1,0\nW,0,r,the,ð ə,ð ə,0\nP,ð,r\n");
        m.apply(fixed, count_logger);
        check(counts["the"] == 0 && counts["ð"] == 0, "right resets count to 0");
    }

    // 4. Table slot reuse: zeroed slots are reused so the table does not clog up.
    {
        MistakeCounts m;
        for (int i = 0; i < 80; ++i) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "result,2,0\nW,0,w,w%d,a,b,0\n", i);
            m.apply(parse_attempt(buf), count_logger);
            std::snprintf(buf, sizeof(buf), "result,1,0\nW,0,r,w%d,a,a,0\n", i);
            m.apply(parse_attempt(buf), count_logger);
        }
        m.apply(parse_attempt("result,2,0\nW,0,w,final,a,b,0\n"), count_logger);
        check(counts["final"] == 1, "zero-count table slots are reused");
    }

    // 5. Knob as speed: middle holds, speed grows with the turn up to 60 pages/s, noise can't flicker.
    {
        PageKnob knob;  // centre 2048, dead 614, 1 .. 60 pages/s, ramps up near the end; the doll calls step every 50 ms
        uint32_t t = 0;
        auto hold = [&](int adc, int pages, uint32_t ms) {
            for (uint32_t end = t + ms; t < end;) {
                t += 50;
                knob.step(adc, pages, t);
            }
        };
        hold(2048, 200, 2000);
        check(knob.page == 1, "middle: stays");
        hold(2700, 200, 400);
        check(knob.page == 1, "just off the middle: no page in 0.4 s (slow)");
        hold(2700, 200, 800);
        check(knob.page == 2, "just off the middle: one page after about 1 s");
        hold(2048, 200, 100);
        for (int i = 0; i < 40; ++i) {
            hold(i % 2 ? 2048 : 2800, 200, 50);
        }
        check(knob.page == 2, "noise flicking in and out of the middle: no page");
        hold(4095, 200, 1000);
        check(knob.page >= 61 && knob.page <= 63, "end of the turn: about 60 pages in 1 s");
        const int before = knob.page;
        hold(3400, 200, 1000);
        check(knob.page - before >= 2 && knob.page - before <= 4, "halfway: still gentle, about 3 pages/s");
        hold(4095, 40, 3000);
        check(knob.page == 40, "stops at the last page");
        check(knob.step(2048, 3, t + 50) && knob.page == 3, "shorter book: page snaps into range");
        hold(0, 40, 3000);
        check(knob.page == 1, "turned left: stops at page 1");
    }

    // 5b. mu-law: the doll halves its audio, the nest rebuilds it. Error stays small for speech.
    {
        bool close = true, silent = mulaw::decode(mulaw::encode(0)) == 0;
        int worst = 0;
        for (int x = -32768; x <= 32767; x += 7) {
            const int err = std::abs(mulaw::decode(mulaw::encode(int16_t(x))) - x);
            const int allowed = std::max(16, std::abs(x) / 16) + (std::abs(x) > 32635 ? 140 : 0);  // + clip at the ends
            close = close && err <= allowed;
            if (std::abs(x) >= 256) {  // speech level; tiny values like 1 -> 0 are inaudible
                worst = std::max(worst, err * 1000 / std::abs(x));
            }
        }
        check(silent, "mu-law: silence stays silence");
        check(close, "mu-law: every sample comes back within 1/16 of its size");
        check(mulaw::decode(mulaw::encode(-32768)) < -32000 && mulaw::decode(mulaw::encode(32767)) > 32000,
              "mu-law: loudest samples keep their sign and size");
        std::printf("      worst relative error at speech levels: %.1f%%\n", worst / 10.0);
    }

    // 6. Quiet-mode noise summary.
    {
        const uint32_t peaks[4] = {12000, 9000, 15000, 11000};
        check(quietest_of_four(peaks) == 9000, "quietest_of_four picks minimum");
        check(std::fabs(peak_to_db(1000) - 60.0f) < 0.01f, "peak_to_db(1000) == 60 dB");
        check(std::fabs(peak_to_db(0) - 0.0f) < 0.01f, "peak_to_db(0) floors at 0 dB");
    }

    std::printf("\n%s: %d failure(s)\n", failures == 0 ? "ALL PASS" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
