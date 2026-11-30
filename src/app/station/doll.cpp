// THE LUMPI DOLL FIRMWARE (sensor node). Upload env: doll (doll 1) or doll_2 (doll 2).
// Wiring: config/settings.h (doll_pins). Secrets: config/private.h (never in git).
// Hardware & HTTP plumbing: doll_parts.h. Pure rules: src/common/doll_logic.h.
//
// THE STORY, IN ORDER:
//   1. Book on mat + RFID tag -> M_READY; knob turns pages 1..<book pages> (whole turn) (30 s off -> M_IDLE, clears counts).
//   2. Hold RECORD -> M_RECORDING (streams 8192 B chunks, max 10 s); release -> M_CHECKING -> grade.
//   3. Command table (1-8) drives OLED (with IPA), arm/tongue (<= 3 s), phrase + word clips.
//   4. A 2 s STOP hold calls the teacher at any time (/v1/help); 5 misses in a row also suggest it.
//   5. Short STOP toggles M_QUIET (noise report every 1 s -> nest may answer command 5).
//   6. Dark room (nest light sensor) -> M_DARK (blocks everything, cancels any active recording).
//
// FREERTOS TASKS (E1):
//   capture_task   core 1, prio 3 (highest): late I2S reads lose microphone audio
//   control_task   core 1, prio 2: debounced button ISRs (E2), session, counts, mode machine
//   net_task       core 0, prio 2: blocking HTTP stays on Wi-Fi's core, never stalls capture
//   feedback_task  core 1, prio 1 (lowest): OLED, servos, speaker only act on finished jobs
#include <Arduino.h>

#include <atomic>

#include "mulaw.h"
#include "doll_logic.h"
#include "doll_parts.h"
#include "messages.h"
#include "quiet_study_logic.h"  // the nest's noise limit, shown in quiet mode
#include "session.h"
#include "settings.h"

using namespace lumpi;

// ---- Mode, shared state, and queues ------------------------------------------------------

enum Mode : uint8_t { M_IDLE, M_READY, M_RECORDING, M_CHECKING, M_QUIET, M_DARK };
enum NetKind : uint8_t { NET_START, NET_PRESENCE, NET_BOOK, NET_NOISE, NET_HELP, NET_CLIP };
enum NetEvt : uint8_t { EVT_DARK_ON, EVT_DARK_OFF, EVT_BOOK, EVT_GRADE, EVT_CANCEL, EVT_SHH, EVT_COMING };

struct NetJob { NetKind kind; uint32_t arg; float db; };
struct FbJob { uint32_t command; bool log_csv; char l1[24], l2[24], l3[24], l4[24]; };

constexpr size_t chunk_bytes = 8192;  // one slot = 8192 mu-law samples = 512 ms (Session counts it as 16384 B)
constexpr int pool_blocks = 10;  // 80 kB = 5.1 s of mu-law audio: slack while Wi-Fi stalls
uint8_t* audio_pool = nullptr;
QueueHandle_t free_slots, audio_queue, net_queue, evt_queue, fb_queue, clip_queue;

volatile Mode mode = M_IDLE;
volatile bool capture_active = false, rec_cancel = false, rec_pool_hit = false, help_polling = false;
volatile uint32_t last_held_ms = 0, last_release_ms = 0;
std::atomic<int> quiet_db{-1};  // quiet mode: last noise level sent to the nest (dB), -1 = none yet
// Command jobs queued or being acted. RECORD waits for 0: the mic would record the doll's own voice,
// and a new reading would overwrite latest_reply while the feedback task still reads it.
std::atomic<int> feedback_pending{0};

char cur_uid[21] = "", cur_title[24] = "";  // "" = no tag read yet: no reading can start
volatile int cur_pages = 20;  // the book's last page (from the cloud); 20 until it answers
uint32_t cur_attempt = 0, cur_passage = 1, cur_fsr = 0;
bool book_on = false, want_quiet = false;
doll_logic::AttemptReply latest_reply;
char practise_word[24] = "";  // the word to say again, "" = none; it belongs to page practise_page
uint32_t practise_page = 0;
volatile int teacher_at = -1;  // while calling: 1 at the nest, 0 away, -1 not known yet
doll_parts::ReadingStats latest_stats;

void send_net(NetKind k, uint32_t arg = 0, float db = 0) {
    const NetJob j = {k, arg, db};
    xQueueSend(net_queue, &j, 0);
}

void post_evt(NetEvt e) { xQueueSend(evt_queue, &e, 0); }

