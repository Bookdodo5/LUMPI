# Dashboard guide: a guided tour of `dashboard/v7`

For a reader new to web code who must explain it to a teacher. Every `name` (file:line) below
points at the current files. If this guide and the code disagree, the code wins.

## 1. What the dashboard is

- A website the teacher opens in a web browser. It shows the classroom's LUMPI dolls almost live.
- It has three pages: **Overview** (`index.html`), **one doll** (`doll.html`), **one reading session** (`session.html`).
- It never talks to a doll. It only *reads* from the cloud program `api/lumpi.py` every few seconds.
- The cloud keeps every doll message in one database table (Supabase `events`) and sums it up on request.
- No framework and no build step: 3 HTML files, 1 CSS file and 4 JavaScript files, served as they are.

## 2. How data flows

```mermaid
flowchart TD
  A[Child uses a doll] --> B[Nest in the classroom]
  B --> C[Cloud program lumpi.py]
  C --> D[Supabase events table]
  D --> E[Three dashboard routes]
  E --> F[getJson in shared.js]
  F --> G[draw functions of the page]
  G --> H[Cards on the teacher screen]
```

The browser asks again on a timer (every 2 s or 10 s). Nothing is *pushed* to it.

## 3. The few web words you need

| Word | Plain meaning | Example from this code |
|---|---|---|
| **HTML** | The page's skeleton: boxes and their names. | `<div id="doll-rows">` (index.html:40) is an empty box for doll rows. |
| **CSS** | The look: colours, sizes, layout. | `--jp-ok: #3F7A31;` (style.css:14) is the green used for "Good". |
| **JavaScript (JS)** | The program the browser runs to fill the boxes. | `app.js` fills `doll-rows` with one row per doll. |
| **element / DOM / id** | Each box is an *element*; all of them together are the *DOM* (Document Object Model, the page as objects JS can change). An *id* is a box's unique name. | `byId` (shared.js:59) finds a box by its id. |
| **SVG** | Pictures described as shapes with x/y numbers, so JS can draw charts. | `svgPart("circle", { cx: 5, cy: 5, r: 4 })` (comment at shared.js:72). |
| **JSON** | Text that holds data as `{"name": value}` and lists `[...]`. Both Python and JS read it. | `{"status": "online", "needs_help": true}` |
| **fetch** | The browser's way to ask a web address for data. | `const response = await fetch(path);` (shared.js:157) |
| **async / await** | Asking the network takes time. `await` pauses *this* function until the answer arrives, without freezing the page. A function that uses `await` is marked `async`. | `async function getJson(path)` (shared.js:156) |
| **polling** | Asking again and again on a timer. | `repeat(2000, ...)` (shared.js:171) = every 2000 ms (2 s). |

Two more: `node_id` 0 is the **nest** (the hub in the room), 1 and 2 are **dolls**. Times are *unix seconds* (seconds since 1 Jan 1970).

## 4. Suggested reading order (about 2.5 hours)

| Step | Read | Time | Why this order |
|---|---|---|---|
| 1 | This guide, sections 1-5 | 20 min | Words and the data shape first. |
| 2 | `index.html` | 10 min | See the empty boxes and their ids. |
| 3 | `shared.js` lines 1-210 | 30 min | Constants, helpers and the timers every page uses. |
| 4 | `app.js` | 30 min | How the Overview fills its boxes. |
| 5 | `shared.js` lines 212-493 | 25 min | Live chips, the help popup and the score maths. |
| 6 | `doll.html` + `doll.js` | 20 min | Same pattern for one doll. |
| 7 | `session.html` + `session.js` | 15 min | The smallest page. |
| 8 | `shared.js` lines 494-644 | 15 min | The charts (read section 9 of this guide alongside). |
| 9 | `style.css` headings only | 5 min | Find, not read: see section 10. |

## 5. What the API sends

The three routes are worked out by `api/lumpi.py` from the stored events on every request.

**`/api/dashboard/nodes`** — `nodes` (lumpi.py:174). A list, one item per node, always with 0, 1 and 2:

