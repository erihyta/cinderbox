"""Reduce local score traces. Run from repo root after score_delivery.py."""
import argparse
import csv
import json
import re
from pathlib import Path
from statistics import median
from math import ceil

from score_delivery import MODES, PROFILES


def require(condition, message):
    if not condition:
        raise ValueError(message)


def board(rows):
    # Slot 15 is the real observer. The fake players are named starting at 1.
    return {15 if name == "Observer" else int(name.split()[1])-1: (int(score), int(kills), int(deaths))
            for name, score, kills, deaths, inside in rows if inside and name and score and kills and deaths}


def totals(rows):
    return tuple(map(sum, zip(*rows.values())))


def authority(folder):
    values = {i: (0, 0, 0) for i in range(16)}
    current = None
    for line in (folder / "server.log").read_text(encoding="utf8", errors="replace").splitlines():
        if line.startswith("authority,"):
            us, tick, slot, score, kills, deaths = map(int, line.split(",")[1:])
            if current and current[1] != tick:
                yield current[0], current[1], dict(values)
            current = (us, tick)
            values[slot] = (score, kills, deaths)
    if current:
        yield current[0], current[1], values


def drawn(log):
    for line in log.splitlines():
        if line.startswith("drawn,"):
            _, wall, mono, confirmed, repairs, raw = line.split(",", 5)
            rows = board(json.loads(raw))
            if len(rows) == 16:
                yield int(wall), int(mono), int(confirmed), int(repairs), rows


def script(folder, server, client, stats):
    table = folder.name.split("-")[-1] != "legacy"
    expected = 1 if table else 0
    require(stats["repairs"] == stats["mismatches"] == expected and not stats["failures"], folder)
    require(stats["operations"] == (10 if folder.name.endswith("shared") else 0), folder)
    # Check every authority change. A kill and a death must be committed
    # together, then Deathmatch observes combat.killed on the next tick.
    require(len(server) == 20 and client[-1][-1] == server[-1][-1], folder)
    for i in range(10):
        kill, award = server[i*2:i*2+2]
        require(totals(kill[-1]) == (i, i+1, i+1) and totals(award[-1]) == (i+1,)*3, folder)
        require(kill[1]+1 == award[1] and award[-1][0][0] == i+1, folder)

    shown = []
    for wall, mono, confirmed, repairs, rows in client:
        score = rows[0][0]
        if not shown or shown[-1][0] != score:
            shown.append((score, wall, mono, confirmed, repairs))
    seq = [x[0] for x in shown]
    normal = list(range(11))
    fault = normal[:7] + [777, 6] + normal[7:]
    require(seq == fault or (not table and seq == normal), (folder, seq))
    visible = None
    if seq == fault:
        bad, good = shown[7:9]
        require(bad[4] == 0 and good[4] == expected and good[1] < server[13][0], folder)
        visible = round((good[2] - bad[2])/1000, 3)
    measurements = dict(visibleMs=visible, pointsBeforeKills=0, splitAwards=0)
    # One award changes three fields across two different players. The
    # injected 777 is outside all ten transitions and checked separately.
    for n in range(1, 11):
        first = next(x for x in shown if x[0] == n)
        delay = (first[1] - server[2*n-1][0])/1000
        require(delay >= -1, (folder, n, delay))
        # Count the first draw matching every authoritative row, including
        # victim deaths. A fast point alone may leave the columns inconsistent.
        settled = next(x for x in client if x[-1] == server[2*n-1][-1])
        kill = next(x for x in client if x[-1][0][1] == n)
        death = next(x for x in client if x[-1][n][2] == 1)
        measurements["pointsBeforeKills"] += int(first[2] < kill[1])
        measurements["splitAwards"] += int(min(first[2], kill[1], death[1]) != settled[1])
        measurements[f"point{n}Ms"] = round(delay, 3)
        measurements[f"settled{n}Ms"] = round((settled[0] - server[2*n-1][0])/1000, 3)
    if folder.name.endswith(("-atomic", "-single", "-selective")):
        require(measurements["splitAwards"] == 0, folder)
        # No transient regressions either. The only permitted exception is
        # the intentional fault, during which all other fields must match.
        for *_, rows in client:
            score = rows[0][0]
            if score == 777:
                rows = {**rows, 0: (6, *rows[0][1:])}
                score = 6
            expected_board = server[2*score-1][-1] if score else {i: (0, 0, 0) for i in range(16)}
            require(rows == expected_board, (folder, rows))
    return measurements