void show_screen(const char* l1, const char* l2 = "", const char* l3 = "", const char* l4 = "") {
    FbJob j = {};
    doll_logic::store(j.l1, sizeof(j.l1), l1);
    doll_logic::store(j.l2, sizeof(j.l2), l2);
    doll_logic::store(j.l3, sizeof(j.l3), l3);
    doll_logic::store(j.l4, sizeof(j.l4), l4);
    xQueueSend(fb_queue, &j, 0);
}

void run_cmd(uint32_t cmd, bool log_csv = false) {
    FbJob j = {};
    j.command = cmd;
    j.log_csv = log_csv;
    feedback_pending += 1;
    if (xQueueSend(fb_queue, &j, pdMS_TO_TICKS(100)) != pdTRUE) {
        feedback_pending -= 1;
    }
}

// ---- Command table (commands 1..8, spec 5-6) ---------------------------------------------

struct CmdAction { const char* l1; const char* l2; const char* wav; };

const CmdAction actions[] = {
    {},
    {"Well done!",         "",               "/phrases/well_done.wav"},
    {"Try that word",      "again",          "/phrases/try_word.wav"},
    {"Please move closer", "and read again", "/phrases/move_closer.wav"},
    {"Let us try again",   "",               "/phrases/try_again.wav"},
    {"Shh",                "",               "/phrases/shh.wav"},
    {"Too dark: please",   "turn on light",  "/phrases/too_dark.wav"},
    {"I have told",        "your teacher",   "/phrases/told_teacher.wav"},
    {"Your teacher",       "is coming",      "/phrases/teacher_coming.wav"},
};

void act_command(const FbJob& job) {
    doll_parts::first_servo_pulse_ms = 0;
    if (job.command == retry_word && latest_reply.words_n > 0) {
        for (int i = 0; i < latest_reply.words_n; ++i) {
            const doll_logic::WordLine& w = latest_reply.words[i];
            if (w.page_index != latest_reply.worst_word) {  // one word at a time: the one to practise
                continue;
            }
            oled::word_card(w.word, w.ipa, w.heard);
            doll_parts::run_gesture(retry_word);
            doll_parts::play_wav_file(actions[retry_word].wav);
            if (w.has_clip) {
                send_net(NET_CLIP, w.page_index);
                doll_parts::ClipSlice s = {};
                while (xQueueReceive(clip_queue, &s, pdMS_TO_TICKS(6000)) == pdTRUE && s.bytes > 0) {
                    doll_parts::speaker_write_mono(s.samples, s.bytes / 2);
                    esp_task_wdt_reset();
                }
                if (doll_parts::speaker_ok) {
                    i2s_zero_dma_buffer(I2S_NUM_1);
                }
            }
            doll_parts::wait_ms(1200);
        }
    } else if (job.command >= 1 && job.command <= 8) {
        Serial.printf("[cmd] %lu: %s %s\n", (unsigned long)job.command, actions[job.command].l1, actions[job.command].l2);
        oled::card("LUMPI", actions[job.command].l1, actions[job.command].l2);
        doll_parts::run_gesture(job.command);
        doll_parts::play_wav_file(actions[job.command].wav);
    }
    doll_parts::servos_off();
    if (job.log_csv) {
        const uint32_t pulse_ms = doll_parts::first_servo_pulse_ms
                                      ? doll_parts::first_servo_pulse_ms - latest_stats.release_ms
                                      : millis() - latest_stats.release_ms;
        doll_parts::csv_reading(latest_stats, job.command, pulse_ms);
    }
}

// ---- Task 1: capture_task (Core 1, Priority 3 = highest) ---------------------------------

