// Doll page (doll.html?doll=1 or ?doll=2).
// Live: mode, state, book and page, mode changes. Today: one timeline (mode, noise in Quiet Study,
// scores, help presses) and a summary. Past: this doll's saved classes.
// Scores (meter, words, sounds, did practising help) come from the AI.

// Noise lane, in dB. shortcut: placeholder bands until the doll microphone is calibrated (T09).
const NOISE_MIN_DB = 40;
const NOISE_MAX_DB = 90;
const NOISY_DB = 62;   // silent room measured 56-59 dB
const TOO_LOUD_DB = 70; // = the nest warning limit (peak 3162, quiet_study_logic.h)

let dollId = Number(new URLSearchParams(location.search).get("doll"));
if (!DOLL_IDS.includes(dollId)) {
  dollId = 1;  // a missing or wrong ?doll= shows Doll 1
}
document.title = `LUMPI · Doll ${dollId}`;
setText("doll-title", `Doll ${dollId}`);
byId("session-link").href = `/session.html?doll=${dollId}`;

// The last replies from the cloud: the timeline needs both.
let lastHistory = { nodes: { [dollId]: [] } };
let lastScores = [];  // this doll's score lines, of Today or Past

// ---- Live ----

function drawHeader(nodes) {
  const doll = nodes[dollId];
  setModeChip(byId("doll-mode"), doll);
  setStateChip(byId("doll-state"), doll);
  if (doll.status === "unknown") {
    setText("doll-info", "No message from this doll yet");
    return;
  }
  const parts = [];
  if (doll.needs_help) {
    parts.push(`Asked for help at ${clockTime(doll.help_at)}`);
  }
  parts.push(doll.values.uid ? `Book ${doll.values.uid}` : "No book");
  if (sent(doll.values.passage)) {
    parts.push(`page ${doll.values.passage}`);
  }
  parts.push(`last active ${clockTime(doll.last_seen)}`);
  setText("doll-info", parts.join(" · "));
}

// This doll's history points from today only (the history holds up to 3 hours).
function todayPoints() {
  const midnight = new Date().setHours(0, 0, 0, 0) / 1000;
  return sortedPoints(lastHistory, dollId).filter((point) => point.recorded_at >= midnight);
}

function drawModeChanges(points) {
  const lines = [];
  let previous = null;
  for (const point of points.filter((item) => item.event_type !== "help" && item.event_type !== "noise")) {
    const mode = modeOf(point.activity);
    if (previous !== null && mode !== previous) {
      const change = ` ${MODES[previous].name} → ${MODES[mode].name}`;
      lines.push(el("span", {}, el("b", {}, clockTime(point.recorded_at)), change));
    }
    previous = mode;
  }
  if (lines.length === 0) {
    lines.push(emptyNote(previous === null ? "No messages from this doll today."
      : `${MODES[previous].name} the whole time.`));
  }
  byId("mode-changes").replaceChildren(...lines.reverse().slice(0, 8));
}

// ---- Today: one timeline ----

// The cloud keeps 3 hours of mode, noise and help messages for this page (a whole day would be
// thousands of rows every 10 s), so the timeline shows the same 3 hours.
const TIMELINE_S = 3 * 60 * 60;
// Text over dots stays readable: a white outline is painted under each letter.
const HALO = { stroke: "var(--jp-white)", "stroke-width": 3, "paint-order": "stroke" };

// The chart zooms to where something happened (not idle), with a thin margin either side, so a
// short lesson fills the width. It ends at "now" only while the doll is still busy.
const ZOOM_PAD_SHARE = 0.03;  // margin = 3% of the busy stretch ...
const ZOOM_PAD_MIN_S = 10;    // ... but at least 10 s
const STILL_NOW_S = 60;
// Time is cut into equal slots, like btop's columns: about 70 across the chart, each 30 s, 1, 2,
// 5 or 10 minutes. Noise and score both use them, so every bar is the same width and gap.
const SLOT_CHOICES_S = [30, 60, 120, 300, 600];
const SLOTS_ACROSS = 70;

function slotSize(start, stop) {
  const want = (stop - start) / SLOTS_ACROSS;
  return SLOT_CHOICES_S.find((choice) => choice >= want) ?? SLOT_CHOICES_S[SLOT_CHOICES_S.length - 1];
}

