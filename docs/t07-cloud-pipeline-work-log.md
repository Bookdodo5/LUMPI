# T07 Cloud pipeline work log

Owner: Tapanan (integration)
Task: node -> gateway -> cloud -> dashboard, one source of truth.
Branch: `cloud-supabase-vercel` (not merged, not deployed to Vercel yet).

## Current status (2026-11-19; firmware update 2026-11-22 below)

Cloud side works end to end with stand-ins. Not yet connected to real dolls or the nest.

```
Doll --HTTP, local Wi-Fi--> Nest --HTTPS + LAN key--> Vercel api/index.py --> Supabase (events table)
                             Nest --HTTPS /v1/assess--> Vercel --> Runpod AI (ai/app.py)
Teacher browser --HTTPS + password--> Vercel --> reads Supabase
```

| Part | Where | State |
| --- | --- | --- |
| Database | Supabase project `ooumsmvtdplnoiggxypg` (Singapore), tables `events`, `rejects` | Live, empty. Migration `supabase/migrations/20261119000000_events.sql` applied by hand in the SQL editor |
| Cloud API | `api/index.py` + `vercel.json` (region `sin1`) | Tested on the laptop against real Supabase. Not deployed |
| AI | Runpod endpoint `y1w5ll6hvg8v5d` (`ai/app.py`), cpu3c 8 vCPU, AP-JP-1 then US-CA-2 | Deployed, **max workers 0** (off). Placeholder scoring |
| Dashboard | `dashboard/v7` (unchanged), served by Vercel | Not deployed |
| MQTT / HiveMQ | `.old/2026-11-22-bench/p3_cloud.cpp`, `.old/2026-11-26-tanakit/adapter/cloud_worker.py` | Not used any more. HTTPS covers M5, E4, E5 |

## Decisions

- One event format: the dashboard event (`docs/dashboard-api.md`). One row per `event_id`; a resend is a duplicate, not a new row.
- Oracle dropped: no free Arm capacity, card problems. Plan B: Supabase + Vercel + Runpod.
- MQTT dropped: needs an always-on subscriber we do not have. Course spec only gives MQTT as an example.
- AI runs float32, 8 torch threads (set in the request too; `os.cpu_count()` is 256 on Runpod hosts).
- Runpod model cache (`runpod.Model`) is GPU-only. The CPU worker downloads the model at start.

## Measurements

Cloud API on the laptop -> Supabase: event stored 259 ms mean; `/v1/assess` with mock AI 1346 ms mean (before Singapore region and parallel lookup).

Runpod AI, timed from Thailand, worker in US-CA-2, float32, 8 threads:

| Reading | Model | Total |
| --- | --- | --- |
| 3 s | 454-483 ms | 1830 ms mean |
| 8 s | 1135-1160 ms | 2731 ms mean |
| Cold start | - | 36-45 s |

Estimated whole reading (adds nest upload + Vercel): 2.3-2.8 s for 3 s, 3.2-4.2 s for 8 s. Target 4 s.

## Tests

```bash
python3 -m unittest tests.test_cloud_api tests.test_dashboard_server tests.test_mock_class
set -a; source ~/.lumpi-supabase.env; set +a
python3 tests/pipeline_check.py && python3 tests/pipeline_check.py --cleanup   # real Supabase, 15/15 passed
python3 tests/runpod_latency.py y1w5ll6hvg8v5d   # costs ~$0.05; switch workers on first
```

Secrets live outside git: `~/.lumpi-supabase.env` (Supabase URL + keys), `~/.runpod/config.toml` (Runpod key).

## Switch the AI on and off

```bash
rp endpoint update y1w5ll6hvg8v5d --max-workers 1 --min-workers 1   # warm for class/demo, $0.288/h
rp endpoint update y1w5ll6hvg8v5d --min-workers 0 --max-workers 0   # off, $0
```

## Next

1. **AI (2026-11-26, ready, NOT deployed):** the Runpod worker `ai/app.py` now only **transcribes**
   (owner: "it should only transcribe, no grading"): it answers `{"phones": [...], "timing_ms": {...}}`, the
   notebook's `sound_to_ipa` method (audio normalized like AutoProcessor, vocab.json instead of espeak, float32
   only). **Grading is in the cloud API** (`api/index.py` `grade()`: notebook `norm`/`align`/`score_words` against
   `config/books.json`). Next: deploy (`rp flash deploy ai`, check Runpod stock first, workers back to 0 after),
   run `tests/runpod_latency.py`, then 8c in `docs/testing-steps.md`.