void capture_task(void*) {
    esp_task_wdt_add(nullptr);
    for (;;) {
        esp_task_wdt_reset();
        if (mode == M_RECORDING) {
            capture_active = true;
            rec_pool_hit = false;
            if (doll_parts::mic_ok) {
                i2s_zero_dma_buffer(I2S_NUM_0);
            }
            const uint32_t attempt = cur_attempt;  // every block carries its reading's number
            size_t total = 0;                       // as 16-bit bytes (2 per sample), like Session and the nest
            int16_t pcm[256];
            while (mode == M_RECORDING && total < Session::max_bytes) {
                int slot = -1;
                if (xQueueReceive(free_slots, &slot, pdMS_TO_TICKS(150)) != pdTRUE) {
                    rec_pool_hit = true;  // Wi-Fi stalled: end cleanly at last whole block
                    break;
                }
                uint8_t* dst = audio_pool + static_cast<size_t>(slot) * chunk_bytes;
                size_t n = 0;  // samples in this slot (= mu-law bytes)
                while (mode == M_RECORDING && n < chunk_bytes && total + n * 2 < Session::max_bytes) {
                    const size_t want = min<size_t>(256, min(chunk_bytes - n, (Session::max_bytes - total) / 2 - n));
                    const size_t got = doll_parts::mic_read_pcm16(pcm, want);
                    for (size_t i = 0; i < got; ++i) {
                        dst[n + i] = mulaw::encode(pcm[i]);  // half the size: the pool holds 5.1 s, not 2.6 s
                    }
                    n += got;
                    esp_task_wdt_reset();
                }
                if (n == 0) {
                    xQueueSend(free_slots, &slot, portMAX_DELAY);
                    break;
                }
                total += n * 2;
                const doll_parts::AudioBlock b = {slot, n, false, attempt};
                xQueueSend(audio_queue, &b, portMAX_DELAY);
            }
            const doll_parts::AudioBlock end = {-1, 0, true, attempt};
            xQueueSend(audio_queue, &end, portMAX_DELAY);
            capture_active = false;
            continue;
        }
        if (mode == M_QUIET) {
            uint32_t peaks[4] = {};
            int i = 0;
            for (; i < 4 && mode == M_QUIET; ++i) {
                peaks[i] = doll_parts::mic_peak_250ms();
                esp_task_wdt_reset();
            }
            if (i == 4 && mode == M_QUIET) {
                const uint32_t p = doll_logic::quietest_of_four(peaks);
                send_net(NET_NOISE, p, doll_logic::peak_to_db(p));
                quiet_db = lroundf(doll_logic::peak_to_db(p));  // the control task redraws the screen
            }
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// ---- Task 2: net_task (Core 0, Priority 2 = beside Wi-Fi) --------------------------------

void drain_audio(uint32_t attempt) {
    const uint32_t t0 = millis();
    while (millis() - t0 < 1500) {
        doll_parts::AudioBlock b = {};
        if (xQueueReceive(audio_queue, &b, pdMS_TO_TICKS(100)) == pdTRUE) {
            if (b.attempt > attempt) {  // the next reading's: leave it
                xQueueSendToFront(audio_queue, &b, portMAX_DELAY);
                return;
            }
            if (b.slot >= 0) {
                xQueueSend(free_slots, &b.slot, portMAX_DELAY);
            }
            if (b.final_block && b.attempt == attempt) {
                return;
            }
        } else if (!capture_active) {
            return;
        }
    }
}

// After every reading all pool slots must be free again. A lost slot made every later recording
// shorter (2026-11-30: 10 pieces, then 3). Hands back blocks still queued; if slots are still
// missing it says so on the monitor and rebuilds the pool.
SemaphoreHandle_t pool_lock;  // reclaim_pool() and "start recording" never run at the same moment

void reclaim_pool() {
    xSemaphoreTake(pool_lock, portMAX_DELAY);
    doll_parts::AudioBlock b = {};
    while (!capture_active && mode != M_RECORDING && xQueueReceive(audio_queue, &b, 0) == pdTRUE) {
        if (b.slot >= 0) {
            xQueueSend(free_slots, &b.slot, 0);
        }
    }
    const int free_now = int(uxQueueMessagesWaiting(free_slots));
    if (free_now != pool_blocks && !capture_active && mode != M_RECORDING) {
        Serial.printf("[audio] %d of %d slots lost: pool rebuilt\n", pool_blocks - free_now, pool_blocks);
        xQueueReset(free_slots);
        for (int i = 0; i < pool_blocks; ++i) {
            xQueueSend(free_slots, &i, 0);
        }
    }
    xSemaphoreGive(pool_lock);
}

void upload_reading(uint32_t& last_presence_ms) {
    // This reading's number, kept: the child may press RECORD again (attempt + 1) while this one
    // is still being sent, and its blocks must not be mixed with this one's.
    const uint32_t attempt = cur_attempt;
    latest_stats = {};
    latest_stats.attempt = attempt;
    latest_reply = {};
    latest_reply.valid = true;
    latest_reply.code = uncertain;

    String ans;
    const String start_q = "&attempt=" + String(attempt) + "&passage=" + String(cur_passage) +
                           "&uid=" + String(cur_uid) + "&fsr=" + String(cur_fsr);
    const int code = doll_parts::tell_nest("POST", route::start, start_q, ans);
    if (code != 200) {
        Serial.printf("[net] start %lu not accepted: %d %s\n", (unsigned long)attempt, code, ans.c_str());
        if (mode == M_RECORDING) {
            mode = M_CHECKING;
        }
        drain_audio(attempt);
        if (code == 409 && ans.indexOf("dark") >= 0) {
            post_evt(EVT_DARK_ON);
            post_evt(EVT_CANCEL);
        } else {
            post_evt(EVT_GRADE);
        }
        return;
    }

    uint32_t bytes = 0;
    bool ok = true, saw_dark = false;
    for (;;) {
        esp_task_wdt_reset();
        if (millis() - last_presence_ms >= 3000) {
            last_presence_ms = millis();
            if (doll_parts::send_presence(book_on, cur_fsr, want_quiet) == 1) {
                saw_dark = rec_cancel = true;
                mode = M_CHECKING;
            }
        }
        doll_parts::AudioBlock b = {};
        if (xQueueReceive(audio_queue, &b, pdMS_TO_TICKS(200)) != pdTRUE) {
            // RECORD let go before the capture task ever started: no end block will come. Without
            // this the doll sat on "Checking..." for good and paired every later recording with
            // the wrong attempt. ponytail: a tiny race remains if the capture task starts this instant.
            if (!capture_active && mode != M_RECORDING) {
                break;
            }
            continue;
        }
        if (b.attempt > attempt) {  // the next reading has begun: leave its blocks for it, end this one
            xQueueSendToFront(audio_queue, &b, portMAX_DELAY);
            break;
        }
        if (b.attempt < attempt) {  // left over from an earlier reading: hand its slot back, ignore it
            if (b.slot >= 0) {
                xQueueSend(free_slots, &b.slot, portMAX_DELAY);
            }
            continue;
        }
        if (b.final_block) {
            break;
        }
        if (rec_cancel || !ok) {
            xQueueSend(free_slots, &b.slot, portMAX_DELAY);
            continue;
        }
        const uint8_t* data = audio_pool + static_cast<size_t>(b.slot) * chunk_bytes;
        const bool acked = doll_parts::send_chunk(attempt, latest_stats.chunks, data, b.bytes,
                                                  latest_stats.chunk_tries);
        xQueueSend(free_slots, &b.slot, portMAX_DELAY);
        if (!acked) {
            Serial.printf("[net] chunk %lu not accepted after %lu tries\n", (unsigned long)latest_stats.chunks,
                          (unsigned long)latest_stats.chunk_tries);
            ok = false;
            mode = M_CHECKING;
        } else {
            latest_stats.chunks += 1;
            bytes += b.bytes * 2;  // the nest counts the 16-bit audio it rebuilds
        }
    }

    const bool too_short = !rec_pool_hit && last_held_ms < doll_tuning::min_record_ms;
    if (saw_dark || rec_cancel || latest_stats.chunks == 0 || too_short || !ok) {
        doll_parts::tell_nest("POST", route::cancel, "&attempt=" + String(attempt), ans, nullptr, 0, 2000);
        if (saw_dark) {
            post_evt(EVT_DARK_ON);
        }
        post_evt(ok ? EVT_CANCEL : EVT_GRADE);
        return;
    }

    const String fin_q = "&attempt=" + String(attempt) + "&chunks=" + String(latest_stats.chunks) +
                         "&bytes=" + String(bytes);
    const int fin = doll_parts::tell_nest("POST", route::finish, fin_q, ans);
    const uint32_t fin_ms = millis();
    latest_stats.finish_ms = fin_ms - last_release_ms;
    if (fin == 200) {
        doll_parts::poll_attempt(attempt, latest_reply);
    } else {
        Serial.printf("[net] finish not accepted: %d %s\n", fin, ans.c_str());
    }
    latest_stats.grade_ms = millis() - fin_ms;
    post_evt(EVT_GRADE);
}

void net_task(void*) {
    esp_task_wdt_add(nullptr);
    uint32_t last_presence_ms = 0, last_help_ms = 0;

    auto do_presence = [&]() {
        last_presence_ms = millis();
        const int d = doll_parts::send_presence(book_on, cur_fsr, want_quiet);
        if (d >= 0) {
            post_evt(d == 1 ? EVT_DARK_ON : EVT_DARK_OFF);
        }
    };

    auto do_help = [&]() {
        last_help_ms = millis();
        String ans;
        const char* fresh = teacher_at < 0 ? "&new=1" : "";  // until the nest has answered this call once
        if (doll_parts::tell_nest("GET", route::help, fresh, ans, nullptr, 0, 2000) == 200) {
            if (ans == "coming") {
                post_evt(EVT_COMING);
            } else if (ans.startsWith("waiting")) {
                teacher_at = ans.endsWith("desk") ? 1 : 0;
            }
        }
    };

    uint32_t book_again_ms = 0;
    int book_tries = 0;
    // The nest answers "pending" while it asks the cloud: ask again 2 s later (5 times at most).
    // No Wi-Fi or no Internet yet: keep asking every 2 s.
    auto do_book = [&]() {
        const String uid = cur_uid;
        if (uid.isEmpty()) {
            book_again_ms = 0;  // nothing to look up until a tag is read
            return;
        }
        String ans;
        const int code = doll_parts::tell_nest("GET", route::book, "&uid=" + uid + "&passage=" + String(cur_passage), ans,
                                               nullptr, 0, 3000);
        const bool again = code < 0 || ans == "offline" || (ans == "pending" && ++book_tries < 5);
        book_again_ms = again ? millis() + 2000 : 0;
        if (code == 200 && ans.startsWith("ok,") && uid == cur_uid) {  // still the same book on the mat
            const String rest = ans.substring(3);  // "<title>,<pages>"
            const int comma = rest.lastIndexOf(',');
            const int pages = comma > 0 ? rest.substring(comma + 1).toInt() : 0;
            doll_logic::store(cur_title, sizeof(cur_title), (pages > 0 ? rest.substring(0, comma) : rest).c_str());
            if (pages > 0) {
                cur_pages = min(pages, int(Session::max_passage));
            }
            post_evt(EVT_BOOK);
        }
    };

    for (;;) {
        esp_task_wdt_reset();
        // No Wi-Fi: jobs still run and fail at once, so a reading gets "try again" instead of hanging.
        doll_parts::wifi_maintain(mode != M_RECORDING && mode != M_CHECKING);
        NetJob job = {};
        if (xQueueReceive(net_queue, &job, pdMS_TO_TICKS(50)) == pdTRUE) {
            String ans;
            if (job.kind == NET_START) {
                upload_reading(last_presence_ms);
                reclaim_pool();
            } else if (job.kind == NET_PRESENCE) {
                do_presence();
            } else if (job.kind == NET_HELP) {
                do_help();
            } else if (job.kind == NET_BOOK) {
                book_tries = 0;
                do_book();
            } else if (job.kind == NET_NOISE) {
                const String q = "&db=" + String(job.db, 1) + "&peak=" + String(job.arg);
                const int code = doll_parts::tell_nest("POST", route::noise, q, ans, nullptr, 0, 2000);
                Serial.printf("[quiet] %.1f dB (peak %lu) -> nest %d %s\n", job.db, (unsigned long)job.arg, code,
                              ans.c_str());
                if (code == 200) {
                    if (ans == "dark") {
                        post_evt(EVT_DARK_ON);
                    } else if (ans == "command,5") {
                        post_evt(EVT_SHH);
                    }
                }
            } else if (job.kind == NET_CLIP) {
                doll_parts::stream_word_clip(cur_attempt, job.arg, clip_queue);
            }
        }
        if (millis() - last_presence_ms >= 3000) {
            do_presence();
        }
        if (help_polling && millis() - last_help_ms >= 3000) {
            do_help();
        }
        if (book_again_ms != 0 && int32_t(millis() - book_again_ms) >= 0) {
            do_book();
        }
    }
}

// ---- Task 3: feedback_task (Core 1, Priority 1 = lowest) ---------------------------------

void feedback_task(void*) {
    esp_task_wdt_add(nullptr);
    for (;;) {
        esp_task_wdt_reset();
        doll_parts::servos_check_timeout();
        FbJob j = {};
        if (xQueueReceive(fb_queue, &j, pdMS_TO_TICKS(50)) == pdTRUE) {
            if (j.command == 0) {
                oled::card(j.l1, j.l2, j.l3, j.l4);
            } else {
                act_command(j);
                feedback_pending -= 1;
            }
        }
    }
}

// ---- Task 4: control_task (Core 1, Priority 2 = mode machine) ----------------------------

void control_task(void*) {
    esp_task_wdt_add(nullptr);
    static doll_logic::MistakeCounts mistakes;  // 4 kB: kept off the task's stack
    doll_logic::PageKnob knob;  // speed control: middle = stay, see doll_logic.h
    doll_parts::Debouncer rec_btn, stop_btn;

    bool proposal = false, stop_held = false, stop_fired = false;
    uint32_t lift_ms = 0, rec_ms = 0, timer_ms = 0, prop_ms = 0, stop_ms = 0, sens_ms = 0, rfid_ms = 0;

    auto idle_mode = [&]() -> Mode { return want_quiet ? M_QUIET : (book_on ? M_READY : M_IDLE); };

    auto draw_mode = [&]() {
        if (help_polling) {
            show_screen("Teacher called",
                        teacher_at < 0 ? "Calling..." : teacher_at ? "Teacher is at desk" : "Teacher is away",
                        "Please wait");
        } else if (mode == M_DARK) {
            show_screen("Too dark:", "please turn on", "the light");
        } else if (proposal) {
            show_screen("Call your teacher?", "Hold STOP (2 s)", "or press RECORD");
        } else if (mode == M_QUIET) {
            // Same scale as the nest: dB = 20 log10(mic peak). The nest warns at peak 8000 = 78 dB.
            static const int max_db = lroundf(doll_logic::peak_to_db(lumpi::NoiseState::default_threshold));
            char now_line[24], max_line[24];
            if (quiet_db < 0) {
                snprintf(now_line, sizeof(now_line), "Noise:  -- dB");
            } else {
                snprintf(now_line, sizeof(now_line), "Noise:  %d dB", quiet_db.load());
            }
            snprintf(max_line, sizeof(max_line), "Max:    %d dB", max_db);
            show_screen("Quiet mode", now_line, max_line, "STOP = leave");
        } else if (mode == M_READY) {
            char page[16];
            snprintf(page, sizeof(page), "Page %d", knob.page);
            if (!cur_uid[0]) {
                show_screen("Book on the mat", "Show its tag", "to the reader");
            } else if (practise_word[0] && practise_page == uint32_t(knob.page)) {
                show_screen("Say this word:", practise_word, "Hold RECORD", page);
            } else {
                show_screen(cur_title[0] ? cur_title : cur_uid, page, "Hold RECORD to read");
            }
        } else if (mode == M_IDLE) {
            show_screen("LUMPI", "Put a book on", "the mat");
        }
    };

    auto stop_rec = [&](bool force_cancel) {
        const uint32_t now = millis();
        last_release_ms = now;
        last_held_ms = now - rec_ms;
        rec_cancel = force_cancel || (last_held_ms < doll_tuning::min_record_ms && !rec_pool_hit);
        mode = rec_cancel ? idle_mode() : M_CHECKING;
        if (rec_cancel) {
            draw_mode();
        } else {
            show_screen("Checking...", "Please wait");
        }
    };

    draw_mode();

    for (;;) {
        esp_task_wdt_reset();
        const uint32_t now = millis();

        // 1. Button interrupts -> debouncers (E2).
        doll_parts::ButtonEdge e = {};
        while (xQueueReceive(doll_parts::button_queue, &e, 0) == pdTRUE) {
            (e.pin == doll_pins::record ? rec_btn : stop_btn).on_edge(e.level, e.at_ms);
        }
        uint8_t lv = HIGH;
        if (rec_btn.ready(now, lv)) {
            if (lv == LOW) {
                if (proposal) {
                    proposal = false;
                    mistakes.reset_reached();  // reading on restarts the 5-miss count
                }
                if (mode == M_READY && feedback_pending == 0 && cur_uid[0]) {  // no tag read = no reading
                    cur_attempt += 1;
                    cur_passage = knob.page;
                    cur_fsr = doll_parts::read_adc(doll_pins::fsr);
                    rec_cancel = rec_pool_hit = false;  // a stale pool flag ended the next recording at once
                    rec_ms = now;
                    timer_ms = 0;
                    xSemaphoreTake(pool_lock, portMAX_DELAY);  // not while the pool is being checked
                    mode = M_RECORDING;
                    xSemaphoreGive(pool_lock);
                    send_net(NET_START);
                }
            } else if (mode == M_RECORDING) {
                stop_rec(false);
            }
        }
        if (stop_btn.ready(now, lv)) {
            if (lv == LOW && mode != M_RECORDING) {
                stop_held = true;
                stop_fired = false;
                stop_ms = now;
            } else if (lv == HIGH && stop_held) {
                stop_held = false;
                if (!stop_fired && now - stop_ms < doll_tuning::stop_hold_ms &&
                    (mode == M_IDLE || mode == M_READY || mode == M_QUIET)) {
                    want_quiet = !want_quiet;
                    quiet_db = -1;  // new quiet session: no reading yet
                    Serial.printf("[stop] short press (%lu ms) -> quiet mode %s\n", (unsigned long)(now - stop_ms),
                                  want_quiet ? "ON" : "OFF");
                    mode = idle_mode();
                    send_net(NET_PRESENCE);
                    draw_mode();
                }
            }
        }
        // Call the teacher, any time except while recording (the doll's reply would be recorded).
        if (stop_held && !stop_fired && mode != M_RECORDING && now - stop_ms >= doll_tuning::stop_hold_ms) {
            stop_fired = true;
            proposal = false;
            mistakes.reset_reached();
            teacher_at = -1;
            help_polling = true;
            send_net(NET_HELP);
            run_cmd(told_teacher);
        }

        // 2. Recording timer (10 s cap) and proposal timeout (30 s).
        if (mode == M_RECORDING) {
            if (now - rec_ms >= doll_tuning::max_record_ms || rec_pool_hit) {
                stop_rec(false);
            } else if (now - timer_ms >= 200) {
                timer_ms = now;
                char line[20];
                snprintf(line, sizeof(line), "%.1f / 10 s", (now - rec_ms) / 1000.0f);
                show_screen("Recording...", line);
            }
        }
        if (proposal && now - prop_ms >= doll_tuning::proposal_timeout_ms) {
            proposal = false;
            draw_mode();
        }

        // 3. Events from net_task.
        NetEvt ev;
        while (xQueueReceive(evt_queue, &ev, 0) == pdTRUE) {
            if (ev == EVT_DARK_ON && mode != M_DARK) {
                if (mode == M_RECORDING) {
                    stop_rec(true);
                }
                mode = M_DARK;
                proposal = false;
                doll_parts::csv_dark(true);
                run_cmd(too_dark);
            } else if (ev == EVT_DARK_OFF && mode == M_DARK) {
                mode = idle_mode();
                doll_parts::csv_dark(false);
                draw_mode();
            } else if (ev == EVT_BOOK && mode == M_READY) {
                draw_mode();
            } else if (ev == EVT_CANCEL && mode != M_DARK) {
                mode = idle_mode();
                draw_mode();
            } else if (ev == EVT_GRADE) {
                if (mode == M_RECORDING) {
                    last_release_ms = now;
                    last_held_ms = now - rec_ms;
                }
                if (latest_reply.code == too_dark) {
                    if (mode != M_DARK) {
                        mode = M_DARK;
                        doll_parts::csv_dark(true);
                    }
                    run_cmd(too_dark);
                    continue;
                }
                mode = idle_mode();
                latest_stats.held_ms = last_held_ms;
                latest_stats.release_ms = last_release_ms;
                for (int i = 0; i < latest_reply.words_n; ++i) {
                    if (!latest_reply.words[i].right) {
                        latest_stats.wrong_words += 1;
                    }
                }
                if (latest_reply.code == accepted) {
                    practise_word[0] = '\0';
                }
                for (int i = 0; latest_reply.code == retry_word && i < latest_reply.words_n; ++i) {
                    if (latest_reply.words[i].page_index == latest_reply.worst_word) {
                        doll_logic::store(practise_word, sizeof(practise_word), latest_reply.words[i].word);
                        practise_page = cur_passage;
                    }
                }
                const bool ask = mistakes.apply(latest_reply, doll_parts::csv_count);
                run_cmd(latest_reply.code, true);
                if (ask && mode != M_DARK) {
                    proposal = true;
                    prop_ms = millis();
                    draw_mode();
                }
            } else if (ev == EVT_SHH && mode == M_QUIET) {
                run_cmd(too_noisy);
            } else if (ev == EVT_COMING) {
                help_polling = false;
                run_cmd(teacher_coming);
            }
        }

        // Dark: repeat the "too dark" warning every dark_repeat_ms until the nest sees light again.
        static uint32_t dark_quiet_since = 0;  // when the last warning finished, 0 = not dark or still speaking
        if (mode != M_DARK || feedback_pending != 0) {
            dark_quiet_since = 0;
        } else if (dark_quiet_since == 0) {
            dark_quiet_since = now;
        } else if (now - dark_quiet_since >= doll_tuning::dark_repeat_ms) {
            run_cmd(too_dark);
        }

        // Feedback just finished: replace its last card (word card, "Well done") with the current mode's
        // screen. Without this it stays up, e.g. when the book was lifted while "Checking...".
        static bool feedback_was_busy = false;
        if (feedback_pending != 0) {
            feedback_was_busy = true;
        } else if (feedback_was_busy) {
            feedback_was_busy = false;
            draw_mode();
        }

        static int shown_teacher = -1;
        if (help_polling && feedback_pending == 0 && teacher_at != shown_teacher) {
            shown_teacher = teacher_at;
            draw_mode();
        }

        // Quiet mode: redraw when a new noise level arrives (once a second), not over a warning.
        static int shown_db = -1;
        if (mode == M_QUIET && !proposal && feedback_pending == 0 && quiet_db != shown_db) {
            shown_db = quiet_db;
            draw_mode();
        }

        // 4. FSR mat (30 s lift-off grace), page knob, and RFID tag.
        if (now - sens_ms >= 50) {
            sens_ms = now;
            cur_fsr = doll_parts::read_adc(doll_pins::fsr);
            if (static_cast<int>(cur_fsr) >= doll_tuning::book_on_fsr) {
                lift_ms = 0;
                if (!book_on) {
                    book_on = true;
                    send_net(NET_PRESENCE);
                    send_net(NET_BOOK);
                    if (mode == M_IDLE) {
                        mode = M_READY;
                        draw_mode();
                    }
                }
            } else if (book_on) {
                if (lift_ms == 0) {
                    lift_ms = now;
                } else if (now - lift_ms >= doll_tuning::lift_grace_ms) {
                    book_on = proposal = false;
                    lift_ms = 0;
                    mistakes.clear();
                    send_net(NET_PRESENCE);
                    if (mode == M_READY) {
                        mode = M_IDLE;
                        draw_mode();
                    }
                }
            }
            if (mode == M_READY &&
                knob.step(doll_parts::read_adc(doll_pins::page_knob), cur_pages, now)) {
                cur_passage = knob.page;
                draw_mode();
            }
        }
        if (mode != M_RECORDING && now - rfid_ms >= 250) {
            rfid_ms = now;
            char seen[21] = {};
            if (doll_parts::read_rfid(seen, sizeof(seen)) && strcmp(seen, cur_uid) != 0) {
                doll_logic::store(cur_uid, sizeof(cur_uid), seen);
                cur_title[0] = '\0';
                practise_word[0] = '\0';
                cur_pages = 20;  // until the cloud says how many pages this book has
                knob.page = 1;  // a new book opens at page 1
                cur_passage = knob.page;
                send_net(NET_BOOK);
                if (mode == M_READY) {
                    draw_mode();
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// ---- Boot and 60 s heartbeat -------------------------------------------------------------

void setup() {
    doll_parts::servos_init();  // first: servos always boot limp
    Serial.begin(115200);
    delay(400);

    audio_pool = static_cast<uint8_t*>(malloc(pool_blocks * chunk_bytes));
    if (!audio_pool) {
        Serial.println("[memory] audio pool failed");
        while (true) {
            delay(1000);
        }
    }

    doll_parts::sensors_init();
    oled::begin(doll_pins::oled_sda, doll_pins::oled_scl);
    doll_parts::audio_init();

    Serial.printf("[boot] doll %d | pool %dx8kB | mic=%d spk=%d phrases=%d rfid=%d oled=%d | key=%u chars\n",
                  LUMPI_NODE_ID, pool_blocks, doll_parts::mic_ok, doll_parts::speaker_ok, doll_parts::phrases_found,
                  doll_parts::rfid_ok, oled::ok, static_cast<unsigned>(strlen(LUMPI_LAN_KEY)));
    doll_parts::csv_boot();
    lumpi_net::begin();

    doll_parts::button_queue = xQueueCreate(16, sizeof(doll_parts::ButtonEdge));
    pool_lock = xSemaphoreCreateMutex();
    free_slots = xQueueCreate(pool_blocks, sizeof(int));
    audio_queue = xQueueCreate(pool_blocks + 2, sizeof(doll_parts::AudioBlock));
    net_queue = xQueueCreate(8, sizeof(NetJob));
    evt_queue = xQueueCreate(8, sizeof(NetEvt));
    fb_queue = xQueueCreate(8, sizeof(FbJob));
    clip_queue = xQueueCreate(4, sizeof(doll_parts::ClipSlice));
    for (int i = 0; i < pool_blocks; ++i) {
        xQueueSend(free_slots, &i, 0);
    }

    esp_task_wdt_init(30, true);
    xTaskCreatePinnedToCore(capture_task, "capture", 4096, nullptr, 3, nullptr, 1);
    // Stacks: net holds a parsed grade reply (about 5 kB) under an HTTP request; feedback plays audio.
    xTaskCreatePinnedToCore(control_task, "control", 8192, nullptr, 2, nullptr, 1);
    xTaskCreatePinnedToCore(net_task, "net", 16384, nullptr, 2, nullptr, 0);
    xTaskCreatePinnedToCore(feedback_task, "feedback", 6144, nullptr, 1, nullptr, 1);
    doll_parts::buttons_init();  // attach CHANGE ISRs last, after queues exist
}

void loop() {
    static uint32_t last_beat_ms = 0;
    if (millis() - last_beat_ms >= 60000) {
        last_beat_ms = millis();
        doll_parts::csv_beat();
    }
    vTaskDelay(pdMS_TO_TICKS(500));
}
