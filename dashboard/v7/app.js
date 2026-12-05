// Overview page (index.html).
// Live: nest, light, teacher distance, doll rows, mode in the last hour, recent activity.
// Scores, Today = this class or Past = every saved class: trend, class score, sounds, words, improved,
// class by class, and light / teacher distance against the score.

// Nest limits: must match config/settings.h room:: (dark_lux, bright_lux, dark_hold_ms, teacher_margin_cm).
const DARK_LUX = 5;          // dark after 3 s below this (the nest blocks the dolls)
const BRIGHT_LUX = 8;        // light again after 3 s at or above this
const DARK_HOLD_S = 3;       // seconds a reading must hold before the nest changes state
const TEACHER_NEAR_CM = 40;  // teacher near / teacher screen on below this

// Display scales (not nest settings): the gauge and light charts run 0 to 1000 lx on a log scale, the distance bar 0 to 100 cm.
const LUX_MAX = 1000;
const LUX_TICKS = [0, 10, 100, LUX_MAX];  // labelled lux values on the gauge

// Lux -> 0 to 1 along the scale (log, so 5 vs 8 lx and 150 vs 400 lx are all readable).
const luxPart = (lux) => Math.min(1, Math.log10(1 + Math.max(lux, 0)) / Math.log10(1 + LUX_MAX));
const DISTANCE_MAX_CM = 100;

// Dolls that need help come first, then dolls with a connection problem.
const ROW_ORDER = { help: 0, offline: 1, stale: 2, unknown: 3, online: 4 };

// ---- Live: room and dolls ----

// Gauge: the angle runs from 180° (0 lx, far left) to 0° (LUX_MAX, far right) on the log scale (luxPart) round the centre
// (130, 140). The nest cannot be asked for its dark flag, so the zone words say what the nest does.
const GAUGE_RULE = `Dolls pause after ${DARK_HOLD_S} s under ${DARK_LUX} lx; restart after ${DARK_HOLD_S} s at ${BRIGHT_LUX} lx or more`;

function gaugePoint(lux, radius) {
  const angle = (180 - 180 * luxPart(lux)) * Math.PI / 180;
  return [(130 + radius * Math.cos(angle)).toFixed(1), (140 - radius * Math.sin(angle)).toFixed(1)];
}

function arcPath(fromLux, toLux) {
  return `M${gaugePoint(fromLux, 102).join(" ")} A102 102 0 0 1 ${gaugePoint(toLux, 102).join(" ")}`;
}

function lightZone(lux) {
  return lux < DARK_LUX ? "Too dark · dolls pause" : lux < BRIGHT_LUX ? "In between · no change" : "Light enough";
}

// Fill in everything on the page that depends on the constants above.
function drawLimits() {
  byId("arc-dark").setAttribute("d", arcPath(0, DARK_LUX));
  byId("arc-between").setAttribute("d", arcPath(DARK_LUX, BRIGHT_LUX));
  byId("arc-light").setAttribute("d", arcPath(BRIGHT_LUX, LUX_MAX));
  setText("gauge-max", `${LUX_MAX} lx+`);
  const gauge = byId("light-marker").closest("svg");
  for (const lux of LUX_TICKS.slice(1, -1)) {  // the two ends are already labelled in index.html
    const [x, y] = gaugePoint(lux, 84);
    gauge.append(svgText(x, y, String(lux), { "font-size": 9, fill: "var(--jp-grey)", "text-anchor": "middle" }));
  }
  setText("light-rule", GAUGE_RULE);
  setText("near-label", `Near · under ${TEACHER_NEAR_CM} cm`);
  setText("distance-max", `${DISTANCE_MAX_CM} cm+`);
  document.documentElement.style.setProperty("--near", `${TEACHER_NEAR_CM / DISTANCE_MAX_CM * 100}%`);
}
drawLimits();