function slotOf(time, slot) {
  return Math.floor(time / slot) * slot;
}

function activityRange(points, scores, end) {
  const busy = points.filter((point) => point.event_type === "help" || point.event_type === "noise"
    || modeOf(point.activity) !== "idle").map((point) => point.recorded_at)
    .concat(scores.map((line) => line.recorded_at));
  if (busy.length === 0) {
    return null;
  }
  const [first, last] = [Math.min(...busy), Math.max(...busy)];
  const pad = Math.max(ZOOM_PAD_MIN_S, (last - first) * ZOOM_PAD_SHARE);
  return [first - pad, end - last < STILL_NOW_S ? end : last + pad];
}

// Noise reports per slot: one step each, as tall as that slot's loudest report.
function noisePerSlot(noise, slot) {
  return groupBy(noise, (point) => slotOf(point.recorded_at, slot)).map((group) => {
    const times = group.items.map((point) => point.recorded_at);
    return {
      start: group.key,
      from: Math.min(...times),                                 // the step covers only the reports' own
      to: Math.min(Math.max(...times) + 10, group.key + slot),  // time, so it never leaves Quiet Study
      loudest: Math.max(...group.items.map((point) => point.data.db)),
      count: group.items.length,
    };
  });
}

// Reading tries per slot: one bar each, as tall as the average score of the tries in it.
function scoresPerSlot(lines, slot) {
  return groupBy(lines, (line) => slotOf(line.recorded_at, slot)).map((group) => ({
    start: group.key,
    avg: average(group.items),
    tries: group.items,
  }));
}

// Minutes with reports back to back become one run; a pause of more than 30 s (Reading, say)
// starts a new run, so the line never crosses time when nothing was measured.
const NOISE_GAP_S = 30;

function slotRuns(slots) {
  const runs = [];
  for (const item of slots.sort((a, b) => a.start - b.start)) {
    const run = runs[runs.length - 1];
    if (run !== undefined && item.from - run[run.length - 1].to <= NOISE_GAP_S) {
      run.push(item);
    } else {
      runs.push([item]);
    }
  }
  return runs;
}

// The noise colours by height, painted in chart units so each level keeps its colour.
function noiseGradient(noiseY) {
  const stop = (db, color) => svgPart("stop", { offset: db === NOISE_MAX_DB ? 0 : 1 - (db - NOISE_MIN_DB)
    / (NOISE_MAX_DB - NOISE_MIN_DB), "stop-color": color });
  return svgPart("defs", {}, svgPart("linearGradient", { id: "noise-fill", gradientUnits: "userSpaceOnUse",
    x1: 0, x2: 0, y1: noiseY(NOISE_MAX_DB), y2: noiseY(NOISE_MIN_DB) },
    stop(NOISE_MAX_DB, "var(--jp-red)"), stop(TOO_LOUD_DB, "var(--jp-red)"), stop(NOISY_DB, "var(--jp-warn)"),
    stop(NOISE_MIN_DB, "var(--jp-grey-soft)")));
}

// The score colours by height, like the noise: red under 60, amber to 85, green above.
function scoreGradient(scoreY) {
  const stop = (score, color) => svgPart("stop", { offset: 1 - score / 100, "stop-color": color });
  return svgPart("defs", {}, svgPart("linearGradient", { id: "score-fill", gradientUnits: "userSpaceOnUse",
    x1: 0, x2: 0, y1: scoreY(100), y2: scoreY(0) },
    stop(100, "var(--jp-ok)"), stop(SCORE_GOOD, "var(--jp-ok)"), stop(SCORE_PRACTISE, "var(--jp-warn)"),
    stop(SCORE_PRACTISE - 15, "var(--jp-red)"), stop(0, "var(--jp-red)")));
}

// Labels closer than this to one already drawn are skipped (the dot or line stays).
function farFromAll(placed, x, y, minX, minY) {
  return placed.every((spot) => Math.abs(spot.x - x) >= minX || Math.abs(spot.y - y) >= minY);
}

