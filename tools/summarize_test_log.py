"""Summarize existing doll/nest serial logs. No board writes or third-party packages.

Run: python tools/summarize_test_log.py build/doll.log
Keep one board per log. Prefixes from the PlatformIO time filter are allowed.
"""
import argparse
from collections import defaultdict
from pathlib import Path
from statistics import mean


def read_log(lines, board="doll"):
    nodes = defaultdict(lambda: {"readings": [], "runs": [], "boots": 0, "gaps": 0})
    seen = set()
    for number, line in enumerate(lines, 1):
        marker = line.find("CSV,")
        if marker < 0:
            continue
        fields = line[marker:].strip().split(",")
        kind = fields[1]
        if kind not in ("boot", "beat", "reading"):
            continue
        try:
            node = int(fields[2])
            if node not in (0, 1, 2):
                raise ValueError("unknown node")
            if kind == "reading" and board == "nest":
                if len(fields) != 15:
                    raise ValueError("wrong nest reading field count")
                continue
            data = nodes[node]
            if kind == "boot":
                if len(fields) != (6 if node == 0 else 5):
                    raise ValueError("wrong boot field count")
                data["boots"] += 1
                data["runs"].append([])
                seen = {key for key in seen if key[0] != node}
            elif kind == "beat":
                if len(fields) != (9 if node == 0 else 8):
                    raise ValueError("wrong beat field count")
                uptime = int(fields[3])
                if uptime < 0:
                    raise ValueError("negative uptime")
                if not data["runs"]:
                    data["runs"].append([])
                run = data["runs"][-1]
                if run and uptime < run[-1]:
                    # Reset or timer wrap: neither proves continuity across this boundary.
                    run = []
                    data["runs"].append(run)
                    seen = {key for key in seen if key[0] != node}
                if run and uptime - run[-1] > 90:
                    data["gaps"] += 1
                run.append(uptime)
            elif node != 0:
                # Nest CSV,reading has a DIFFERENT layout; it is intentionally not parsed here.
                if len(fields) != 12:
                    raise ValueError("wrong doll reading field count; for nest logs use --board nest")
                values = [int(value) for value in fields[3:]]
                attempt, held, chunks, tries, finish, grade, code, wrong, servo = values
                if min(values) < 0 or chunks > tries or code not in range(1, 9):
                    raise ValueError("invalid reading counters")
                key = (node, attempt)
                if key in seen:
                    raise ValueError("duplicate attempt; do not concatenate overlapping logs")
                seen.add(key)
                data["readings"].append({"chunks": chunks, "tries": tries, "code": code,
                                         "latency_ms": finish + grade})
        except (ValueError, IndexError) as error:
            raise ValueError(f"line {number}: {error}") from error
    if not nodes:
        raise ValueError("no supported CSV records found")
    return nodes


def summary(nodes):
    output = []
    for node, data in sorted(nodes.items()):
        output.append(f"Node {node}")
        readings = data["readings"]
        output.append(f"  Logged readings: {len(readings)}; boot records: {data['boots']}")
        codes = {code: sum(row["code"] == code for row in readings) for code in range(1, 9)}
        output.append("  Result codes: " + ", ".join(f"{code}={count}" for code, count in codes.items() if count))
        # 4 is an uncertain/failed result; 6 is the dark-room override, not an AI result.
        latency = [row["latency_ms"] for row in readings if row["code"] in (1, 2, 3)]
        if latency:
            output.append(f"  Release-to-result ms: n={len(latency)}, mean={mean(latency):.1f}, "
                          f"min={min(latency)}, max={max(latency)}")
            output.append(f"  Under 4000 ms: {sum(value < 4000 for value in latency)}/{len(latency)}")
        else:
            output.append("  Release-to-result ms: no completed AI results")
        chunks = sum(row["chunks"] for row in readings)
        tries = sum(row["tries"] for row in readings)
        if tries:
            output.append(f"  Acknowledged chunks / HTTP tries: {chunks}/{tries} = {100 * chunks / tries:.2f}%")
        else:
            output.append("  Acknowledged chunks / HTTP tries: no transmissions logged")
        beats = [value for run in data["runs"] for value in run]
        if beats:
            spans = [run[-1] - run[0] for run in data["runs"] if run]
            output.append(f"  Largest reported uptime: {max(beats)} s")
            output.append(f"  Longest first-to-last heartbeat span: {max(spans)} s; "
                          f"gaps over 90 s: {data['gaps']}")
        else:
            output.append("  Uptime: no heartbeat records")
    output.append("Timing is recording release to result, not sensor-to-dashboard or physical movement.")
    output.append("ACK ratio covers logged readings only; it is not radio packet delivery rate.")
    output.append("Heartbeat spans can contain gaps; serial logs alone cannot prove an uptime percentage.")
    return "\n".join(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--board", choices=("doll", "nest"), default="doll")
    args = parser.parse_args()
    try:
        with args.log.open(encoding="utf-8-sig", errors="replace") as source:
            result = summary(read_log(source, args.board))
    except (OSError, ValueError) as error:
        parser.exit(1, f"Cannot summarize: {error}\n")
    print(result)


if __name__ == "__main__":
    main()