// Light and teacher distance from the nest. Old values say "(old)", missing ones say so in
// words, so a failed sensor or a silent nest never looks like a live reading.
function drawRoom(nest) {
  const known = nest.status !== "unknown";
  // a reading the nest left out counts as missing, like null
  const lux = known && sent(nest.values.lux) ? nest.values.lux : null;
  const distance = known && sent(nest.values.distance_cm) ? nest.values.distance_cm : null;
  const old = nest.status === "online" ? "" : " (old)";
  const seen = `${nest.status === "online" ? "Updated" : "Old ·"} ${clockTime(nest.last_seen)}`;
  setText("light-seen", known ? seen : "No reading yet");

  const marker = byId("light-marker");
  marker.setAttribute("visibility", lux === null ? "hidden" : "visible");
  if (lux === null) {
    setText("light-zone", known ? "No reading" : "Waiting");
    setText("light-lux", "— lx");
  } else {
    // the dot rides just outside the arc, so it never hides the narrow "in between" band
    const [x, y] = gaugePoint(lux, 119);
    marker.setAttribute("cx", x);
    marker.setAttribute("cy", y);
    setText("light-zone", lightZone(lux));
    setText("light-lux", `${Math.round(lux)} lx`);
  }

  const spoken = `Light gauge: ${byId("light-zone").textContent}, ${byId("light-lux").textContent}`
    + (lux === null ? "" : old) + `. ${GAUGE_RULE}`;
  marker.closest("svg").setAttribute("aria-label", spoken);

  const bar = byId("teacher-marker");
  bar.style.visibility = distance === null ? "hidden" : "visible";
  if (!known) {
    setText("teacher-near", "Teacher near nest: —");
    setText("teacher-cm", "— cm");
  } else if (distance === null) {
    // the nest sends null when no echo comes back: nobody in range
    setText("teacher-near", `Teacher near nest: No · nobody in range${old}`);
    setText("teacher-cm", `Nobody in range${old}`);
  } else {
    const cm = Math.floor(distance);  // shown and compared as whole cm, so 39.6 is 39 and near
    setText("teacher-near", `Teacher near nest: ${cm < TEACHER_NEAR_CM ? "Yes" : "No"}${old}`);
    setText("teacher-cm", `${cm} cm${old}`);
    bar.style.left = `${Math.min(cm, DISTANCE_MAX_CM) / DISTANCE_MAX_CM * 100}%`;
  }
}

// One doll row: name, book / page / try and activity, mode chip, state chip.
function dollRow(doll) {
  const mode = el("span", { class: "chip" });
  const state = el("span", { class: "chip state" });
  setModeChip(mode, doll);
  setStateChip(state, doll);
  let what = "Waiting for the first message";
  if (doll.status !== "unknown") {
    const attempt = sent(doll.values.attempt) ? [`try ${doll.values.attempt}`] : [];
    const activity = ACTIVITY_TEXT[doll.activity] || "No activity yet";
    what = [...bookParts(doll.values), ...attempt, activity].join(" · ");
  }
  const row = el("a", { class: "row doll-row", href: `/doll.html?doll=${doll.node_id}` },
    el("div", {},
      el("div", { class: "doll-name" }, logo(), `Doll ${doll.node_id}`),
      el("div", { class: "doll-what" }, what)),
    mode, state, el("span", { class: "chevron" }, "›"));
  if (doll.needs_help || doll.status === "offline") {
    row.style.background = "var(--jp-red-tint)";  // red row, as in the design
  }
  return row;
}

function drawDolls(nodes) {
  const order = (doll) => (doll.needs_help ? ROW_ORDER.help : ROW_ORDER[doll.status]);
  const dolls = DOLL_IDS.map((id) => nodes[id]).sort((a, b) => order(a) - order(b) || a.node_id - b.node_id);
  byId("doll-rows").replaceChildren(...dolls.map(dollRow));
}

// ---- Live: mode bars and recent activity (last hour) ----

// One bar of blocks per doll, like the "Mode today" wireframe; wide blocks say "Quiet 15m".
function modeBar(segments) {
  const total = segments.reduce((sum, segment) => sum + (segment.to - segment.from), 0);
  return el("div", { class: "mode-bar" }, ...segments.map((segment) => {
    const seconds = segment.to - segment.from;
    const range = `${clockTime(segment.from)}–${clockTime(segment.to)}`;
    if (segment.mode === null) {
      return el("div", { class: "no-data", style: `flex:${seconds}`, title: `No data ${range}` });
    }
    const mode = MODES[segment.mode];
    const color = segment.mode === "idle" ? "var(--jp-grey)" : "var(--jp-white)";
    const block = el("div", { style: `flex:${seconds};background:${mode.color};color:${color}`,
                              title: `${mode.name} ${range}` });
    if (seconds / total > 0.28) {
      block.textContent = `${mode.short} ${Math.round(seconds / 60)}m`;
    }
    return block;
  }));
}