// Lanes from top to bottom: mode blocks, noise reports (Quiet Study only), each reading try's
// score, and red dashed lines where the child pressed help.
function drawTimeline() {
  const box = byId("timeline");
  const points = todayPoints();
  const end = Date.now() / 1000;
  const windowStart = end - TIMELINE_S;
  const recentScores = lastScores.filter((line) => line.recorded_at >= windowStart);
  const recentPoints = points.filter((point) => point.recorded_at >= windowStart);
  const range = activityRange(recentPoints, recentScores, end);
  if (range === null) {
    box.replaceChildren(emptyNote("Nothing happened on this doll in the last 3 hours."));
    return;
  }
  const [start, stop] = range;
  const slot = slotSize(start, stop);

  const [left, right] = [70, 625];
  const xOf = (time) => left + (time - start) / (stop - start) * (right - left);
  const noiseY = (db) => {
    const clamped = Math.min(Math.max(db, NOISE_MIN_DB), NOISE_MAX_DB);
    return 146 - (clamped - NOISE_MIN_DB) / (NOISE_MAX_DB - NOISE_MIN_DB) * 80;
  };
  const scoreY = (score) => 226 - score / 100 * 60;
  // A line or band across the whole width.
  const across = (y, stroke, more = {}) => {
    return svgPart("line", { x1: left, y1: y, x2: right, y2: y, stroke: stroke, ...more });
  };
  const description = "Today's timeline for this doll: mode, noise in Quiet Study, reading scores "
    + "and help presses.";
  const chart = svgPart("svg", { class: "chart", viewBox: "0 0 640 262", role: "img",
                                 "aria-label": description });
  const segments = modeSegments(recentPoints.filter((point) => point.recorded_at >= start), start, stop);

  // Quiet Study shading across every lane.
  for (const segment of segments.filter((item) => item.mode === "quiet")) {
    chart.append(svgPart("rect", { x: xOf(segment.from), y: 16, width: xOf(segment.to) - xOf(segment.from),
                                   height: 214, fill: "var(--lm-purple)", "fill-opacity": 0.08 }));
  }

  // Lane names, noise bands and the Practise line. Their labels are drawn last, over the dots.
  const lane = { "font-size": 11, "text-anchor": "end" };
  chart.append(
    svgText(left - 8, 39, "Mode", lane),
    svgText(left - 8, 140, "Noise", lane),
    svgText(left - 8, 218, "Score", lane),
    across(noiseY(TOO_LOUD_DB), "var(--jp-red)", { "stroke-dasharray": "2 3", "stroke-opacity": 0.6 }),
    across(noiseY(NOISY_DB), "var(--jp-warn)", { "stroke-dasharray": "2 3", "stroke-opacity": 0.6 }),
    across(noiseY(NOISE_MIN_DB), "var(--jp-line)"),
    across(scoreY(SCORE_PRACTISE), "var(--jp-red)", { "stroke-dasharray": "4 3" }),
    across(scoreY(0), "var(--jp-grey-soft)"));
  // Limits as small marks in the left margin, where no bar or dot can cover them.
  const mark = (y, text, color) => svgText(left - 8, y + 3, text, { "font-size": 9, fill: color, "text-anchor": "end" });
  const laneLabels = [
    mark(noiseY(TOO_LOUD_DB), `loud ${TOO_LOUD_DB}`, "var(--jp-red)"),
    mark(noiseY(NOISY_DB), `noisy ${NOISY_DB}`, "var(--jp-warn)"),
    mark(scoreY(SCORE_PRACTISE), `pass ${SCORE_PRACTISE}%`, "var(--jp-red)")];

  // Help presses: drawn first, so blocks and dots stay on top of the line.
  // Presses close together share one label: "⚑ Help 01:22 ×3".
  const helps = recentPoints.filter((item) => item.event_type === "help" && item.recorded_at >= start);
  const helpGroups = [];
  for (const point of helps) {
    const x = xOf(point.recorded_at);
    const group = helpGroups[helpGroups.length - 1];
    if (group !== undefined && x - group.x < 70) {
      group.count += 1;
    } else {
      helpGroups.push({ x: x, time: point.recorded_at, count: 1 });
    }
    chart.append(svgPart("line", { x1: x, y1: 14, x2: x, y2: 230, stroke: "var(--jp-red)", "stroke-width": 1.5,
                                   "stroke-dasharray": "4 3", "stroke-opacity": 0.8 }));
  }
  for (const group of helpGroups) {
    const label = `⚑ Help ${clockTime(group.time)}` + (group.count > 1 ? ` ×${group.count}` : "");
    const anchor = group.x > right - 60 ? "end" : group.x < left + 40 ? "start" : "middle";
    chart.append(svgText(group.x, 11, label, { "font-size": 10.5, "font-weight": 700, fill: "var(--jp-red)",
                                               "text-anchor": anchor }));
  }

  // Mode blocks, named when wide enough.
  for (const segment of segments.filter((item) => item.mode !== null)) {
    const mode = MODES[segment.mode];
    const x = xOf(segment.from);
    const width = xOf(segment.to) - x;
    const tooltip = `${mode.name} ${clockTime(segment.from)}–${clockTime(segment.to)}`;
    const block = { x: x, y: 26, width: Math.max(width - 1, 0.5), height: 20, rx: 3, fill: mode.color };
    chart.append(svgPart("rect", block, svgPart("title", {}, tooltip)));
    if (width > 50) {
      const color = segment.mode === "idle" ? "var(--jp-grey)" : "var(--jp-white)";
      chart.append(svgText(x + width / 2, 40, mode.short,
                           { "font-size": 10.5, fill: color, "text-anchor": "middle" }));
    }
  }

  // Noise: a filled area like btop, one point per minute (its loudest report). Colour fades
  // from grey (quiet) through amber (noisy) to red (too loud). A minute with no report breaks it.
  const noise = recentPoints.filter((point) => point.event_type === "noise" && point.recorded_at >= start);
  chart.append(noiseGradient(noiseY));
  const base = noiseY(NOISE_MIN_DB);
  const noiseSlots = noisePerSlot(noise, slot);
  for (const run of slotRuns(noiseSlots)) {
    // Each minute is a flat step across its own width, so a lone minute is still visible.
    const tops = run.flatMap((item) => [item.from, item.to]
      .map((time) => `${xOf(time).toFixed(1)},${noiseY(item.loudest).toFixed(1)}`));
    const first = xOf(run[0].from).toFixed(1);
    const last = xOf(run[run.length - 1].to).toFixed(1);
    chart.append(
      svgPart("path", { d: `M${first},${base} L${tops.join(" L")} L${last},${base} Z`,
                        fill: "url(#noise-fill)", "fill-opacity": 0.55 }),
      svgPart("polyline", { points: tops.join(" "), fill: "none", stroke: "url(#noise-fill)", "stroke-width": 2,
                            "stroke-linejoin": "round" }));
  }
  for (const item of noiseSlots) {  // invisible hover targets, one per slot
    const tooltip = `${clockTime(item.start)} · loudest ${Math.round(item.loudest)} dB · `
      + `${item.count} report${item.count > 1 ? "s" : ""}`;
    chart.append(svgPart("rect", { x: xOf(item.start), y: noiseY(NOISE_MAX_DB), width: xOf(item.start + slot) - xOf(item.start),
                                   height: base - noiseY(NOISE_MAX_DB), fill: "transparent" }, svgPart("title", {}, tooltip)));
  }
  chart.append(svgText(left, 61, `${noise.length} noise reports in Quiet Study`, { "font-size": 10.5,
    fill: noise.length > 0 ? "var(--jp-red)" : "var(--jp-grey)", "font-weight": 700, ...HALO }));

  // Scores: one bar per slot (the average of its tries), the session average over each session.
  chart.append(scoreGradient(scoreY));
  const columns = scoresPerSlot(recentScores, slot);
  const gap = 2;
  for (const column of columns) {
    const x = xOf(column.start) + gap / 2;
    const width = Math.max(1.5, xOf(column.start + slot) - xOf(column.start) - gap);
    const top = scoreY(column.avg);
    const tries = column.tries.map((line) => `${clockTime(line.recorded_at)} try ${line.attempt} · ${percent(line.score)}`);
    chart.append(
      svgPart("rect", { x: x, y: top, width: width, height: Math.max(scoreY(0) - top, 1),
                        fill: "url(#score-fill)", "fill-opacity": 0.55 }, svgPart("title", {}, tries.join("\n"))),
      svgPart("line", { x1: x, y1: top, x2: x + width, y2: top, stroke: band(column.avg).color, "stroke-width": 2 }));
  }
  const scoreLabels = [];
  const placed = [];
  for (const session of sessionsOf(recentScores)) {
    const slots = new Set(session.lines.map((line) => slotOf(line.recorded_at, slot)));
    const own = columns.filter((column) => slots.has(column.start));
    const lastX = xOf(Math.max(...own.map((column) => column.start)) + slot / 2);
    const labelY = scoreY(Math.max(...own.map((column) => column.avg))) - 5;
    if (farFromAll(placed, lastX, labelY, 30, 12)) {
      placed.push({ x: lastX, y: labelY });
      const anchor = lastX > right - 20 ? "end" : lastX < left + 20 ? "start" : "middle";
      scoreLabels.push(svgText(lastX, labelY, percent(session.avg),
        { "font-weight": 700, fill: band(session.avg).color, "text-anchor": anchor, ...HALO }));
    }
  }
  chart.append(...laneLabels, ...scoreLabels);

  // Time axis: 4 ticks, the last one "now".
  for (let i = 0; i <= 3; i++) {
    const time = start + (stop - start) * i / 3;
    const x = xOf(time);
    chart.append(svgPart("line", { x1: x, y1: 230, x2: x, y2: 234, stroke: "var(--jp-grey-soft)" }),
      svgText(x, 248, i === 3 && stop === end ? "now" : clockTime(time),
              { "text-anchor": ["start", "middle", "middle", "end"][i] }));
  }
  box.replaceChildren(chart);
}