def check_atomic_history(server, client, folder):
    # Authority records only ticks that changed. Scores reflect that tick,
    # combat columns reflect the previous step. Several kills can overlap,
    # and drawing can skip ticks, but displayed lists cannot go backwards.
    last = {i: (0, 0, 0) for i in range(16)}
    valid = [last]
    prior = 0
    for _, tick, rows in server:
        if tick > prior + 1:
            valid.append(last)
        valid.append({i: (rows[i][0], *last[i][1:]) for i in rows})
        last, prior = rows, tick
    valid.append(last)
    pos = 0
    for _, _, confirmed, _, rows in client:
        while pos < len(valid) and rows != valid[pos]:
            pos += 1
        require(pos < len(valid), (folder, "partial or stale HUD", confirmed))


def fights(server, client, log, target):
    # Count episodes rather than frames. Simultaneous row changes can
    # leave counts unequal over multiple distinct draws.
    require(all(totals(x[-1])[1] == totals(x[-1])[2] for x in server), "server kill/death skew")
    start = None
    durations = []
    # Compare the actual list, including row order and viewport flags.
    exact = any(json.loads(line.split(",", 5)[5]) == target
                for line in log.splitlines() if line.startswith("drawn,"))
    score_leads = False
    split_columns = False
    for _, mono, _, _, rows in client:
        score, kills, deaths = totals(rows)
        # This specific free-for-all workload has no penalties or round
        # resets. Detect points trailing kills and offsetting row errors too.
        split_columns |= any(s != k for s, k, _ in rows.values())
        score_leads |= score > kills
        if kills != deaths and start is None:
            start = mono
        elif kills == deaths and start is not None:
            durations.append((mono-start)/1000)
            start = None
    return dict(episodes=len(durations), endOpen=int(start is not None),
                maxSkewMs=max(durations, default=None), scoreLedKills=int(score_leads),
                splitColumns=int(split_columns), exactArchivedRows=int(exact))


def costs(folder, mode):
    log = (folder / "server.log").read_text(errors="replace")
    windows = [list(map(int, line.split(",")[1:])) for line in log.splitlines() if line.startswith("window,")]
    require(len(windows) == 2 and "invalid public integer" not in log, folder)
    start, end = windows
    require(len(start) == len(end) and len(end) in (5, 7), folder)
    ticks, sent, received, repair, _, *extra = [b-a for a, b in zip(start, end)]
    count = {"legacy": 0, "atomic": 52, "single": 52, "selective": 52}.get(mode, 20)
    require(start[4] == end[4] == count and ticks == 660 and sent > 0 and received > 0, folder)
    cpu = json.loads((folder / "cpu.json").read_text())
    require(abs(cpu["seconds"] - ticks / 60) < .25, folder)
    return dict(windowSeconds=round(cpu["seconds"], 4), sentBytes=sent, receivedBytes=received,
                repairBytes=repair, serverCpuMs=round(cpu["server"]*1000, 3),
                viewerCpuMs=round(cpu["client"]*1000, 3), **dict(zip(("requestBytes", "patches"), extra)))