function drawModes(history) {
  const start = history.now - history.minutes * 60;
  const end = history.now;
  const grid = el("div", { class: "mode-grid" });
  for (const dollId of DOLL_IDS) {
    const segments = modeSegments(sortedPoints(history, dollId), start, end);
    grid.append(el("b", {}, `Doll ${dollId}`), modeBar(segments));
  }
  const axis = el("div", { class: "time-axis" },
    el("span", {}, clockTime(start)),
    el("span", {}, clockTime((start + end) / 2)),
    el("span", {}, "now"));
  grid.append(el("span"), axis);
  byId("mode-rows").replaceChildren(grid);
}

// Only changes are listed: a book put on the mat, a new activity, or a help press.
function drawActivity(history) {
  const changes = [];
  for (const dollId of DOLL_IDS) {
    let previous = null;
    for (const point of sortedPoints(history, dollId)) {
      const add = (text, alert) => {
        changes.push({ time: point.recorded_at, dollId: dollId, text: text, alert: alert });
      };
      if (point.event_type === "help") {
        add(" ⚑ asked for help", true);
        continue;
      }
      if (point.event_type === "noise") {
        continue;
      }
      if (point.event_type === "start") {
        add(` started reading ${point.data.uid ? `book ${point.data.uid}` : "a book"}`, false);
      } else if (point.activity !== previous && point.activity !== null) {
        add(` → ${ACTIVITY_TEXT[point.activity] || point.activity}`, point.activity === "stopped");
      }
      previous = point.activity;
    }
  }
  changes.sort((a, b) => b.time - a.time);
  const rows = changes.slice(0, 5).map((change) => el("a",
    { class: "row activity-row", href: `/doll.html?doll=${change.dollId}` },
    el("span", { class: "time" }, clockTime(change.time)),
    el("span", { class: change.alert ? "alert" : "" }, el("b", {}, `Doll ${change.dollId}`), change.text)));
  if (rows.length === 0) {
    rows.push(emptyNote("No doll activity in the last hour."));
  }
  byId("activity-rows").replaceChildren(...rows);
}

// ---- Scores ----

// Score trend: Today = one point per reading session on the class clock, Past = one point per class day.
function drawTrend(scores) {
  const box = byId("trend-chart");
  if (view === "today") {
    const series = DOLL_IDS.map((dollId) => ({
      name: `Doll ${dollId}`,
      color: DOLL_COLOR[dollId],
      points: sessionsOf(ofDoll(scores, dollId)).map((session) => ({
        x: session.start,
        y: session.avg,
        title: `Doll ${dollId} · ${clockTime(session.start)}–${clockTime(session.end)} · `
          + `${percent(session.avg)} · ${session.count} tries`,
      })),
    }));
    // The class started with the first session (Infinity when there is none).
    const start = Math.min(...series.flatMap((line) => line.points.map((point) => point.x)));
    if (!Number.isFinite(start)) {
      setText("trend-note", "Session average");
      box.replaceChildren(emptyNote("No reading scores in this class yet."));
      return;
    }
    setText("trend-note", `Session average · class started ${clockTime(start)}`);
    box.replaceChildren(trendBars(DOLL_IDS.map((dollId) => ({
      dollId: dollId,
      items: sessionsOf(ofDoll(scores, dollId)).map((session) => ({
        avg: session.avg,
        label: clockTime(session.start),
        title: `Doll ${dollId} · ${clockTime(session.start)}–${clockTime(session.end)} · `
          + `${percent(session.avg)} · ${session.count} tries`,
      })),
    })), "session"));
  } else {
    const days = classesOf(scores);
    setText("trend-note", `Class average per day · ${days.length} classes`);
    box.replaceChildren(scores.length === 0 ? emptyNote("No saved classes yet.") : trendBars(DOLL_IDS.map((dollId) => ({
      dollId: dollId,
      items: classesOf(ofDoll(scores, dollId)).map((entry) => ({
        avg: entry.avg,
        label: shortDay(entry.day),
        title: `Doll ${dollId} · ${shortDay(entry.day)} · ${percent(entry.avg)} · ${entry.sessions} sessions`,
      })),
    })), "class"));
  }
}

