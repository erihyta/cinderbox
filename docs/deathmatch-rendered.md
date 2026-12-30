# Rendered Deathmatch scoreboard comparison

**Retain legacy as the default.** All three score paths produced the same final
standings in controlled replays. The 16-player live test showed no compelling
client frame-time or memory advantage. The [large server runs](deathmatch-benchmarks.md)
and [known possession difference](deathmatch-results.md#observed-parity) still matter.

## Measurements

Medians of three runs per case, December 30, 2026. Frame times are in milliseconds.
Peak is the Godot process working set in MiB. The last two columns show the
median of the three within-block percentage changes relative to legacy.

| Session | Mode | Mean | p95 | p99 | Peak | Mean change | p99 change |
|---|---|---:|---:|---:|---:|---:|---:|
| Live | Legacy | 2.397 | 2.936 | 3.235 | 757 | +0.00% | +0.00% |
| Live | Results | 2.390 | 2.951 | 3.269 | 759 | +1.91% | +1.79% |
| Live | Shared | 2.420 | 2.984 | 3.307 | 756 | +0.97% | +3.00% |
| Replay | Legacy | 2.840 | 3.381 | 3.721 | 791 | +0.00% | +0.00% |
| Replay | Results | 2.840 | 3.385 | 3.762 | 790 | +0.10% | +1.21% |
| Replay | Shared | 2.832 | 3.377 | 3.747 | 789 | -0.68% | +0.59% |

The [raw runs](deathmatch-rendered.csv) include the visible rows in display order
(name, score, kills, deaths, score rectangle inside the viewport). The file also
records time to first playing state since Godot startup, client update work and
all list and label timings. The latter include other HUDs. First playing time
includes startup and scene loading and is not a network latency measurement.

Three blocks are a small sample. Live legacy alone ranged from 2.20 to 2.43 ms
per frame. Timing differences of a few hundredths of a millisecond are hard to
distinguish from changes in scene load and machine speed. A projected increase
in server capacity cannot be inferred from these numbers.

## What the client saw

- **Replay.** Each mode recorded an 18-second fight with 16 simulated players.
  All nine playbacks reached tick 1,080. Every final row, including the name,
  score, kills, deaths and sort order, matched the legacy recording. The HUD
  showed 45 points. Players 13 and 16 tied for first with six each. Each
  recording was checked against its own simulation checksums.
- **Live.** A stationary Godot player joined 15 simulated opponents on a local
  hybrid server. Each of nine fresh matches displayed all 16 players, sorted
  by score, with no score labels outside the viewport. Each displayed player
  score matched the kill column at capture. End totals varied between 49 and
  50 points. One legacy snapshot showed 50 deaths and 49 kills. A
  [follow-up with a fixed join tick](score-delivery.md#the-archived-live-snapshot)
  reproduced the same 16 rows. The local death appeared 62 ms before the
  remote kill in that run. These wall-time samples cannot test lockstep parity.
- **Delivery.** Each live client received one welcome. Each table-mode client
  verified 19 independent result digests, for 114 checks in total. Shared
  clients applied 49, 50 and 49 confirmed operations. The other modes applied
  none. No client reported an operation failure, mismatch, repair or desync.
  This is a clean local path. See [deliberate corruption tests](deathmatch-results.md#independent-value-verification-and-repair)
  and the [rendered delivery tests](score-delivery.md) for visible latency,
  packet loss and recovery during quiet play.

The preliminary run with 100 health ended with zero points. To test active
scoring we set `combat.max_health=20` for this workload. Ordinary play keeps
its defaults. The replay status initially covered the middle rows. It now
appears beside playback help in the default HUD. Some preliminary live runs
also reported unreleased WAV playback objects at shutdown. After the timed
window the probe stops active voices and allows the mixer to finish. The
table above uses a complete rerun with both fixes and stricter validation.
A clean exit over short runs cannot rule out long-session memory growth.

## Reproduction

Godot 4.8 stable, Vulkan Forward+, RTX 4070 Laptop GPU, Core i9-14900HX,
Windows, Clang Release with template_debug extensions. From the repository
root, with the published packages in the local workshop and matching native
extensions, set `$godot` to the engine executable and `$bin` to the server
binary directory. Use a fresh output directory.

```powershell
./scripts/bench_deathmatch_rendered.ps1 -Godot $godot -Server "$bin/cb_server.exe" -Run build/score-render-final -Workloads live,replay -Blocks 3
```

The [runner](../scripts/bench_deathmatch_rendered.ps1) launches one session at
a time, rotating the three modes so each occupies every position once. The
server uses the default mods, mannequins, seed 42, 3 m crowd radius and a
100-kill limit. The 100 ms simulated RTT applies to the artificial players.
The actual Godot client uses loopback. No latency or packet loss is injected.

The [probe](../godot/autoplay.gd) holds the score key, keeps the observer
stationary and measures uncapped 1600 × 900 frames with VSync off and the
dummy audio driver. It warms up for three seconds, times 15 seconds, then
leaves one second for the final sample. Screenshots, visible label inspection
and audio cleanup happen outside that timer. Peak working set is polled
every 200 ms. Logs, screenshots and recordings stay in the run directory.
