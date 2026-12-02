// Wiring: none. This runs the production rules on the laptop, with simulated time.
// Upload environment: none. From the project folder (create build/ first):
//   g++ -std=c++17 -Wall -Wextra -Werror -I src/common tests/test_recovery.cpp -o build/test_recovery.exe
//   ./build/test_recovery.exe
// Expected: every case says PASS, exit code 0. This does not prove Wi-Fi or hardware recovery.
#include <cstdio>
#include <limits>

#include "quiet_study_logic.h"
#include "session.h"

using namespace lumpi;

static int failures = 0;

static void check(bool ok, const char* name) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) {
        failures += 1;
    }
}

int main() {
    // An ACK can disappear after the nest stores a piece. Resending must not add bytes.
    Session reading;
    check(reading.start(1, 10, 1, 0), "start a reading");
    check(reading.add_chunk(1, 10, 0, 8192, 100) == ChunkResult::stored, "store piece 0");
    for (uint32_t retry = 1; retry <= 5; retry += 1) {
        check(reading.add_chunk(1, 10, 0, 8192, 100 + retry * 1000) == ChunkResult::already_had_it,
              "lost ACK: same piece is acknowledged again");
    }
    check(reading.bytes == 8192 && reading.chunks == 1, "retries never duplicate the recording");
    check(reading.add_chunk(1, 10, 2, 8192, 9000) == ChunkResult::rejected, "reject a missing piece");
    check(!reading.finish(1, 10, 2, 16384, 9000), "incomplete recording cannot reach the AI");
    reading.check_timeouts(10100);
    check(reading.state == State::recording, "exactly 10 seconds since new data: still recording");
    reading.check_timeouts(10101);
    check(reading.state == State::idle, "duplicates and rejected pieces do not postpone timeout");
    check(!reading.owned_by(1, 10), "timed-out attempt is no longer owned");

    // A later reading can start without a reboot; stale traffic cannot change it.
    check(reading.start(1, 11, 2, 11000), "recover with a new attempt");
    check(reading.add_chunk(1, 10, 0, 8192, 11001) == ChunkResult::rejected, "old piece rejected");
    check(!reading.finish(1, 10, 1, 8192, 11002), "old finish rejected");
    check(!reading.got_result(1, 10, accepted, 0), "old grade rejected");
    check(reading.bytes == 0 && reading.chunks == 0 && reading.passage == 2, "new reading stays untouched");
    check(reading.add_chunk(1, 11, 0, 8192, 12000) == ChunkResult::stored, "new piece accepted");
    check(reading.finish(1, 11, 1, 8192, 13000), "new recording finishes");
    reading.check_timeouts(58000);
    check(reading.state == State::assessing, "exactly 45 seconds: still assessing");
    reading.check_timeouts(58001);
    check(reading.state == State::idle, "cloud timeout releases the session");
    check(!reading.got_result(1, 11, accepted, 0), "late cloud answer cannot revive a timed-out reading");

    // millis() wraps after about 49 days. Use unsigned timestamps on both sides.
    const uint32_t before_wrap = std::numeric_limits<uint32_t>::max() - 1000;
    check(reading.start(1, 12, 1, before_wrap), "start just before timer rollover");
    reading.check_timeouts(before_wrap + Session::recording_timeout_ms);
    check(reading.state == State::recording, "recording timeout boundary survives rollover");
    reading.check_timeouts(before_wrap + Session::recording_timeout_ms + 1);
    check(reading.state == State::idle, "recording expires after rollover");
    check(reading.start(1, 13, 1, before_wrap), "restart for cloud rollover case");
    check(reading.add_chunk(1, 13, 0, 2, before_wrap) == ChunkResult::stored, "smallest audio piece");
    check(reading.finish(1, 13, 1, 2, before_wrap), "finish before rollover");
    reading.check_timeouts(before_wrap + Session::assessing_timeout_ms);
    check(reading.state == State::assessing, "cloud timeout boundary survives rollover");
    reading.check_timeouts(before_wrap + Session::assessing_timeout_ms + 1);
    check(reading.state == State::idle, "cloud timeout expires after rollover");

    // Model the RAM state after nest power loss; no old recording should be accepted.
    Session rebooted;
    check(!rebooted.owned_by(1, 13), "fresh nest has no old attempt");
    check(rebooted.add_chunk(1, 13, 1, 8192, 100) == ChunkResult::rejected, "fresh nest refuses orphan audio");
    check(!rebooted.got_result(1, 13, accepted, 0), "fresh nest refuses an orphan grade");
    check(rebooted.start(1, 14, 1, 200), "fresh nest accepts a new reading");

    // Two dolls use the same attempt number; one loses its connection, the other finishes.
    Session dolls[max_dolls];
    check(dolls[0].start(1, 20, 1, 0) && dolls[1].start(2, 20, 1, 0), "both dolls start attempt 20");
    check(dolls[1].add_chunk(2, 20, 0, 8192, 9000) == ChunkResult::stored, "doll 2 sends new data");
    dolls[0].check_timeouts(10001);
    dolls[1].check_timeouts(10001);
    check(dolls[0].state == State::idle && dolls[1].state == State::recording, "only silent doll times out");
    check(dolls[1].finish(2, 20, 1, 8192, 11000), "doll 2 finishes independently");
    check(!dolls[1].got_result(1, 20, accepted, 0), "same attempt number from wrong doll is refused");
    check(dolls[1].got_result(2, 20, accepted, 0), "doll 2 gets its own result");
    check(dolls[0].start(1, 21, 1, 12000), "doll 1 recovers while doll 2 keeps its result");
    check(dolls[1].state == State::result && dolls[1].result_code == accepted, "doll 2 result survives recovery");

    DarkState light;
    check(!light.update(1, 5, 8, 3000, before_wrap), "dark hold starts before rollover");
    check(!light.update(1, 5, 8, 3000, before_wrap + 2999), "short dark pulse does not block");
    check(light.update(1, 5, 8, 3000, before_wrap + 3000), "dark hold completes after rollover");
    check(!light.update(std::numeric_limits<float>::quiet_NaN(), 5, 8, 3000, 4000),
          "invalid sensor reading unblocks the doll");
    check(!light.timing, "invalid sensor reading clears the pending timer");
    check(!light.update(1, 5, 8, 3000, 5000), "reconnected dark sensor starts a fresh hold");
    check(!light.update(1, 5, 8, 3000, 7999), "reconnected sensor waits the full hold");
    check(light.update(1, 5, 8, 3000, 8000), "reconnected sensor can block again");

    NoiseState noise;
    noise.child_present = true;
    check(noise.on_noise(3162, 3162, before_wrap), "noise at threshold warns once");
    check(!noise.on_noise(3162, 3162, before_wrap + 29999), "noise cooldown survives rollover");
    check(noise.on_noise(3162, 3162, before_wrap + 30000), "noise warns at cooldown boundary");
    HelpState help;
    check(help.on_call(before_wrap), "teacher call before rollover");
    uint32_t waited_s = 0;
    check(help.ack(before_wrap + 5000, waited_s) && waited_s == 5, "teacher wait survives rollover");

    std::printf("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