// One row per doll: a bar per session (Today) or per class day (Past), in order and equal widths,
// as tall as its average and coloured by height like the doll page; the latest score and its
// change since the first on the right. lanes = [{dollId, items: [{avg, label, title}]}].
const TREND_LANE_H = 95;
const TREND_BAR_MAX_W = 34;

function trendBars(lanes, unit) {
  const height = 22 + lanes.length * (TREND_LANE_H + 22);
  const chart = svgPart("svg", { class: "chart", viewBox: `0 0 640 ${height}`, role: "img",
    "aria-label": "Average score of each reading session today, one row per doll." });
  lanes.forEach((lane, i) => drawTrendLane(chart, lane, 12 + i * (TREND_LANE_H + 22), unit));
  return chart;
}

function drawTrendLane(chart, lane, top, unit) {
  const [left, right] = [70, 545];
  const base = top + TREND_LANE_H;
  const scoreY = (score) => base - score / 100 * (TREND_LANE_H - 16);
  const id = `trend-fill-${lane.dollId}`;
  chart.append(scoreGradient(scoreY, id),
    svgText(left - 10, top + 14, `Doll ${lane.dollId}`, { "font-size": 12, "font-weight": 700,
                                                                       fill: "var(--jp-black)", "text-anchor": "end" }),
    svgText(left - 10, scoreY(SCORE_PRACTISE) + 3, `pass ${SCORE_PRACTISE}%`,
            { "font-size": 9, fill: "var(--jp-red)", "text-anchor": "end" }),
    svgPart("line", { x1: left, y1: scoreY(SCORE_PRACTISE), x2: right, y2: scoreY(SCORE_PRACTISE),
                      stroke: "var(--jp-red)", "stroke-dasharray": "4 3", "stroke-opacity": 0.6 }),
    svgPart("line", { x1: left, y1: base, x2: right, y2: base, stroke: "var(--jp-grey-soft)" }));
  if (lane.items.length === 0) {
    chart.append(svgText((left + right) / 2, top + TREND_LANE_H / 2, "No readings yet",
                         { "text-anchor": "middle", "font-size": 11 }));
    return;
  }
  const slot = (right - left) / Math.max(lane.items.length, 6);
  const width = Math.min(TREND_BAR_MAX_W, slot * 0.7);
  const labelEvery = Math.ceil(lane.items.length / 8);
  lane.items.forEach((item, i) => {
    const x = left + slot * i + (slot - width) / 2;
    const y = scoreY(item.avg);
    chart.append(
      svgPart("rect", { x: x, y: y, width: width, height: Math.max(base - y, 1), fill: `url(#${id})`,
                        "fill-opacity": 0.55 }, svgPart("title", {}, item.title)),
      svgPart("line", { x1: x, y1: y, x2: x + width, y2: y, stroke: band(item.avg).color, "stroke-width": 2 }),
      svgText(x + width / 2, y - 5, percent(item.avg), { "font-size": 10, "font-weight": 700,
                                                         fill: "var(--jp-grey)", "text-anchor": "middle" }));
    if (i % labelEvery === 0) {
      chart.append(svgText(x + width / 2, base + 13, item.label, { "font-size": 9.5, "text-anchor": "middle" }));
    }
  });
  drawTrendLatest(chart, lane.items, top, unit);
}

// The right edge: the latest session's (or class's) score, and how far it moved from the first.
function drawTrendLatest(chart, items, top, unit) {
  const latest = items[items.length - 1];
  const change = Math.round(latest.avg) - Math.round(items[0].avg);  // matches the rounded bar labels
  chart.append(
    svgText(560, top + 34, percent(latest.avg), { "font-size": 22, "font-weight": 700, fill: band(latest.avg).color }),
    svgText(560, top + 52, `latest ${unit}`, { "font-size": 9.5 }));
  if (items.length > 1) {
    chart.append(svgText(560, top + 68, `${changeText(change)} since first`,
                         { "font-size": 10, "font-weight": 700, fill: change >= 0 ? "var(--jp-ok)" : "var(--jp-red)" }));
  }
}

