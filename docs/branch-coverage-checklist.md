# LUMPI branch-coverage checklist (hardware)

Every decision in the real firmware (`doll.cpp`, `nest.cpp`, and the shared rules in `src/common/`)
has at least one test below that takes each of its paths. Tick a box only when the
**Pass when** column is seen on the monitor or the screen. Logs: doll on COM10, nest on COM9.

The pure rules in `src/common/` also have laptop tests (`tests/test_*.cpp`, `tests/test_*.py`):
run them too, as they cover branches that are hard to reach with real hardware (old attempts, odd sizes).

## A. Boot and Wi-Fi

| ✓ | # | Branch | Do | Pass when |
|---|---|---|---|---|
| ☐ | A1 | doll: all parts found | Power the doll | `[boot] doll 1 ... mic=1 spk=1 fs=1 rfid=1 oled=1` |
| ☐ | A2 | doll: a part missing | Unplug the RFID reader, press EN | `rfid=0`; the doll still runs |
| ☐ | A3 | doll: no phrase files | (once) boot a doll with no filesystem image | `fs=0`; commands show text, `[sound] ... missing` |
| ☐ | A4 | nest: parts found | Power the nest | `Light (LDR) ... lux`, `Teacher screen ..... answered at 0x3C` |
| ☐ | A5 | nest: Wi-Fi retry | Turn the hotspot off for 30 s, then on | `still down (status N ...): trying again` every 10 s, then connects |
| ☐ | A6 | nest: 5-minute restart | Hotspot off for 6 min, no reading running | `down for 5 minutes: restarting the nest`, then boots and reconnects |
| ☐ | A7 | wrong LAN key | Build one doll with a different `LUMPI_LAN_KEY` | nest answers 401 `wrong LUMPI_LAN_KEY`; restore the key |
| ☐ | A8 | unknown doll number | Send a request with `node=3` (laptop curl) | 409 `node must be 1 or 2` |

## B. Book, mat and page knob (doll)

| ✓ | # | Branch | Do | Pass when |
|---|---|---|---|---|
| ☐ | B1 | book on (IDLE -> READY) | Put a book on the mat | screen leaves "Put a book on the mat", shows the book and `Page 1` |
| ☐ | B2 | short lift keeps the session | Lift the book 10 s, put it back | same page and mistake counts |
| ☐ | B3 | long lift ends it (READY -> IDLE) | Lift for 35 s | idle screen; counts cleared |
| ☐ | B4 | tag: title known | Show a tag the cloud knows | the title on the screen (`ok,<title>`) |
| ☐ | B5 | tag: title pending | Show a new tag | UID first, title a few seconds later (asks again every 2 s, 5 times at most) |
| ☐ | B6 | tag: nest offline | Show a tag with the nest's internet off | the UID stays (answer `offline`) |
| ☐ | B7 | bad UID refused | (laptop curl) `book?uid=xyz` | 409 `uid must be uppercase hex` |
| ☐ | B8 | page knob up / down / limits | Turn the knob both ways, past the ends | page steps 1 by 1; never below 1 or above 999 |

## C. Reading (doll + nest + cloud)

| ✓ | # | Branch | Do | Pass when |
|---|---|---|---|---|
| ☐ | C1 | RECORD with no book | Hold RECORD on the idle screen | nothing happens |
| ☐ | C2 | too short (< 0.5 s) | Tap RECORD | cancelled, back to the book screen |
| ☐ | C3 | normal reading | Hold 2 s and 6 s | `Checking...`, then a grade; `CSV,reading,...` |
| ☐ | C4 | 10 s limit | Hold 12 s | cut at 10 s (`320000` bytes) |
| ☐ | C5 | RECORD while feedback plays | Press RECORD during a spoken reply | ignored until the reply ends |
| ☐ | C6 | grade 1 (well done) | Read the page well | `[cmd] 1`, praise gesture, phrase |
| ☐ | C7 | grade 2 (wrong words) | Misread 1 word, then 4+ words | word card with IPA, its clip plays; at most 3 words acted |
| ☐ | C8 | grade 3 (move closer) | Read quietly far from the doll | `[cmd] 3` |
| ☐ | C9 | grade 4 (try again / cloud error) | Turn the nest's internet off, read | `[cmd] 4` after the wait |
| ☐ | C10 | grade pending | Read normally, watch the nest | `pending` answers before the grade |
| ☐ | C11 | nest busy | Start a 2nd reading on the same doll before the 1st is graded | 409 `busy`, doll says try again |
| ☐ | C12 | dark at start | Cover the LDR, hold RECORD | 409 `dark`; doll shows Too dark |
| ☐ | C13 | 45 s grading limit | Block the cloud (wrong `LUMPI_ADAPTER_URL`) | grade 4 after about 45 s |
| ☐ | C14 | nest restarts mid-reading | Pull the nest's power while checking | doll says try again; nest `unknown attempt` |
| ☐ | C15 | two dolls at once | `doll` and `doll_2` read together | both graded, no mix-up |