def summarize(folder, target):
    scenario, profile, seed, mode = folder.name.split("-")
    server = list(authority(folder))
    log = (folder / "godot.log").read_text(encoding="utf8", errors="replace")
    client = list(drawn(log))
    stats = json.loads(next(line[13:] for line in log.splitlines() if line.startswith("score probe: ")))
    require(server and client and stats["welcomes"] == 1 and not stats["desyncs"] and not stats["failures"], folder)
    require("ERROR:" not in log and "instances were leaked" not in log, folder)
    join_tick = int(re.search(r"joined as slot 15 at tick (\d+) ", log)[1])
    require(scenario != "join" or join_tick == int(seed), folder)
    require(stats["checksums"] and len(board(stats["rows"])) == 16, folder)
    require((stats["checks"] > 0) == (mode != "legacy"), folder)
    require((stats["operations"] > 0) == (mode == "shared"), folder)
    base = dict(scenario=scenario, profile=profile, seed=seed, mode=mode, joinTick=join_tick, rttMs=stats["rtt_ms"])
    if scenario not in ("host", "join"):
        drops = int(re.findall(r"(\d+) dropped", (folder / "relay.log").read_text())[-1])
        require((drops > 0) == (PROFILES[profile][2] > 0), folder)
        base["dropsAtLastReport"] = drops
        if (folder / "cpu.json").exists():  # archived first experiment predates these counters
            base.update(costs(folder, mode))
            expected = (0, 0, 0)
            if scenario == "script" and mode != "legacy":
                # Encoded request, encoded reply and number of patches.
                if mode == "selective":
                    expected = (79, 23, 1)
                else:
                    expected = (5, 819 if mode in ("atomic", "single") else 307, 0)
            require(base["repairBytes"] == expected[1], folder)
            if "requestBytes" in base or mode == "selective":
                require((base.get("requestBytes"), base["repairBytes"], base.get("patches")) == expected, folder)
    base.update({k: stats[k] for k in ["checksums", "desyncs", "welcomes", "checks", "operations",
                                        "mismatches", "repairs", "failures"]})
    if scenario == "script":
        require(log.count("score fault at confirmed tick") == 1, folder)
        raw = re.search(r"raw counters (\d+) (\d+)", log)
        if raw or mode in ("single", "selective"):
            require(raw is not None, folder)
            kills, deaths = map(int, raw.groups())
            # In older modes remote state may still trail the sixth score.
            require((kills, deaths) == (0, 0) if mode in ("single", "selective") else kills > 0 and deaths == 1, folder)
            base.update(rawKills=kills, rawDeaths=deaths)
        require(board(stats["rows"]) == server[-1][-1], folder)
        base.update(script(folder, server, client, stats))
    else:
        require(stats["mismatches"] == stats["repairs"] == 0, folder)
        base.update(fights(server, client, log, target))
        if mode in ("atomic", "single", "selective"):
            check_atomic_history(server, client, folder)
            require(not (base["episodes"] or base["endOpen"] or base["splitColumns"]), folder)
    return base


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", type=Path, nargs="+")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--repeat", type=Path, action="append", default=[],
                        help="replace a whole matched block with a complete rerun, keeping original logs")
    args = parser.parse_args()
    with Path("docs/deathmatch-rendered.csv").open() as f:
        old = next(r for r in csv.DictReader(f) if (r["workload"], r["block"], r["mode"]) == ("live", "1", "legacy"))
    target = json.loads(old["scoreboard"])
    def sessions(root):
        return [p for p in sorted(root.iterdir()) if p.is_dir() and p.name != "viewer"]

    originals = [folder for root in args.runs for folder in sessions(root)]
    folders = {folder.name: folder for folder in originals}
    require(len(folders) == len(originals), "Duplicate session, use --repeat for a matched rerun")
    for root in args.repeat:
        replacements = {p.name: p for p in sessions(root)}
        blocks = {key.rsplit("-", 1)[0] for key in replacements}
        expected = {key for key in folders if key.rsplit("-", 1)[0] in blocks}
        require(replacements and replacements.keys() == expected, (root, "repeat all modes for each block"))
        folders.update(replacements)
    runs = [summarize(folder, target) for folder in folders.values()]
    require(runs, "No sessions found")
    with args.out.open("w", newline="") as f:
        writer = csv.DictWriter(f, dict.fromkeys(k for row in runs for k in row), lineterminator="\n")
        writer.writeheader()
        writer.writerows(runs)
    for profile in PROFILES:
        for mode in MODES:
            subset = [r for r in runs if (r["scenario"], r["profile"], r["mode"]) == ("script", profile, mode)]
            if subset:
                ms = sorted(r[f"point{i}Ms"] for r in subset for i in range(1, 11))
                settled = sorted(r[f"settled{i}Ms"] for r in subset for i in range(1, 11))
                print(profile, mode, len(ms), "point median/p95", round(median(ms), 1), ms[ceil(.95*len(ms))-1],
                      "settled median/p95", round(median(settled), 1), settled[ceil(.95*len(settled))-1],
                      "split", sum(r["splitAwards"] for r in subset),
                      "fault durations", [r["visibleMs"] for r in subset])
                if all("serverCpuMs" in r for r in subset):
                    print("  median server out/in kbit/s",
                          *(round(median(r[k] for r in subset)*.008/11, 2) for k in ("sentBytes", "receivedBytes")),
                          "server/viewer CPU ms per second",
                          *(round(median(r[k] for r in subset)/11, 2) for k in ("serverCpuMs", "viewerCpuMs")))


if __name__ == "__main__":
    main()