// Improved: latest session (or class) minus the first, averaged over the dolls that have two or more.
function drawImproved(scores) {
  const today = view === "today";
  setText("improved-label", today ? "Improved today" : "Improved overall");
  const changes = [];
  for (const dollId of DOLL_IDS) {
    const steps = today ? sessionsOf(ofDoll(scores, dollId)) : classesOf(ofDoll(scores, dollId));
    if (steps.length > 1) {
      changes.push(steps[steps.length - 1].avg - steps[0].avg);
    }
  }
  const number = byId("improved");
  if (changes.length === 0) {
    number.textContent = "—";
    number.style.color = "var(--jp-grey-soft)";
    setText("improved-text", today ? "needs 2 sessions on a doll" : "needs 2 saved classes");
    return;
  }
  const change = mean(changes, (value) => value);
  number.textContent = `${change >= 0 ? "+" : "−"}${Math.abs(Math.round(change))}`;
  number.style.color = change >= 0 ? "var(--jp-ok)" : "var(--jp-red)";
  setText("improved-text", today ? "pts overall today · first → latest session"
    : "pts all time · first → latest class");
}

function drawClassScore(scores) {
  const big = byId("class-score");
  const classScore = average(scores);
  if (classScore === null) {
    big.textContent = "—";
    big.style.color = "var(--jp-grey-soft)";
    setText("class-score-text", "No scores yet");
    return;
  }
  big.textContent = percent(classScore);
  big.style.color = band(classScore).color;
  const perDoll = DOLL_IDS.map((dollId) => {
    const value = average(ofDoll(scores, dollId));
    return `Doll ${dollId} · ${value === null ? "—" : percent(value)}`;
  });
  setText("class-score-text", `Class score · ${band(classScore).name} · ${perDoll.join(" | ")}`);
}

// Past: one row per class day, newest first: date, sessions, tries, average, change, weakest sound.
function drawClassHistory(scores) {
  const classes = classesOf(scores);
  const rows = classes.map((entry, index) => {
    const change = el("span", { class: "right change" });
    if (index > 0) {
      const difference = entry.avg - classes[index - 1].avg;
      change.textContent = changeText(difference);
      change.style.color = difference >= 0 ? "var(--jp-ok)" : "var(--jp-red)";
    }
    const weakest = soundsOf(entry.lines)[0];
    const weakText = weakest === undefined ? "" : `Weakest sound /${weakest.ipa}/ ${percent(weakest.avg)}`;
    return el("div", { class: "class-row" },
      el("b", {}, shortDay(entry.day)),
      el("span", { class: "muted" }, `${entry.sessions} sessions · ${entry.count} tries`),
      el("b", { class: "right", style: `color:${band(entry.avg).color}` }, percent(entry.avg)),
      change,
      el("span", { class: "under" }, weakText));
  });
  byId("history-rows").replaceChildren(...(rows.length > 0 ? rows.reverse()
    : [emptyNote("No saved classes yet.")]));
}

// Past: light and teacher distance against each session's score.
// Does the room change the score? The sessions are sorted by the room value and cut into three
// equal groups (so it works for any sensor's range); each group shows its average score.
function drawRoomPast(scores, room) {
  const sessions = DOLL_IDS.flatMap((dollId) => sessionsOf(ofDoll(scores, dollId)));
  const light = thirdsOf(sessions, ["Darker", "Middle", "Brighter"], "lx",
                         (session) => roomDuring(room, session, "lux"));
  const teacher = thirdsOf(sessions, ["Nearer", "Middle", "Further"], "cm",
                           (session) => roomDuring(room, session, "distance_cm"));
  byId("light-scatter").replaceChildren(levelBars(light, "Average session score, darkest third to brightest third."));
  setText("light-link", levelVerdict(light));
  byId("teacher-scatter").replaceChildren(levelBars(teacher, "Average session score, teacher nearest third to furthest."));
  setText("teacher-link", levelVerdict(teacher));
}

// [{name, note, avg, count}]: three groups of sessions, low to high value, with their value range.
// Empty when there are fewer than 3 sessions with a room value.
function thirdsOf(sessions, names, unit, valueOf) {
  const measured = sessions.map((session) => ({ value: valueOf(session), avg: session.avg }))
    .filter((item) => item.value !== null).sort((a, b) => a.value - b.value);
  if (measured.length < 3) {
    return [];
  }
  return names.map((name, i) => {
    const group = measured.slice(Math.round(i * measured.length / 3), Math.round((i + 1) * measured.length / 3));
    const [low, high] = [Math.round(group[0].value), Math.round(group[group.length - 1].value)];
    return { name: name, note: low === high ? `${low} ${unit}` : `${low}–${high} ${unit}`, count: group.length,
             avg: mean(group, (item) => item.avg) };
  });
}