// ---- Summary and scores ----

function drawSummary() {
  const avg = average(lastScores);
  const avgCell = avg === null ? statCell("Avg score", "—")
    : statCell("Avg score", percent(avg), band(avg).color);
  if (view === "today") {
    const points = todayPoints();
    const end = Date.now() / 1000;
    const segments = modeSegments(points, points.length > 0 ? points[0].recorded_at : end, end);
    const minutes = (mode) => minutesText(segments.filter((segment) => segment.mode === mode)
      .reduce((sum, segment) => sum + segment.to - segment.from, 0));
    setText("summary-title", "Today at a glance");
    byId("summary").replaceChildren(
      statCell("Reading", minutes("reading")),
      statCell("Quiet Study", minutes("quiet")),
      statCell("Sessions", String(sessionsOf(lastScores).length)),
      statCell("Tries", String(lastScores.length)),
      avgCell,
      statCell("Help presses", String(points.filter((point) => point.event_type === "help").length)));
  } else {
    const classes = classesOf(lastScores);
    const sounds = soundsOf(lastScores);
    const change = classes.length > 1 ? changeText(classes[classes.length - 1].avg - classes[0].avg) : "—";
    setText("summary-title", "All classes at a glance");
    byId("summary").replaceChildren(
      statCell("Classes", String(classes.length)),
      statCell("Sessions", String(classes.reduce((sum, entry) => sum + entry.sessions, 0))),
      statCell("Tries", String(lastScores.length)),
      avgCell,
      statCell("First → latest", change),
      statCell("Weakest sound", sounds.length === 0 ? "—" : `/${sounds[0].ipa}/`));
  }
}