```json
[{"node_id": 1, "recorded_at": 1794794425, "activity": "recording", "help_at": 1794794420,
  "values": {"uid": "04A1B2C3", "passage": 2, "attempt": 1, "fsr": 3100},
  "last_seen": 1794794425, "age_s": 3.2, "status": "online", "needs_help": true},
 {"node_id": 2, "status": "unknown"}]
```

`status`: `online` (last message under 30 s ago), `stale` (30-60 s), `offline` (60 s+), `unknown` (never heard). `needs_help`: help pressed under 5 minutes ago and the doll is not offline.

**`/api/dashboard/history?minutes=60`** — `history` (lumpi.py:210). Every non-score message in the window, per node:

```json
{"now": 1794794430, "minutes": 60,
 "nodes": {"0": [], "1": [{"recorded_at": 1794794401, "event_type": "start",
                           "activity": "book_on", "data": {"uid": "04A1B2C3", "passage": 2}}], "2": []}}
```

**`/api/dashboard/scores?day=today`** (or `day=past`: every day) — `scores` (lumpi.py:222). One *score line* per reading try, plus room readings (one a minute):

```json
{"scores": [{"node_id": 1, "recorded_at": 1794794410, "session": 1794794401,
             "uid": "04A1B2C3", "passage": 2, "attempt": 1, "score": 84,
             "words": [{"word": "three", "score": 67, "phonemes": [{"ipa": "θ", "score": 0, "heard": "f"}]}]}],
 "room": [{"recorded_at": 1794794400, "lux": 15.0, "distance_cm": 35.0}]}
```

`session` = when that doll's reading session began. `ipa` = one speech sound in the International Phonetic Alphabet. (Shortened: a real line lists every sound of every word.)

## 6. `shared.js`, section by section

Each page loads `shared.js` first, then its own file (index.html:181-182), so every page can use these.

**Constants** (lines 5-55): `DOLL_IDS` (shared.js:7) = dolls 1 and 2; `ACTIVITY_TEXT` (shared.js:9) turns
`book_on` into "Book on the mat"; `MODES` (shared.js:21) = Reading / Quiet / Idle with colours;
`SCORE_PRACTISE` (shared.js:31) = 60 and `SCORE_GOOD` (shared.js:32) = 85 set the three **bands**
(Practise under 60, Close 60-84, Good 85+); `LOGO` (shared.js:42) is the dog drawing.