// One row per level: name, a bar as long as its average score, the score and the session count.
function levelBars(levels, description) {
  const [left, right, rowH] = [92, 250, 34];
  const xOf = (score) => left + score / 100 * (right - left);
  const height = levels.length * rowH + 8;
  const chart = svgPart("svg", { class: "scatter", viewBox: `0 0 310 ${height}`, role: "img", "aria-label": description });
  chart.append(svgPart("line", { x1: xOf(SCORE_PRACTISE), y1: 0, x2: xOf(SCORE_PRACTISE), y2: height - 4,
                                 stroke: "var(--jp-red)", "stroke-dasharray": "3 3", "stroke-opacity": 0.6 }));
  levels.forEach((level, i) => {
    const y = 4 + i * rowH;
    chart.append(
      svgText(0, y + 13, level.name, { "font-size": 13, "font-weight": 700, fill: "var(--jp-black)" }),
      svgText(0, y + 26, level.note, { "font-size": 10 }),
      svgPart("rect", { x: left, y: y + 6, width: right - left, height: 12, rx: 6, fill: "var(--jp-line)",
                        "fill-opacity": 0.5 }));
    if (level.avg === null) {
      chart.append(svgText(right + 6, y + 16, "none", { "font-size": 11 }));
      return;
    }
    chart.append(
      svgPart("rect", { x: left, y: y + 6, width: Math.max(xOf(level.avg) - left, 2), height: 12, rx: 6,
                        fill: band(level.avg).color }, svgPart("title", {}, `${level.name} · ${percent(level.avg)} · `
                        + `${level.count} session${level.count > 1 ? "s" : ""}`)),
      svgText(right + 6, y + 17, percent(level.avg), { "font-size": 13, "font-weight": 700, fill: band(level.avg).color }),
      svgText(310, y + 17, `×${level.count}`, { "font-size": 11, "text-anchor": "end" }));
  });
  return chart;
}

// One plain sentence: the best group, or what is missing to compare.
function levelVerdict(levels) {
  const known = levels.filter((level) => level.avg !== null);
  if (known.length < 2) {
    return "Needs 3+ sessions with room data to compare";
  }
  const best = known.reduce((a, b) => (b.avg > a.avg ? b : a));
  const worst = known.reduce((a, b) => (b.avg < a.avg ? b : a));
  if (best.avg - worst.avg < 5) {
    return "No clear difference between the groups";
  }
  return `Best: ${best.name} (${percent(best.avg)}) · lowest: ${worst.name} (${percent(worst.avg)})`;
}

// Average of one room value during a session (null when the nest sent none then).
function roomDuring(room, session, key) {
  const values = room.filter((line) => line[key] !== null
    && line.recorded_at >= session.start && line.recorded_at <= session.end + 60);
  return values.length === 0 ? null : mean(values, (line) => line[key]);
}

function drawScores(data) {
  const scores = data.scores;
  drawTrend(scores);
  drawImproved(scores);
  drawClassScore(scores);
  if (view === "past") {
    drawClassHistory(scores);
    drawRoomPast(scores, data.room);
  }
  setText("sounds-note", view === "today" ? "Class average · weakest first"
    : "All classes · ▲▼ = latest vs first class");
  byId("sound-rows").replaceChildren(...soundRows(soundsOf(scores), 8));
  byId("word-rows").replaceChildren(...wordRows(wordsOf(scores), 8));
}

// ---- Start ----

watchNodes((nodes) => {
  drawRoom(nodes[0]);
  drawDolls(nodes);
}, () => {
  setText("light-seen", "Not current");
  document.querySelector(".light-gauge").setAttribute("aria-label", "Light gauge: not current");
  // Without the cloud no doll's state is known, so never show OK.
  for (const chip of document.querySelectorAll("#doll-rows .state")) {
    setChip(chip, "No server", "var(--jp-grey-soft)", "dashed");
  }
});

repeat(10000, async () => {
  const history = await getJson("/api/dashboard/history?minutes=60");
  drawModes(history);
  drawActivity(history);
});

watchScores(drawScores);