## D. Mistakes and the teacher call

| ✓ | # | Branch | Do | Pass when |
|---|---|---|---|---|
| ☐ | D1 | count 1..4 | Miss the same word 4 times | `CSV,count` 1..4, no proposal |
| ☐ | D2 | count 5 -> proposal | Miss it a 5th time | `Call your teacher? Hold STOP (2 s)` |
| ☐ | D3 | proposal: RECORD instead | Press RECORD on the proposal | proposal gone; that count restarts |
| ☐ | D4 | proposal: 30 s timeout | Do nothing for 30 s | proposal gone |
| ☐ | D5 | proposal: hold STOP 2 s | Hold STOP | `[cmd] 7` (told teacher); nest `HELP ... press ACK` |
| ☐ | D6 | waiting -> ACK -> coming | Press ACK on the nest | `[cmd] 8`, wave gesture |
| ☐ | D7 | teacher screen near / far | Stand < 40 cm from the nest, then walk away | screen on with the call; off when away |
| ☐ | D8 | help while dark | Call, then cover the LDR | help answer `dark` |
| ☐ | D9 | STOP hold with no proposal | Hold STOP 2 s on the book screen | nothing |

## E. Quiet mode (needs a book on the mat)

| ✓ | # | Branch | Do | Pass when |
|---|---|---|---|---|
| ☐ | E1 | STOP short: quiet ON / OFF | Short STOP twice | `[stop] ... quiet mode ON`, then `OFF` |
| ☐ | E2 | below the limit | Stay quiet | `[quiet] ... -> nest 200 ok`, screen `Noise: xx dB`, `Max: 70 dB` |
| ☐ | E3 | over the limit | Talk loudly 1 s | `[cmd] 5: Shh`, whole phrase, gesture, stays in quiet mode |
| ☐ | E4 | 30 s cooldown | Loud again within 30 s | no second Shh |
| ☐ | E5 | nobody present | Book off the mat, talk loudly | no Shh |
| ☐ | E6 | quiet while dark | Cover the LDR in quiet mode | noise answer `dark`, Too dark screen; uncover: back to quiet mode |
| ☐ | E7 | STOP during recording | Short STOP while holding RECORD | quiet mode does not toggle |

## F. Dark room

| ✓ | # | Branch | Do | Pass when |
|---|---|---|---|---|
| ☐ | F1 | dark after 3 s under 5 lx | Cover the LDR | nest `ROOM DARK`; doll `CSV,dark,1,1`, sleepy gesture, whole phrase |
| ☐ | F2 | short shadow (< 3 s) | Cover for 1 s | no dark |
| ☐ | F3 | between 5 and 8 lx | Half-cover | no change either way |
| ☐ | F4 | repeat while dark | Keep covered 30 s | warning again 10 s after each one ends |
| ☐ | F5 | inputs blocked | Press RECORD and STOP while dark | nothing |
| ☐ | F6 | dark mid-recording | Cover while holding RECORD | recording cancelled |
| ☐ | F7 | light again (>= 8 lx for 3 s) | Uncover | `CSV,dark,1,0`, previous mode back |
| ☐ | F8 | LDR missing | Unplug the 10k resistor | the nest never goes dark |

## G. Nest to dashboard

| ✓ | # | Branch | Do | Pass when |
|---|---|---|---|---|
| ☐ | G1 | events sent | Run any test above with the dashboard open | `CSV,event,...,200` and the dashboard updates |
| ☐ | G2 | outbox while offline | Hotspot internet off 5 min, then on | events arrive late, once each (age column) |
| ☐ | G3 | refused event dropped | (laptop) send an event with a bad cloud key | 401 logged, dropped, not re-sent |
| ☐ | G4 | noise point every 10 s, warning at once | Quiet mode with the dashboard open | noise dots appear; a Shh shows at once |
| ☐ | G5 | wrong CA | Build with a wrong `LUMPI_CLOUD_CA` | cloud error, grade 4; put the right CA back |

## H. Sound safety net

| ✓ | # | Branch | Do | Pass when |
|---|---|---|---|---|
| ☐ | H1 | whole file plays | Any command | `[sound] <file>: N of N bytes` |
| ☐ | H2 | read retry | (happens by itself on USB power) | `read failed ... retry 1`, then `N of N bytes` |
