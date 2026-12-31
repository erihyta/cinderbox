"""Windows. Run from repo root with the Godot project imported. See docs/atomic-scoreboard.md."""
import argparse
import contextlib
import ctypes
import itertools
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

DEFAULT_MODES = ("legacy", "results", "shared", "atomic", "single")
MODES = DEFAULT_MODES + ("selective",)
# One-way delay, additional jitter, loss percent per direction.
PROFILES = {"clean": (0, 0, 0), "delay": (75, 0, 0), "loss": (0, 0, 5), "combined": (75, 10, 5)}


@contextlib.contextmanager
def launch(args, log, inject=False, trace=None, join_tick=None):
    env = os.environ.copy()
    env.pop("CB_SCORE_FAULT", None)
    env.pop("CB_SCORE_TRACE_PATH", None)
    env.pop("CB_SCORE_JOIN_TICK", None)
    if join_tick:
        env["CB_SCORE_JOIN_TICK"] = str(join_tick)
    if trace:
        env["CB_SCORE_TRACE_PATH"] = str(trace)
    if inject:
        env["CB_SCORE_FAULT"] = "1"
    with log.open("xb") as out:
        p = subprocess.Popen(args, stdout=out, stderr=subprocess.STDOUT, env=env,
                             creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            yield p
        finally:
            if p.poll() is None:
                p.terminate()
                p.wait(timeout=10)


def prepare(folder, bin_dir):
    # Copy the imported viewer. The fault injector never replaces an installed DLL.
    def ignore(path, names):
        return ["bin"] if Path(path).resolve() == Path("godot").resolve() else []
    shutil.copytree("godot", folder, ignore=ignore)
    (folder / "bin").mkdir()
    for lib in ("libcinderbox", "libcinderbox_peer"):
        name = lib + ".windows.template_debug.x86_64.dll"
        source = bin_dir / "cb_score_peer.dll" if lib.endswith("peer") else Path("godot/bin") / name
        shutil.copy2(source, folder / "bin" / name)


def run(opts, scenario, profile, seed, mode):
    folder = opts.run / f"{scenario}-{profile}-{seed}-{mode}"
    folder.mkdir()
    print(time.strftime("%H:%M:%S"), folder.name, flush=True)
    controlled = scenario == "script"
    delay, jitter, loss = PROFILES[profile]
    server_exe = opts.bin / "cb_score_server.exe"
    settings = ["--character", "mannequin", "--fake-players", "15", "--fake-radius", "3", "--fake-seed", "42",
                "--fake-rtt", "100", "--mod-option", "deathmatch.kills=100", "--mod-option", "combat.max_health=20"]
    if mode == "selective":
        settings += ["--mod-option", "deathmatch.score_single=1", "--selective-repair"]
    elif mode != "legacy":
        settings += ["--mod-option", f"deathmatch.score_{mode}=1"]
    settings += ["--mods", "combat,deathmatch"] if controlled else ["--fake-fight"]
    server = [server_exe, "--port", str(opts.port), "--packages", opts.bin / "packages", *settings]
    relay = [opts.bin / "cb_netsim.exe", "--listen", str(opts.port + 1), "--target", f"127.0.0.1:{opts.port}",
             "--latency", str(delay), "--jitter", str(jitter), "--loss", str(loss), "--seed", str(seed)]
    direct = scenario in ("join", "host")
    duration = 21 if direct else (13 if controlled else 19)
    game = [opts.godot, "--path", opts.run / "viewer", "--windowed", "--resolution", "1600x900", "--disable-vsync"]
    if not direct:
        game += ["--max-fps", "120"]
    game += ["--audio-driver", "Dummy", "--"]
    if scenario != "host":
        game += ["--host=127.0.0.1", f"--port={opts.port if direct else opts.port + 1}"]
    game += ["--name=Observer", "--score-probe", "--score-trace", f"--config={folder}/player.cfg",
             f"--cache={folder}/cache", f"--autoplay={duration}", f"--screenshot={folder}/final.png"]
    if scenario == "join":
        # Hold the server at the desired welcome tick while the viewer starts.
        with launch(server, folder / "server.log", join_tick=seed) as srv:
            time.sleep(0.3)
            with launch(game, folder / "godot.log") as client:
                if client.wait(timeout=55) or srv.poll() is not None:
                    raise RuntimeError(f"Failed fixed join in {folder}")
    elif scenario == "host":
        # Same startup order, unlimited frame rate and direct connection as
        # the original rendered comparison. Godot owns the child server.
        game += ["--host-local", f"--server-exe={server_exe}", "--server-arg=" + " ".join(settings)]
        with launch(game, folder / "godot.log", trace=folder / "server.log") as client:
            code = client.wait(timeout=55)
        if code:
            raise RuntimeError(f"Hosted client failed in {folder}")
    else:
        run_relay(server, relay, game, folder, controlled)
    log = (folder / "godot.log").read_text(encoding="utf8", errors="replace")
    if scenario == "join" and f"joined as slot 15 at tick {seed} " not in log:
        raise RuntimeError(f"Missed requested join tick in {folder}")
    result = json.loads(next(line[13:] for line in log.splitlines() if line.startswith("score probe: ")))
    if result["desyncs"] or not result["checksums"] or result["welcomes"] != 1:
        raise RuntimeError(f"Bad session in {folder}")
    if len(result["rows"]) != 16 or not all(row[4] for row in result["rows"]):
        raise RuntimeError(f"Missing scores in {folder}")
    if (result["checks"] > 0) != (mode != "legacy") or (result["operations"] > 0) != (mode == "shared"):
        raise RuntimeError(f"Wrong delivery mode in {folder}")
    print("  checks", result["checks"], "operations", result["operations"], "repairs", result["repairs"], flush=True)


def cpu_seconds(process):
    # GetProcessTimes returns kernel and user CPU time across all threads in 100 ns units.
    times = [ctypes.c_uint64() for _ in range(4)]
    if not ctypes.windll.kernel32.GetProcessTimes(ctypes.c_void_p(int(process._handle)),
                                                  *(ctypes.byref(t) for t in times)):
        raise ctypes.WinError()
    return (times[2].value + times[3].value) / 1e7


def measure(folder, server, client):
    samples = []
    deadline = time.monotonic() + 45
    with (folder / "server.log").open("rb") as stream:
        while len(samples) < 2:
            pos = stream.tell()
            line = stream.readline()
            if line and not line.endswith(b"\n"):
                stream.seek(pos)  # the process may still be writing the line
                line = b""
            if line.startswith(b"window,"):
                samples.append((time.monotonic(), cpu_seconds(server), cpu_seconds(client)))
            elif not line:
                if time.monotonic() > deadline or server.poll() is not None or client.poll() is not None:
                    raise RuntimeError(f"Missing measurement window in {folder}")
                time.sleep(.01)
    elapsed, server_s, client_s = [b-a for a, b in zip(*samples)]
    (folder / "cpu.json").write_text(json.dumps(dict(seconds=elapsed, server=server_s, client=client_s)))


def run_relay(server, relay, game, folder, controlled):
    with launch(server, folder / "server.log") as srv, launch(relay, folder / "relay.log") as proxy:
        time.sleep(0.3)
        if srv.poll() is not None or proxy.poll() is not None:
            raise RuntimeError(f"Server or relay failed to start in {folder}")
        with launch(game, folder / "godot.log", controlled) as client:
            measure(folder, srv, client)
            code = client.wait(timeout=55)
        if code or srv.poll() is not None or proxy.poll() is not None:
            raise RuntimeError(f"Process failed in {folder}")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bin", type=Path, required=True)
    p.add_argument("--godot", type=Path, required=True)
    p.add_argument("--run", type=Path, required=True)
    p.add_argument("--port", type=int, default=27850)
    p.add_argument("--scenarios", nargs="+", choices=["script", "fight", "host", "join"], default=["script"])
    p.add_argument("--profiles", nargs="+", choices=list(PROFILES), default=list(PROFILES))
    p.add_argument("--seeds", nargs="+", type=int, default=[42, 43, 44])
    p.add_argument("--modes", nargs="+", choices=MODES, default=DEFAULT_MODES)
    opts = p.parse_args()
    if set(opts.scenarios).intersection({"host", "join"}) and opts.profiles != ["clean"]:
        p.error("host and join require --profiles clean")
    if "join" in opts.scenarios and not all(1 <= tick <= 120 for tick in opts.seeds):
        p.error("join uses --seeds as welcome ticks from 1 to 120")
    opts.bin = opts.bin.resolve()
    opts.run = opts.run.resolve()
    opts.run.mkdir(parents=True)
    prepare(opts.run / "viewer", opts.bin)
    for scenario, profile in itertools.product(opts.scenarios, opts.profiles):
        for i, seed in enumerate(opts.seeds):
            start = i % len(opts.modes)
            order = opts.modes[start:] + opts.modes[:start]
            # Reverse alternate rotations to vary the positions within a block.
            if "single" in order and len(order) > 2 and i % 2:
                order = order[::-1]
            for mode in order:
                run(opts, scenario, profile, seed, mode)


if __name__ == "__main__":
    main()