// The meter shows the latest session (Today) or class (Past); the timeline card shows Today's
// timeline or a chart of the past classes.
function drawLatest() {
  const today = view === "today";
  const steps = today ? sessionsOf(lastScores) : classesOf(lastScores);
  const latest = steps[steps.length - 1];
  setText("timeline-title", today ? "Last 3 hours: mode, noise and score" : "Past classes: score per class");
  setText("timeline-note", today ? "Shaded = Quiet Study · noise is only measured there"
    : `${steps.length} classes`);
  if (today) {
    drawTimeline();
  } else if (steps.length === 0) {
    byId("timeline").replaceChildren(emptyNote("No saved classes yet."));
  } else {
    const points = steps.map((entry, index) => ({
      x: index,
      y: entry.avg,
      title: `${shortDay(entry.day)} · ${percent(entry.avg)} · ${entry.sessions} sessions`,
    }));
    const series = [{ name: `Doll ${dollId}`, color: DOLL_COLOR[dollId], points: points }];
    const days = steps.map((entry) => entry.day);
    byId("timeline").replaceChildren(dayChart(series, days, "Average score of each class day."));
  }

  byId("latest-gauge").replaceChildren(scoreGauge(latest === undefined ? null : latest.avg));
  if (latest === undefined) {
    setText("latest-label", today ? "Latest session" : "Latest class");
    setText("latest-text", today ? "No reading score yet today" : "No saved classes yet");
    return;
  }
  if (today) {
    const line = latest.lines[latest.lines.length - 1];
    const book = `book ${line.uid}, p.${line.passage}`;
    setText("latest-label", `Latest session · today ${clockTime(latest.start)} · ${book}`);
  } else {
    setText("latest-label", `Latest class · ${shortDay(latest.day)}`);
  }
  if (steps.length === 1) {
    setText("latest-text", `Reading score · ${latest.count} tries`);
  } else if (today) {
    const change = changeText(latest.avg - steps[steps.length - 2].avg);
    setText("latest-text", `Reading score · ${change} pts vs previous session`);
  } else {
    const change = changeText(latest.avg - steps[0].avg);
    setText("latest-text", `Reading score · ${change} pts since the first class`);
  }
}