2. Commit this branch, merge, import the repo on vercel.com, set env vars: `SUPABASE_URL`, `SUPABASE_SECRET_KEY`, `LUMPI_LAN_KEY`, `LUMPI_DASHBOARD_PASSWORD`, `LUMPI_AI_URL`, `LUMPI_AI_KEY`.
3. Check Vercel passes `?node&attempt...` through the `/v1/assess` rewrite, and that the browser shows a password box.
4. Nest firmware: one sketch that sends dashboard events + `/v1/assess` over HTTPS, with the flash outbox (E4).
5. Doll firmware: stop recording on silence (shorter uploads, faster grading).
6. ~~Move `adapter/cloud_worker.py` to `.old/`~~ done 2026-11-26 (see "Gateway helper cleanup" below).

## Link firmware built (2026-11-22)

Every test stage now has firmware. Step-by-step tests: `docs/testing-steps.md`.

| Piece | File | State |
| --- | --- | --- |
| Doll -> nest -> cloud, nest side | `src/bench/5_doll_nest/5_nest.cpp` (env `s5_nest`) | Compiles. Not run on hardware |
| Doll side | `src/bench/5_doll_nest/5_doll.cpp` (env `s5_doll`, `s5_doll_2`) | Compiles. Not run on hardware |
| Laptop stand-in doll | `tests/fake_doll.py` | Written. Needs a running nest |
| http + https helper | `src/drivers/lumpi_net.h` | Used by `link_*` and `s6_nest_to_dashboard` |
| Status / help / noise events | `src/common/dashboard_event.h` | Laptop tests pass; server accepts all 7 event types |

Bench limits (marked `ponytail:` in code): one recording at a time on the nest, 3 s each (96 kB buffer);
16-event outbox in memory (no flash yet); noise dB uncalibrated; feedback is printed, not acted out.
All pins now come from `config/settings.h` (+ `doll_tuning::book_on_fsr`, calibrate with env `s1b_pressure`).

## Bench reorganised (2026-11-22)

`src/bench/` is now in stage order (`0_setup/` ... `6_nest_cloud/`, `extras/`); files and environments carry the stage number (`s1a_buttons` ...). See README and `docs/testing-steps.md`.
Retired to `.old/2026-11-22-bench/`: `p2_i2c_scan`, `p2_light`, `p2_distance`, `p3_cloud`, `sensor_5_hcsr501_motion` (and their environments).

## Lessons

- Runpod: a worker that crashes at start restarts and bills. `tests/runpod_latency.py` stops workers if a job stays queued 3 min.
- Check Runpod stock right before deploys and demos (`rp catalog --cpu --serverless --vcpu 8`). Japan CPU stock was zero today.
- Run the worker's start-up locally before each 10-minute rebuild.

### Readable rewrite of the link firmware (2026-11-22)
- Goal: a newcomer understands each file cold. Checked by a fresh agent with no context (scores 7-9/10, findings fixed).
- `src/drivers/tiny_http.h` (new): the hand-written request reader, out of the nest sketch.
- `5_nest.cpp`: glossary + message walk-through at the top; one function per route returning a `Reply`; std::deque event queue.
- `dashboard_event.h`: one `event()` builder; `room/start/status/help/noise` return the JSON text ("" = refused). UIDs must be uppercase hex.
- Bug fixed: the doll gave up on `/v1/attempt` after 5 s while the nest can wait 12 s for the cloud; now 15 s per ask, and no answer = ask again.
- Builds: s5_nest, s5_doll, s5_doll_2, s6_nest_to_dashboard. Laptop: test_dashboard_event passes; all 7 events accepted by dashboard_server.check_event.

### Stage 5 passed on hardware (2026-11-23)
- Doll board (COM10) -> nest board (COM9) over Wi-Fi "Biotin B7", no cloud (LUMPI_ADAPTER_URL ""):
  3.0 s recording, 47 chunks / 96000 bytes uploaded in 3.4 s, grade back 3519 ms after recording (goal 4000). PASS.
- tests/fake_doll.py from the laptop: all checks passed (upload 5.09 s from Windows Python).
- Fixes found on the way: mic channel is I2S_CHANNEL_FMT_ONLY_RIGHT with L/R on GND (this core swaps
  left/right); doll re-sends a stuck chunk after 1.5 s, 5 tries (the hotspot Wi-Fi drops packets).
- Speaker blocked: both MAX98357A boards damaged by re-soldering (LRC pad shorts to GND when pressed). Pre-soldered amps ordered.