| Function(s) | Purpose |
|---|---|
| `byId` (shared.js:59), `setText` (shared.js:63) | Find a box by id; put plain text into it. |
| `el` (shared.js:68), `svgPart` (shared.js:73) | Make a new HTML element / SVG shape with attributes and children. |
| `build` (shared.js:77), `svgText` (shared.js:86) | Inner step of both (set attributes, add children); a small grey SVG label at x, y. |
| `logo` (shared.js:90) | A fresh dog logo; lines 138-140 put one in every `<svg class="logo">`. |
| `clockTime` (shared.js:96), `dayOf` (shared.js:102), `shortDay` (shared.js:107) | Unix seconds -> "10:02"; -> "2026-11-20"; "2026-11-20" -> "20 Nov". |
| `minutesText` (shared.js:111), `percent` (shared.js:115), `changeText` (shared.js:123) | 900 s -> "15 min"; 71.6 -> "72%"; +4 -> "▲ 4", -3 -> "▼ 3". |
| `band` (shared.js:119) | A score -> its band (Good / Close / Practise) and colour. |
| `sent` (shared.js:128), `emptyNote` (shared.js:132) | Is a doll value really there (not `null`, not missing)?; a grey "nothing yet" line instead of fake numbers. |
| `repeat` (shared.js:144) | The polling engine: run a task now, then again `ms` later, forever. An error is logged and shown, and never stops it. |
| `getJson` (shared.js:156) | `fetch` a route; throw an error if the reply is not OK; return the JSON. |
| `watchNodes` (shared.js:167) | Every 2 s: get nodes, draw the nest dot, call the page's draw, update the help popup. |
| `watchScores` (shared.js:186) | Today / Past buttons; reload today's scores every 10 s (Past only on a click). |
| `modeOf` (shared.js:214) | Activity -> mode: `quiet_study` = quiet, a reading activity = reading, else idle. |
| `setDot` (shared.js:221), `drawNestDot` (shared.js:231) | Colour the header's nest dot; choose that colour from the nest's `status`. |
| `setChip` (shared.js:244), `setModeChip` (shared.js:251), `setStateChip` (shared.js:264) | Paint a small label ("chip"); the mode chip; the Needs help / OK / No msg / Last seen chip. |
| `loadHelpSeen` (shared.js:297) | Read the answered help presses saved in the browser. |
| `bookParts` (shared.js:279), `drawHelpPopup` (shared.js:305) | ["Book 04A1B2C3", "p.2"] from a doll's values; show the red "A child needs help" box (walk-through A). |
| `sortedPoints` (shared.js:340), `modeSegments` (shared.js:345) | One doll's history in measuring order; cut a time span into one-mode blocks (gap over 60 s = "no data"). |
| `ofDoll` (shared.js:382), `mean` (shared.js:386), `average` (shared.js:391) | One doll's score lines; average of any list; average score, or `null` if none. |
| `groupBy` (shared.js:396), `weakestFirst` (shared.js:408) | Group items by a key (first-seen order); sort lowest average first. |
| `sessionsOf` (shared.js:413), `classesOf` (shared.js:425) | Group score lines into reading sessions; into class days. |
| `wordsOf` (shared.js:438), `soundsInWords` (shared.js:450) | Every word read, worst first; the sounds inside some word reads, weakest first. |
| `weakSoundsText` (shared.js:459), `soundsOf` (shared.js:469) | "Weak sound: /θ/ 0%" (a word's two weakest sounds under Good); every sound, worst first, with its words and change first -> last day. |
| `scoreRow` (shared.js:497), `soundRows` (shared.js:507), `wordRows` (shared.js:517) | One list row (label, coloured bar, "72%", small line under); the rows of the sounds list; of the words list. |
| `statCell` (shared.js:526) | A small label over a big number. |
| `scoreChart` (shared.js:534), `dayChart` (shared.js:597), `scoreGauge` (shared.js:605) | Line chart of scores 0-100; the same with one point per class day (at most 6 dates); the half-circle meter. See section 9. |

**Why the score maths lives in the browser:** the server sends raw score lines and each page groups them differently (per session, day, word or sound), so one set of small functions serves all three.

## 7. The three pages

Always the same pattern: the HTML holds empty boxes with ids; the page's JS fetches data and calls a `draw...` function, which builds elements and swaps them into the box with `replaceChildren`. `<body data-view="today">` plus the CSS rule at style.css:1095-1097 hides Past-only cards while Today is chosen (and the other way round).

### Overview: `index.html` -> `app.js`

Start-up (app.js:429-447): `watchNodes` draws room and dolls every 2 s; `repeat` fetches 60 minutes of history every 10 s; `watchScores` draws the score cards.

| Function | Purpose | Card it fills (id) |
|---|---|---|
| `gaugePoint` (app.js:29), `arcPath`, `lightZone`, `drawRoom` (app.js:62) | Lux (light level) -> meter angle (0 to 1000 lx on a log scale, `luxPart`) and zone name (Too dark · dolls pause under 5 lx, In between · no change 5 to 8 lx, Light enough from 8 lx); draw the light meter and teacher distance bar, "(old)" if the nest is not online. | Room (`light-marker`, `teacher-cm`) |
| `dollRow` (app.js:107), `drawDolls` (app.js:129) | One row: name, book, activity, mode and state chips, red on help or offline; all rows, help first, then offline, stale, unknown, online. | Dolls (`doll-rows`) |
| `modeBar` (app.js:138), `drawModes` (app.js:157) | One bar of blocks, width = seconds (CSS `flex`); a bar per doll plus a time axis. | Mode · last hour (`mode-rows`) |
| `drawActivity` (app.js:174) | The 5 newest *changes* (book on, new activity, help). | Recent activity (`activity-rows`) |
| `drawTrend` (app.js:211) | Today: one point per session; Past: one per class day. | Score trend (`trend-chart`) |
| `drawImproved` (app.js:257) | Latest minus first session (or class), averaged over dolls. | Improved (`improved`) |
| `drawClassScore` (app.js:281) | Average of all score lines, with each doll's average. | Pronunciation (`class-score`) |
| `drawClassHistory` (app.js:300) | Past only: one row per class day, newest first. | Class by class (`history-rows`) |
| `drawRoomPast` (app.js:323) | Past only: light and distance against each session score. | Room (`light-scatter`) |
| `roomDuring` (app.js:350), `correlation` (app.js:357) | Average room value during a session (+60 s); Pearson *r*, -1 to +1: how strongly two numbers move together. | helper |
| `linkText` (app.js:375), `scatterChart` (app.js:389) | *r* -> words (under 0.2 "no clear link", 0.5+ "strong"); dot chart, room value across, score up. | Room (`light-link`, `light-scatter`) |
| `drawScores` (app.js:413) | Calls all the score drawers above, plus the sounds and words lists. | several |

### One doll: `doll.html?doll=1` -> `doll.js`

`?doll=1` in the address picks the doll (doll.js:12-15; a bad value shows Doll 1). Start-up (doll.js:325-339): `watchNodes` for the header, 180 minutes of history every 10 s, `watchScores`.

| Function | Purpose | Card it fills (id) |
|---|---|---|
| `drawHeader` (doll.js:26) | Mode and state chips, book, page, last active. | Header (`doll-info`) |
| `todayPoints` (doll.js:47) | This doll's history since local midnight. | helper |
| `drawModeChanges` (doll.js:52) | "10:05 Reading → Quiet Study", newest first, at most 8. | Mode changes |
| `drawTimeline` (doll.js:74) | One SVG with lanes: mode, noise, scores, red help lines. | Today timeline (`timeline`) |
| `drawSummary` (doll.js:200) | Minutes reading / quiet, sessions, tries, average, help presses (Past: per class). | At a glance (`summary`) |
| `drawLatest` (doll.js:235) | Meter for the latest session (Past: class) and the timeline card's Past chart. | Latest session (`latest-gauge`) |
| `drawPractice` (doll.js:283) | Words read twice or more: first score -> latest score. | Did practising help? (`practice`) |
| `drawScores` (doll.js:312) | Keeps this doll's score lines and calls the drawers. | several |

### One session: `session.html` -> `session.js`

`/session.html?doll=2` = that doll's latest session today; no `?doll` = the whole class today. No Today / Past buttons, so always today. `watchNodes` runs only for the help popup (session.js:137).

| Function | Purpose | Card it fills (id) |
|---|---|---|
| `soundsInOrder` (session.js:22) | A word's sounds in reading order, averaged over reads. | helper |
| `wordCell` (session.js:32), `passageRow` (session.js:50) | One word: coloured word, its %, each sound ✓ (60+) or ✗; a label then a line of word cells. | Passage (`passages`) |
| `drawPage` (session.js:58) | Fills every card from one prepared `page` object. | all (`score-gauge`, `band-bar`, `passages`...) |
| `drawDoll` (session.js:80), `drawClass` (session.js:107) | Build that object for one doll (one row per try); for the class (one row per book page, words averaged). | via `drawPage` |

## 8. Two walk-throughs

**A. A child presses help -> popup.** Example: Doll 1, book 04A1B2C3, page 2, pressed at 10:02.

1. The doll tells the nest; the nest sends a `help` event to `/api/telemetry`; `telemetry` (lumpi.py:24) stores it.
2. Within 2 s, `watchNodes` (shared.js:167) calls `getJson("/api/dashboard/nodes")`.
3. `nodes` (lumpi.py:174) sets `help_at` = 10:02 and `needs_help: true` (under 300 s and not offline).
4. `drawHelpPopup` (shared.js:305) keeps dolls with `needs_help` whose `help_at` the teacher has not yet answered (`helpSeen`).
5. If that list is the same as 2 s ago it stops (no flicker, no repeat announcement); else it shows "⚑ A child needs help", "Doll 1 · asked at 10:02 · Book 04A1B2C3 · p.2" and "OK, I am going".
6. On the Overview, `drawDolls` (app.js:129) moves Doll 1 to the top, red row, chip "⚑ Needs help".
7. Within 10 s `drawActivity` (app.js:174) lists "10:02 Doll 1 ⚑ asked for help"; the doll page draws a red dashed line.
8. The teacher clicks OK: `helpSeen[1]` = 10:02 and the box hides. It is saved in this browser (`localStorage`), so a reload and other tabs stay quiet. Nothing goes to the doll.
9. At 10:07 (`WINDOW_S` (lumpi.py:171) = 300 s) `needs_help` turns false, so the chip and any unanswered popup go away.

**B. A reading score arrives -> Overview and session page.** Example: Doll 1 reads "three fish", says "f" for "θ".

1. The nest sends the recording to `/v1/assess`; `assess` (lumpi.py:45) asks the AI which sounds it heard.
2. `grade` (lumpi.py:70) compares: "three" has 2 of 3 sounds right = 67; "fish" 100; total = 84.
3. The score is stored as a `score` event; `session_start` (lumpi.py:31) adds `session` = when reading began.
4. Within 10 s `watchScores` (shared.js:186) fetches `/api/dashboard/scores?day=today` and calls the page's `drawScores`.
5. Overview: `drawTrend` (app.js:211) adds a Doll 1 point at the session's start time, height 84; `drawClassScore` (app.js:281) shows "84%" in amber (84 is Close).
6. `soundRows` (shared.js:507) puts `/θ/ 0%` at the top; `wordRows` (shared.js:517) shows "three 67% ×1, Weak sound: /θ/ 0%".
7. Session page `/session.html?doll=1`: `drawDoll` (session.js:80) takes Doll 1's latest session; `drawPage` (session.js:58) draws the meter at 84, the band bar (1 Close word, 1 Good word) and the timing card.
8. In the passage row, `wordCell` (session.js:32) shows "three 67%" with θ ✗, ɹ ✓, i ✓ ("ː" is removed by `norm` (lumpi.py:95)).

## 9. How the charts are drawn

An SVG has its own grid set by `viewBox`: `viewBox="0 0 380 220"` = 380 units across, 220 down, scaled to fit the box.
**y grows downwards**, so a high score needs a *small* y. Shapes used: `line`, `polyline` (dots joined by lines), `circle`, `rect`, `path` (curves), `text`; a `<title>` inside a shape is its hover tooltip.

`scoreChart` (shared.js:534) turns data into positions with two formulas (lines 535, 540 and 542, exact):

```js
  const [left, right, top, bottom] = [36, 296, 12, 196];
    return left + 10 + (x - xMin) / (xMax - xMin) * (right - left - 20);
  const yOf = (y) => bottom - y / 100 * (bottom - top);
```

Worked example (Past view, 3 class days, so x runs 0 to 2; Doll 1 averaged 84 on day 2, x = 1):

| Step | Sum | Result |
|---|---|---|
| x | 36 + 10 + (1 - 0) / (2 - 0) × (296 - 36 - 20) = 46 + 0.5 × 240 | 166.0 |
| y | 196 - 84 / 100 × (196 - 12) = 196 - 154.56 | 41.4 |

So the dot is `<circle cx="166" cy="41.44" r="4">`: score 0 sits on y = 196 (bottom), 100 on y = 12 (top), the Good line (85) on y = 39.6. The meter `scoreGauge` (shared.js:605) uses an angle
instead: 0 = far left, 100 = far right, so 84 lands at (217.6, 81.8) on a circle of radius 100 round (130, 130).
`scatterChart` (app.js:389) and `drawTimeline` (doll.js:74) use the same idea with their own numbers.

## 10. `style.css` map

| Lines | Section | What it styles |
|---|---|---|
| 3-24 | Theme tokens | Every colour and font, as `--jp-...` names. Change colours here. |
| 26-284 | Page frame | Header, Today / Past buttons, status dots, three columns, footer. |
| 285-425 | Cards | Card boxes, scrolling lists, chart boxes, empty notes, chips. |
| 426-471 | Help popup | The red box in the bottom-right corner. |
| 472-548 | Score lists | `score-row` bars and `statCell` numbers. |
| 549-891 | Overview page | Doll rows, mode bars, room meter, distance bar, class rows. |
| 892-941 | Doll page | Header chips, summary grid, practice rows. |
| 942-1093 | Session page | Passage rows, word cells, ✓ / ✗ sounds, band bar. |
| 1094-1098 | Today / Past | Hides `.past-only` cards in Today and `.today-only` in Past. |

## 11. How to change common things

| To change | Edit here | Server twin to keep in step |
|---|---|---|
| A colour (e.g. the Good green) | `--jp-ok` (style.css:14) | none |
| Practise line (60) | `SCORE_PRACTISE` (shared.js:31), and the key text at session.html:53-56 | `PASS_SCORE` (lumpi.py:19): also decides which words the doll makes the child practise |
| Good line (85) | `SCORE_GOOD` (shared.js:32), key text session.html:52-53 | none |
| Live refresh (2 s) | `repeat(2000` (shared.js:171) | none |
| Score / history refresh (10 s) | `repeat(10000` (shared.js:205); `repeat(10000` (app.js:442) and (doll.js:329) | none |
| Online / stale / offline (30 s / 60 s) | — (decided by the server) | `status` (lumpi.py:202); also `NO_DATA_AFTER_S` (shared.js:28) |
| How long help shows (5 min) | — | `WINDOW_S` (lumpi.py:171) |
| Teacher "near" (40 cm) | change `TEACHER_NEAR_CM` (and the bar scale `DISTANCE_MAX_CM`) in app.js only; the labels, bar and green zone follow | `teacher_margin_cm` (config/settings.h, `room::`) |
| Light zones (dark under 5 lx, bright from 8 lx, held 3 s) | change `DARK_LUX`, `BRIGHT_LUX`, `DARK_HOLD_S` (and the log scale end `LUX_MAX`) in app.js only; the arcs, labels and note follow | `dark_lux`, `bright_lux`, `dark_hold_ms` (config/settings.h, `room::`) |
| Noise bands (62 / 70 dB; 70 = nest warning limit) | `NOISY_DB` (doll.js:9), `TOO_LOUD_DB` (doll.js:10) | none |
| Reading activities | `READING_ACTIVITIES` (shared.js:20) | `READING` (lumpi.py:18) |

After a change, reload the page in the browser (no build step is needed).

## 12. Likely teacher questions

| Question | Short answer |
|---|---|
| Is it live? | Nearly: nodes every 2 s, history and today's scores every 10 s. It asks; the server never pushes. |
| Where is "online" decided? | On the server, in `nodes` (lumpi.py:174), from the time of the last message. |
| What happens if the cloud is down? | `repeat` catches the error, the dot turns red ("Cloud not reachable · retrying"), chips say "No server", and it keeps trying. |
| Can a doll's text break the page? | Network text is only ever put in as text (`textContent`, `el`), never as HTML (comment at shared.js:3). |
| Why do two dolls never get mixed up? | Every score line and message carries `node_id`; `ofDoll` (shared.js:382) filters by it. |
| How is a word scored? | Sounds right ÷ (book sounds + extra sounds), in `score_words` (lumpi.py:130). The page only averages. |
| What is a "session"? | An unbroken run of reading activities on one doll; the server stamps its start time on each score. |
| Why Today and Past? | Today = this class, reloaded every 10 s. Past = every saved day, fetched only when its button is clicked. |
| What does *r* mean on the Room card? | Pearson correlation: near +1 or -1 = strong link, near 0 = none. It is not proof of cause. |

## 13. Honest limitations

- **Not two-way:** "OK, I am going" only hides the popup in that one browser. The doll is not told; a teacher on another device still sees it.
- **"OK" stays in one browser:** answered help presses are saved by the browser (`HELP_SEEN`, shared.js:292); another computer or phone still shows the popup.
- **Not notified:** no sound, phone or e-mail alert. The page must be open and looked at. After 5 minutes a missed help press disappears.
- **Placeholders:** the 60 / 85 bands (session.html:57 says so) and the 60 / 70 dB noise bands (doll.js:6) are not calibrated.
- **Two dolls only:** `DOLL_IDS` (shared.js:7) and the server's `SHOWN_NODES` (lumpi.py:170) list 1 and 2.
- **Past view grows:** `day=past` sends every score ever, so the reply grows with every class.
- **Sound scores are 0 or 100** per read (lumpi.py:146): a sound's % is how often it was right, not how well.
