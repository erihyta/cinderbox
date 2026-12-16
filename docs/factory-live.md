# Live recovery for 10,000 machines

The [connected production follow-up](chains.md) tests what happens when
the error moves to a different machine before the repair arrives.

**2026-12-16.** All 20 runs matched the [isolated reference](factory.md)
at the end of the simulated hour. The scheduled server and calculating
observer reached 27 million units, sequence 15,651 and state hash
`fd8e7b5c901af06d`. The harness also compared all machine states and
the global sequence after each of the seven phases.

## Results

The [raw CSV](factory-live-runs.csv) contains one row per phase per run.
Each time is the median of ten runs per profile, rounded to milliseconds.
The last column is the largest impaired time. These are elapsed times for
the **whole phase**, including advancing the simulation, pumping sockets,
any connection handshake, catching up and checking agreement.

| Phase | Request B | Reply B | Clean ms | Impaired ms | Impaired max ms |
|---|---:|---:|---:|---:|---:|
| Late join | 25 | 280,197 | 31 | 345 | 1,303 |
| Reconnect after 60 simulated seconds | 25 | 2,525 | 30 | 101 | 1,594 |
| Reconnect after 130 simulated seconds | 25 | 280,197 | 63 | 823 | 1,342 |
| One divergent group | 825 | 2,826 | 12 | 57 | 126 |
| Three batches during a blackout on the impaired link | 0 | 0 | 8 | 211 | 399 |
| Second group diverges during repair | 850 | 283,023 | 30 | 315 | 1,251 |
| Remaining production | 0 | 0 | 407 | 510 | 1,404 |

Request and reply sizes are exact application bytes across both profiles.
Zero means ordinary updates and ENet were sufficient. The first correction
replaced 100 rows for about 1% of a full reply. A short reconnect saved
99.1% of the reply bytes, yet had the longest individual wait. Reliable
delivery can still stall behind a missing packet.

### Traffic on the sockets

Across all seven phases, each server submitted 931,998 application bytes,
including three full baselines, ordinary updates and updates sent to a
disconnected peer. The observer submitted 1,750 bytes. Median total UDP
payloads sent per run, rounded to bytes, were as follows.

| Profile | Server B | Observer B | Relay drops across ten runs | Relay duplicates across ten runs |
|---|---:|---:|---:|---:|
| Clean | 981,938 | 8,728 | 0 | 0 |
| Impaired | 1,090,804 | 9,665 | 711 | 380 |

UDP counters include ENet headers, acknowledgments, handshakes and
retransmissions. IP and UDP headers and copies made by the relay are
excluded. Counters stop at observer convergence, before teardown.
Acknowledgments and retries can cross phase boundaries. The relay counts
datagrams in both directions before applying loss and duplication.
The induced blackout contributes 88 of the 711 drops.

## How recovery works

The [opt-in harness](../tests/rules/test_factory_live.cpp) uses two
[ENet hosts](../src/net/transport.h) and the [UDP relay](../src/net/netsim.h)
in one process on loopback. Only the server loads the compiled
[Luau definition](../tests/rules/factory.luau) from disk and generates the
workload. The observer constructs its own program from the wire. Both use
the [same population fixture](../tests/rules/factory.h). The driver checks
their state directly after delivery. Neither endpoint uses that comparison
to decide how to recover.

* **Join.** At tick 108,017 a new observer requests a baseline. The response
  contains a 25-byte header, two lengths, the 152-byte public definition
  and the 280,012-byte snapshot. The observer checks the definition digest,
  row identities, phases, sequence and population hash before installing it.
  Three more updates follow while the transfer is in progress.
* **Normal delivery.** A reliable ordered channel carries batches of
  10-byte confirmed events and a checkpoint every 600 ticks. The checkpoint
  supplies the confirmed clock even for an empty batch. The observer
  evaluates elapsed production up to each event and through the checkpoint.
  Reliable fragmentation and retransmission are handled by ENet.
* **Reconnect.** The client drops its peer without warning and retains its
  world. The server continues sending. A fresh connection supplies the
  definition hash, tick, sequence and recomputed state hash. All four must
  match a retained checkpoint. The server keeps 12 intervals plus their
  starting checkpoint. A six-interval gap replayed 250 events. A gap of
  13 intervals forced a baseline. The test also rejects a difference in
  each individual checkpoint field.
* **Correction.** The driver increments a valid shipped count on machine
  7,312 on the observer alone. A hash mismatch triggers one request with
  100 group digests. The server compares them against its retained hashes
  at the requested tick and sends current rows for affected groups. The
  observer consumes ordered updates in the meantime. It stages the repair
  on a copy and installs it only if the entire state matches.
* **Fallback.** In a separate phase machine 22 also diverges after the
  request leaves. The first repair fails the whole-state check. The observer
  requests a fresh baseline and continues production after recovery.

## Setup and limitations

Windows, Core i9-14900HX, Clang 22.1.5, optimized `clang-release` build.
One foreground process at a time with a 350 ms pause, seeds 1 through 10,
alternating which profile ran first. The impaired profile added 10 ms
one-way latency, 0–5 ms jitter, 5% loss and 3% duplication in both
directions, with reordering allowed. The blackout raised loss to 100%
for at least 80 ms. The clean profile used the same relay without faults.
Real socket timing affects packet grouping and which datagrams a seed hits.

An initial run stopped during the first impaired reconnect because the
harness treated a disconnect of the abandoned peer as fatal. It now clears
the inactive peer and waits for a new nonzero peer with a different ID.
The CSV covers the complete rerun after that fix.

The workload advances at an accelerated rate and has one observer with
full visibility. No rendering, independent wall-clock prediction, public
Internet traffic, player fan-out or shipped game protocol changes are
involved. The fixed layout and independence of groups matter. If an error
can propagate through connected machines, the same group list may no
longer be sufficient. The test uses full scans for checkpoint hashes and
copies the world to validate a correction. Measure those costs before
increasing checkpoint frequency. The hashes detect divergence and provide
no authentication. The test assumes trusted endpoints and one definition
per session.

## Reproduce

After the [opt-in setup](server-declarations.md#reproduce), reserve UDP
ports 18720–18723 and run from the repository root in PowerShell.

```powershell
cmake --build --preset clang-release --target cb_factory_live
$build = Join-Path $env:LOCALAPPDATA "cinderbox-build/$(Split-Path -Leaf $PWD.Path)/clang-release"
ctest --test-dir $build -R '^rule_factory_(clean|loss)$' --output-on-failure -V
foreach ($seed in 1..10) {
    $profiles = if ($seed % 2) { 'clean','loss' } else { 'loss','clean' }
    foreach ($profile in $profiles) {
        & "$build/bin/cb_factory_live.exe" "$build/tests/rules/factory.cbrules" $profile $seed
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        Start-Sleep -Milliseconds 350
    }
}
```