### Stage 7 passed on hardware (2026-11-23)
- Doll -> nest -> laptop dashboard (Windows Python, http://10.61.117.202:8080): room, start and status events all
  accepted (0 rejected). Dashboard shows nest online (lux, distance) and doll 1 online with uid, passage, attempt.
- Grade 4 "uncertain" as expected (the laptop dashboard has no AI). Reading total 4704 ms: upload 3919 ms is
  most of it (one TCP connection per chunk); speed-up = one kept-alive connection for all chunks (not done yet).

### Gateway helper cleanup (2026-11-26)
Tanakit's small `src/common/gateway_*` headers folded into the real nest firmware; the dead MQTT route retired.
Old files kept in `.old/2026-11-26-tanakit/` (same relative paths).
- Distance: the HC-SR04 code was copy-pasted in `5_nest.cpp` and `6_nest_to_dashboard.cpp`. Now one
  `hardware::read_distance_cm(unsigned long* echo_us = nullptr)` in `src/drivers/real_io.cpp` (NAN = no echo,
  whole cm = echo us / 58, same as before). Sketches still set `pinMode` for trig/echo in `setup()`.
  `gateway_distance_logic.h` + its test retired.
- Light: BH1750 address and `raw / 1.2` inlined into `real_io.cpp` (its only user). `gateway_sensor_logic.h` + test retired.
- Query parser: `gateway_start_packet.h` shrunk to `find_value` + `read_number` and renamed `src/common/query.h`
  (namespace `query`), used by `tiny_http.h`. Test: `tests/test_query.cpp`. The start-packet parser was MQTT-era only.
- MQTT retired: `gateway_cloud_logic.h`, `adapter/cloud_worker.py`, `adapter/requirements.txt`,
  `tests/test_cloud_worker.py`, `tests/test_t06_cloud_contract.py`, `tests/emit_gateway_cloud_event.cpp`,
  `tests/test_gateway_cloud_logic.cpp` (`adapter/` is gone).
- Checked: clang `-Wall -Wextra -Werror` test_query, test_dashboard_event, test_quiet_study_logic,
  test_round_trip all pass. Python `test_cloud_api test_dashboard_server test_mock_class`: 39 OK (1 skipped).
  `pio run` s2b_light, s2c_distance, s4_nest_check, s5_nest, s5_doll, s6_nest_to_dashboard: all SUCCESS.
  Not yet run on hardware.

## Transcribe-only AI, grading in the cloud API (2026-11-26)

- `ai/app.py`: answers only the sounds heard (CTC merge repeats, drop `<pad>`/`<s>`/`</s>`/`<unk>`), no score.
  Audio is normalized (zero mean, unit variance) like the notebook's AutoProcessor; the old worker skipped this.
  Under 0.1 s of audio: `[]`, no crash. int8 copy and `precision` removed. Checked locally (stubbed `runpod`,
  CPU torch): heard phones identical to the notebook method on a Piper TTS "Three green trees." sample.
- `api/index.py`: looks up the book (`load_book`), asks the AI, grades: unknown book/passage or AI failure
  `4,0`; nothing heard `3,0`; every word >= 60 `1,0`; else `2,<worst word>`. Word score = right pairs / all pairs.
  Each stored word keeps every (expected, heard) pair: `phonemes` items get a `heard` key, and a `pairs` list
  also holds extra sounds (`[null, "b"]`). Passages 1-999 accepted.
- New route `GET /v1/word_audio?uid&passage&word` (LAN key): the clip from `load_clip` (`data/word_audio/<language>/<word>.wav`).
  `load_book` / `load_clip` are the only readers, so books can move to Supabase Storage later.
- `tests/mock_ai.py` answers phones too; `tests/fixtures/books.json` is the test book (uid FFFFFFFF).

## Transcribe-only AI deployed to Runpod (2026-11-26, endpoint y1w5ll6hvg8v5d, v6)

- Deploy: `TMPDIR=~/.cache/lumpi-flash-tmp rp flash deploy ai --python-version 3.12` (450 s). Without TMPDIR it fails: WSL `/tmp` (3.7 GB RAM disk) fills up.
- The first job after the deploy hit an old-code worker (`missing ... 'uid', 'passage', 'attempt'`); a retry on a fresh worker worked.
- Real speech (Piper, US voice): "Three green trees" -> grade `1,0` score 100; "Free green cheese" -> `2,2` score 72 (th->f and tr->ch found). Graded by `api/index.py` on the laptop.
- Timed from Thailand, worker in US-CA-2: cold start 34-42 s; warm 3 s reading 2445 ms total (model 547 ms), 8 s reading 3633 ms (model 1267 ms).
- Switched off after the test: workers 0-0. Balance $9.18 -> $9.17 (billing may lag).
- Not tested: Vercel -> Runpod (API not deployed), British (en-gb) books, a real child's voice.

## Review fixes, British base, richer /v1/assess answer (2026-11-26)

- Review fixes in `api/index.py`: one word limit (80, `book_store.MAX_WORDS` = `dashboard_server.MAX_WORDS`);
  the AI gets what is left of 11 s from the request's arrival; Storage/database calls on that path time out after 3 s;
  books cached 60 s; a database failure after grading still answers the grade; non-ASCII keys give 401, not 500;
  `/v1/word_audio` also takes the dashboard password and writes no reject row; a malformed stored book gives 502.
  `tools/add_book.py` refuses a word with no sounds.
- **British English is the base** (owner): `en-gb` everywhere; voice `en_GB-jenny_dioco-medium`. `norm()` now lives
  in `laptop/book_store.py`, shared by the grader and `add_book.py`: r-coloured/fused model tokens become British
  vowels (`ɑːɹ` -> `ɑ`, `ɚ` -> `ə`, `ɪɹ` -> `ɪ ə`), Mandarin spellings/tone numbers the model sometimes writes are mapped,
  length marks are dropped (British vowel pairs already differ in letter). Test book `00000000FFFF` re-uploaded as en-gb.
- Measured (22 words, Piper clip -> the model -> grade): correct British clips pass about 14/22 (jenny_dioco, alba);
  other British voices 2-14. The stored test-book clips: 5/7. The model is weak on single British words, so expect
  some correct readings to be graded "retry"; check with a real child's reading before tuning further.
- `/v1/assess` answer: line 1 stays `code,word`; for code 2 one more line per wrong word:
  `<index>,<word>,<book sounds>,/v1/word_audio?uid=..&passage=..&word=<index>`. Firmware is out of scope for now (owner).

## Vercel project connected (2026-11-26)

- Vercel project `lumpi` linked to GitHub `Bookdodo5/LUMPI`, production branch `main`. No deployment yet.
- The owner commits and merges. `main` has no `.vercelignore` yet: a push to `main` without it would publish the whole repo.
- Settings to import in Vercel (Project > Settings > Environment Variables): `C:\Users\PC\lumpi-vercel.env` (secrets, outside the repo).
- Open: `LUMPI_LAN_KEY` is only 7 characters; replace it with a long random key. British grading: correct test clips pass about 14 of 22 words.

## MVP trim: laptop server retired, cloud = two files (2026-11-26)

- Owner: minimum viable product; every line LUMPI logic, checks only where needed. Old state copied first to
  `.old/2026-11-26-pre-mvp/`; retired files moved to its `retired/` (nothing deleted).
- Cloud code now: `api/lumpi.py` (the logic, story order; Vercel entry, class `handler`) and `api/_plumbing.py`
  (web server, passwords, Supabase, AI call, checks). Read `docs/cloud-code-guide.md`. `vercel.json` points to
  `api/lumpi.py`. `laptop/` is gone; retired with it: laptop dashboard server, mock class, replay, fake doll,
  mock AI, pipeline check, Runpod latency script, old tests, `tools/capture_dashboard.js`, `dashboard/v1`-`v6`
  (and `/debug`), `tests/prompt-test/`.
- Cut: rejects table logging, `/api/dashboard/events|errors`, gzip, book cache, `LUMPI_BOOKS`, `LUMPI_TZ`,
  `X-LUMPI-Token` (the nest also sends `Authorization: Bearer`), score `pairs` (now `extra` = sounds heard but not in
  the book; `phonemes[].heard` keeps wrong sounds), per-field event checks and their hint texts.
- Behaviour changed: `/api/telemetry` now refuses only events missing the six fields or with wrong types (no node/type
  pairing, clock, activity, data-field or word-list item checks: such events are now stored); `/v1/assess`: every outside
  call shares the nest's 11 s budget, the AI gets it minus 2 s kept for storing; UID must be 8-20 hex (`400`, was `4,0`);
  page `01` accepted; bad `minutes`/`day` give `404`; `/v1/page` with a malformed stored book gives `404` (was `502`);
  nodes view drops unused fields (`counts`, `noise_db`, ...); `tools/add_book.py` no longer checks title length, the
  3000-character page limit or a stored book's language (only `en-gb` exists).
- Proven: old vs new on the same mock class (2422 valid messages, duplicates, and bad inputs both refuse): identical
  accept/reject, stored rows, nodes/history/scores views (fields v7 reads) at 5 times; grading identical on 4000
  random cases; assess/page/word_audio identical apart from the changes above. v7 rendered headless against the new
  API with no console errors. Live Supabase (test rows, cleaned up): telemetry, duplicate, views, page, clip, assess
  store all worked. Tests: `python3 -m unittest tests.test_cloud tests.test_add_book`.
- Not verified: a real Vercel deploy (that `api/_plumbing.py` is bundled, found on the path and not served).

## 2026-11-26: two full books (OCR)

- `tools/ocr_to_book.py` writes `data/books/book<N>.{full,upload}.json` (git-ignored, copyrighted text). UIDs 00000001 (Minecraft: The Island, 268 pages) and 00000002 (Satan, Cantor, and Infinity, 259 pages) are placeholders.
- Page limits raised: 500 words (now in `tools/add_book.py` `split_words()`; the cloud no longer limits words). Recording is still 8 s (`MAX_RECORDING_BYTES`, firmware `Session::max_bytes`), not enough for a full page.
- Upload job: `systemctl --user status lumpi-upload3`, log `data/books/upload.log`. Safe to rerun.
- Not deployed by this step.
- 2026-11-26 after review: gzip database replies; a refused event answers 400 (not 503); silent-node query skips score rows; `.old/` git-ignored. 9 tests OK.

## Firmware + Discord review (2026-11-28)

Full result: `docs/firmware-review.md`. Doll firmware does not link (`doll_parts.h` 3 `inline IRAM_ATTR`);
cloud does not yet send what the firmware expects (10 s, partial page, S/W/P lines), so no word
corrections or teacher call end to end. Nest builds; events and Discord path fit the cloud (laptop test).
Nothing run on hardware.

Decided 2026-11-28: E8 = nest BH1750 driver (doll keeps the MFRC522 library); dark limit 10/15 lx
(prompts updated); retired laptop comments removed.
Cleanup: dead code, 3 extra sketches and old files moved to `.old/2026-11-28-cleanup/`; `grade()` no longer
takes a language.

Same day, later: cloud grades any part of the page and replies with S/W/P lines (`reply_lines()`),
limits 10 s / 14 s, new `/v1/book` title route; doll link error, stacks, Wi-Fi hang and feedback race fixed;
phrases in `data_doll/`; nest points at the cloud with its root CA. All tests and builds pass. Hardware next.
Live test (real AI, 1 worker on for ~2 min, then 0-0): book 00000001 page 3, a 3.1 s fragment from the middle
-> graded from page word 19, 2 wrong words with clips, 29 reply lines. `/v1/book` -> "Minecraft: The Islan".
Still to do by the owner: new long LUMPI_LAN_KEY on Vercel and in every config/private.h.

## Live on Vercel, full path tested (2026-11-27)

- https://lumpi.vercel.app, production, commit 3d879dc (same content as `main`).
- Keys required on every API route; private files answer 404; `/v1/page`, `/v1/word_audio`, dashboard views OK.
- One Runpod worker warm (ready after 38 s), then switched off (0-0). `/v1/assess` through Vercel -> Runpod -> Supabase:
  1.8 s audio -> `1,0` in 3076 ms and 2451 ms; last word left out -> `2,2` + word line in 4572 ms.
  Recordings = the test book's own computer-voice word clips, not a real reader. "three" is heard as "f ɹ iː" (word scores 67, passes).
- Left in the database: 3 test `score` rows, node 3, book 00000000FFFF.
- Open: `LUMPI_LAN_KEY` in Vercel is still 7 characters.

## Full live retest (2026-11-27)

- All PASS: access control, telemetry (stored/duplicate/refused), page + audio, `/v1/assess` (cold -> `4,0` in 9.3 s;
  warm 1.6-3.9 s; 8 s recording 3.6 s; silence `3,0`; unknown book `4,0`; two at once), 3 dashboard pages in a browser.
- AI switched off after (0-0). More node 3 test rows left in `events`; storage holds only test book 00000000FFFF.

## Dashboard trimmed and reformatted (2026-11-27)

- Same pages, cards, charts, popups and clicks; old copy in `.old/2026-11-27-dashboard-pre-trim/` (v7 + api).
- JavaScript: one polling loop `repeat()`, `watchNodes()` and `watchScores()` in `shared.js` replace six copies;
  `el()` / `svgPart()` build elements; one `groupBy()` behind sessions, classes, words and sounds; one band table.
- HTML/CSS: every inline style moved into `style.css` classes; the logo is drawn once (`LOGO` in `shared.js`);
  dead CSS (unused colours, `.tm b`, the never-working `a.btn:hover`) removed. Lines kept under 110 characters.
- API: `nodes` sends `needs_help` (was `help_age_s`, the page repeated the 5-minute rule); `scores` no longer
  sends `today`; history only answers `minutes=60|180`; `norm()` is English-only (only en-gb books exist).
- Visible on purpose: "Laptop server not reachable" -> "Cloud not reachable", "Laptop connected · waiting for
  the nest" -> "Cloud connected · waiting for the nest"; the overview header says "Connecting…" until the first
  answer (like the doll page). Light zone at exactly 80 lx / 120 lx now matches the marker's side.
- Proof: 145 states (8 data sets, all pages, Today/Past, 5 widths, dark scheme, cloud down, 401, hover, help OK)
  rendered old and new with a frozen clock; pixels identical except the wording above (harness in
  `~/.cache/lumpi-dash/`, not in the repo). `python3 -m unittest tests.test_cloud tests.test_add_book`: OK.
- 2026-11-27 after dashboard review: missing lux/distance shows no reading (was NaN); help popup only for dolls 1 and 2 again. When deploying, reload open dashboard tabs (help field changed).
- 2026-11-27 dashboard: light card shows no made-up reading before data; help popup keeps focus and now also on the session page; doll page never draws past scores as today (not browser-tested).
- 2026-11-27 dashboard: Doll 2 drawn blue (was the alert red); light scatter to 2000 lx; gauge screen-reader text follows the reading; help OK saved in the browser; removed the fixed 'Cloud: no status yet'. Browser checks pass. Guide: docs/dashboard-guide.md.
- 2026-11-28 live Discord test (M6): help event `webhook-test/1795873651` (doll 1) sent to https://lumpi.vercel.app/api/telemetry with the LAN key: 200 "added"; the same event again: 200 "duplicate". Discord showed "Doll 1 needs help (20:47) https://lumpi.vercel.app/" once (confirmed by screenshot). The Vercel LAN key matches the nest's private.h. Left: re-add LUMPI_DISCORD_WEBHOOK as "sensitive" (now "encrypted").

## Nest on hardware; BH1750 replaced by an LDR; E8 = own OLED driver (2026-11-29)

- Nest firmware uploaded and booted: CA set, free flash 1184 KB, flash write 168 KB/s (2 dolls need 64), largest RAM block
  110580, Wi-Fi up, room events 200 into Supabase (rows checked), dark test passed (2 lx -> DARK, 16 lx -> light again).
  `ssl_client ... (-76)` after each send is the server closing the connection after its 200: harmless.
- Dolls' `LUMPI_GATEWAY_URL` set to the nest's address `http://10.61.117.68` (hotspot "Biotin B7"); doll + doll_2 build.
- BH1750 failed (SCL leaking to ground, see `docs/firmware-review.md` 4b). Owner's decision: LDR on GPIO 35 for light,
  E8 moved first to the HC-SR04, then (same day, owner) to our own OLED driver `src/drivers/oled.h` (nest + doll,
  SSD1306/SH1106, IPA glyphs, card screens). LDR and HC-SR04 kept as minimal plain code. `ssl_client (-76)` log fixed
  (TLS closed before `http.end()`). Nest re-uploaded as `nest_sh1106`: LDR 16 lx, screen answered. Guide update delegated.
- Next: upload `s2c_distance` and `s4_nest_check`, then the nest again, then doll 1 (stage 9).
- 2026-11-30 OLED: stuck lit left column on the nest SH1106 (offset 3 never writes RAM column 2). `oled::begin()` now wipes all 132 RAM columns once. nest_sh1106 builds; not yet checked on the board. Ports now: doll COM9, nest COM11.
- 2026-11-30 page knob is now a speed control (middle = stay, right = up, left = down, far = fast; `doll_logic::PageKnob`), new book opens at page 1. Logic test + doll build pass; not yet tried on the board.
- 2026-11-30 page knob speed now grows smoothly (1.5 pages/s at the middle zone's edge to 30 pages/s at the end, squared curve), middle zone ±700 counts.
- 2026-11-30 page knob: geometric speed 1.5 -> 60 pages/s, middle zone 30% (±614).
- 2026-11-30 page knob: 1 -> 60 pages/s, exponent t squared (gentle first half, ramps near the end).
- 2026-11-30 doll stuck on 'Checking...': upload_reading waited forever for an end block when RECORD was let go before the capture task started; every later recording then paired with the wrong attempt (nest: starts with no chunks -> TIMEOUT, 'last reading not finished'). Fixed: leave the wait when capture is idle and not recording. Open: nest answered 'flash is full' on chunk 1 of attempt 1, cause not yet known (need the nest's boot 'Free flash' line).
- 2026-11-30 doll 'straight to Checking': rec_pool_hit (set when the 10-slot audio pool ran out because the nest answered /v1/start slowly or not at all) was never cleared, so every later RECORD press stopped at once (CSV held_ms = 2). Now cleared on each RECORD press. Doll prints '[net] start/chunk/finish not accepted' with the nest's answer. Open: why start failed in that run (nest MESSAGES lines needed).

## Readings never reached the cloud: LittleFS taken out of the audio paths (2026-11-30)

- Symptom: every reading gave "Let us try again"; the doll reset (RFID/OLED cleared) after a phrase.
- Evidence: nest `chunk index=0 -> 409 the nest's flash is full` with 1184 KB free (LittleFS write refused); doll
  `[sound] read failed at byte 61440` at the same offsets every time, then `assert failed: lfs_file_read ...
  lfs_mlist_isopen` -> panic reboot (`CSV,boot,1,panic`). The cloud was fine (book 200, events 200): no audio got there.
- Fix: nest recordings + word clips go to a raw `rec` partition (`partitions_nest.csv`, envs nest/nest_sh1106 only),
  `nest_parts::FlashSlot`: erase per 4 KB sector, write, read back; any failure prints `FLASH chunk N not stored: <step
  at 0xADDR: ESP_ERR_...>` and `CSV,flash_fail`. Boot self-test writes/reads 64 KB (`Recording flash ... OK`) and stops
  the nest with the exact reason if not. LittleFS now only holds the dashboard outbox.
- Doll phrases: `tools/pio_doll_data.py` packs `data_doll/**/*.wav` as one raw block ("LPHR" index) in the spiffs
  partition; still uploaded with Upload Filesystem Image. Boot shows `phrases=8`; reads are esp_partition_read with exact
  errors, no file system. OTA (E6) keeps its two app slots on the dolls.
- Also: `rec_pool_hit` reset on each RECORD press; upload wait breaks when capture never started; `[net] start/chunk/
  finish not accepted` lines. Builds: doll, doll_2, nest, nest_sh1106 OK; phrase image checked byte for byte.
  NOT yet run on the boards. Re-test: upload nest_sh1106; doll: Upload + Upload Filesystem Image.
- Review (independent agent): approved. Applied: packer refuses >16 phrases / long UTF-8 names; nest removes old /rec and /clip files at boot. Left: tiny capture-start race in upload_reading (documented in code).
- Phrase packer: post-action by path missed on Windows (relative .pio\\build); now listed as pre: and post: and hooks the buildfs alias's own node. Verified with Windows PlatformIO in the normal folder: 958528 bytes, 8 phrases match.
- Flash fix confirmed on hardware (nest 'Recording flash OK', doll phrases=8). New blocker: doll->nest requests time out (start: TCP connect timeout over the phone hotspot, logged as -1). Added: doll '[net] ... no answer from the nest' (any failed request, ms + RSSI); nest 'SLOW' lines (>800 ms). Next: separate network loss from a slow nest.
- Network check from the laptop on Biotin B7 (2026-11-30): before the phone's hotspot settings change, 7/20 TCP connects failed and connects took 1-3.7 s (SYN resends). After the change: pings 0% loss; raw socket test 20/20 empty + 20/20 8 KB requests OK, median 0.10/0.17 s, worst 0.45 s. (curl.exe on Windows hung on every reply: a curl quirk, not the nest.) Full 1500-byte packets are dropped by this hotspot, but ESP32 TCP segments are 1476 B so the dolls are not affected.
- 2026-11-30 'Let us try again' root cause: Runpod endpoint 'assess' (y1w5ll6hvg8v5d) had workers.max=0 (kill switch) -> runsync 409 -> cloud 'assess answered 4,0: HTTPError 409' (Vercel logs, 4 readings). Owner OK'd: set max=1, min=0, idleTimeout 30 (read back: version 6, max 1, min 0). SET BACK TO max=0 WHEN TESTING ENDS. Still open: recordings cut at 2.6 s (81920 B = full doll pool) when chunks stall on the phone hotspot.
- 2026-11-30 cut-offs: (1) pool slots leaked (readings went 10 -> 3 pieces): blocks now carry their attempt number, stale ones are handed back, reclaim_pool() checks all 10 slots after every reading and prints '[audio] N of 10 slots lost: pool rebuilt'. (2) doll sends mu-law (src/common/mulaw.h), nest rebuilds 16-bit before storing: pool = 5.1 s, half the Wi-Fi load; Session::max_chunk_bytes 16384 (decoded). Doll + nest must both be uploaded. Tests + doll/doll_2/nest/nest_sh1106 builds pass; not yet on hardware.
- 2026-11-30 review fixes (independent agent): upload_reading keeps its own attempt number (blocks of a newer
  reading are pushed back, older ones handed back); drain_audio filters by attempt; pool_lock keeps reclaim_pool()
  and "start recording" apart; stale test/comments updated (chunk cap 16384, mu-law bodies).
- Cloud keeps a WAV of every recording it is sent, before the AI hears it: Supabase Storage bucket "books",
  recordings/<date>/<time>-doll<n>-a<attempt>-<uid>.wav (`_plumbing.keep_recording`, max 2 s, never blocks grading).
  Tests: tests.test_cloud + tests.test_add_book OK (add_book test updated to "Cats,3"). NOT deployed yet (needs push).
- 2026-11-30 20:31 (+07) owner asked for an always-warm AI: assess (y1w5ll6hvg8v5d) set workers min 1, max 1 (bills non-stop, catalog $0.288/h for cpu3c 8 vCPU; balance $9.15). SET BACK TO min 0, max 0 WHEN TESTING ENDS (session timer set for 00:31, lost if Claude exits).
- 2026-11-30 FIRST full hardware success (grades 4,2,1,2, word clips played). Bug: doll stayed on the word card: nothing redrew the screen after feedback, and with the mat reading fsr=0 the book timed out during 'Checking...' so RECORD was ignored. Fix: control_task redraws when feedback ends (doll.cpp); upload doll. Open: fsr=0 with the book on the mat.

## Practice word, teacher call, faster feedback (2026-11-30)
- Runpod `assess` switched OFF (workers 0/0, balance $9.03). Switch on before testing, off after.
- Practice: one word at a time. The nest remembers it per page and sends `&practise=N`; the cloud grades it first
  (>= 60 well done, >= 30 same word again, else or recording over 2x its length: grade the page). Small words
  ("a", "of" ...) are never practised. A one-word grade is stored as that reading's score.
- Teacher: STOP 2 s calls at any time; doll shows at desk / away (HC-SR04 < 40 cm) until ACK. Reading on keeps the call.
- Speed (not yet measured): no dashboard events during a reading, nest opens the TLS line while recording,
  recording copy saved while the AI works.
- Tests + 4 builds pass, independent review applied. NOT run on the boards yet.
- Open: one nest panic reboot (cause unknown); pressure mat reads 0 with the book on it.
- 2026-12-02 nest crash found: a request without `node` (e.g. an unauthorised GET /v1/status) crashed it in
  `log_request` (`tiny_http::text_arg` returned a String with a null buffer). Fixed in tiny_http.h; upload the nest.
  The 2026-12-02 laptop tests (2/30, 4/30 requests) were caused by this crash, so they say nothing about the network.
  Still open: dolls' failed requests, AI execution ~5 s (was 0.5-1.2 s).
- 2026-12-02 second nest crash (assert lfs_file_close): WiFiClientSecure::stop() leaves socket 0, so the second stop()
  (HTTPClient destructor) closed descriptor 0 = an open outbox file. Fixed with lumpi_net::SecureLine (socket -1 after stop).
  Probably also the old "panic" boot of 2026-11-30. Not yet run on the board.
- 2026-12-02 after uploading the fixed nest (dolls off, Biotin B7): 40/40 requests OK, median 69 ms, worst 197 ms; ping 30/30 avg 38 ms; no crash. Next: same test with both dolls running.

## Status 2026-12-02: ready for enclosure, measurements, 24 h run
- Working on hardware: readings graded (practice word, small words skipped), teacher call by STOP hold with at desk / away,
  Discord alert, ACK, dashboard events. Two nest crash bugs fixed (tiny_http.h text_arg; lumpi_net::SecureLine).
- Runpod `assess` switched OFF (workers 0/0). Switch on before any reading test; AI takes about 5 s per reading (was 0.5-1.2 s on 30 Nov).
- Open: pressure mat reads 0 with the book on it; doll-to-nest messages failed often on the old hotspot settings (fine now).
- Remaining plan: 1 enclosure, 2 measure and report values, 3 24 h run (nest on the laptop monitor, dolls on chargers;
  uptime from the cloud's room/status events), 4 docs, 5 video, 6 present.