// Did practising help: each word read 2+ times, first and latest read (score lines are oldest first).
// One row per word: "three   56% → 53%   ▼ 3 pts", then the sound to work on.
function drawPractice() {
  const words = groupBy(lastScores.flatMap((line) => line.words), (read) => read.word.toLowerCase())
    .filter((group) => group.items.length > 1)
    .map((group) => ({
      word: group.key,
      first: group.items[0].score,
      lastRead: group.items[group.items.length - 1],
      count: group.items.length,
    }))
    .sort((a, b) => a.lastRead.score - b.lastRead.score)
    .slice(0, 6);
  const rows = words.map((item) => {
    const last = item.lastRead.score;
    const change = last - item.first;
    const chipColor = change > 0 ? "var(--jp-ok)" : change < 0 ? "var(--jp-red)" : "var(--jp-grey-soft)";
    const stuck = last < SCORE_PRACTISE ? "Still stuck · " : "";
    const weak = weakSoundsText(soundsInWords([item.lastRead]));
    return el("div", { class: "practice-row" },
      el("span", { class: "word-name" }, item.word),
      el("span", { class: "scores" }, el("span", { class: "muted" }, percent(item.first)), " → ",
        el("b", { style: `color:${band(last).color}` }, percent(last))),
      el("span", { class: "change", style: `background:${chipColor}` },
        change === 0 ? "same" : `${changeText(change)} pts`),
      el("span", { class: "under" }, `${stuck}${weak} · ${item.count} reads`));
  });
  setText("practice-note", view === "today" ? "1st try today → latest" : "1st try ever → latest");
  byId("practice").replaceChildren(...(rows.length > 0 ? rows : [emptyNote("No word read twice yet.")]));
}

function drawScores(data) {
  lastScores = ofDoll(data.scores, dollId);
  drawLatest();
  drawSummary();
  setText("sounds-note", view === "today" ? "This doll today · weakest first"
    : "All classes · ▲▼ = latest vs first class");
  byId("sound-rows").replaceChildren(...soundRows(soundsOf(lastScores), 10));
  byId("word-rows").replaceChildren(...wordRows(wordsOf(lastScores), 8));
  drawPractice();
}

// ---- Start ----

watchNodes((nodes) => drawHeader(nodes), () => {
  setChip(byId("doll-state"), "No server", "var(--jp-grey-soft)", "dashed");
});

repeat(10000, async () => {
  lastHistory = await getJson("/api/dashboard/history?minutes=180");
  drawModeChanges(todayPoints());
  // both: the Today button is pressed AND today's scores have arrived (never past scores under "Today")
  if (view === "today" && document.body.dataset.view === "today") {
    drawTimeline();
    drawSummary();
  }
});

watchScores(drawScores);
