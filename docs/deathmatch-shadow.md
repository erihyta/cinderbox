# Deathmatch score shadow

**Opt-in diagnostic, revision `afd2ee5b`.** The [existing scoreboard](deathmatch-baseline.md)
retains authority. Enable the shadow with `--mod-option deathmatch.score_shadow=1`.
It compares membership and all occupied player scores and four team totals every server tick.
The first mismatch reports the tick, operation and row to stderr. Shutdown prints totals.
A discrepancy fails the benchmark and the CTest shadow check. It does not stop a live match.

## What runs

- [IntegerTable](../src/sim/integer_table.h) stores one signed 32-bit value per active
  row. Keys pair a bounded index with a generation local to this table. Insertion,
  removal, lookup, set and addition take constant time. A reset preserves membership
  and keys and scans the capacity. Invalid keys, duplicate insertion, generation
  exhaustion and signed overflow fail without changing state. Addition widens to
  64 bits before checking the result.
- [Deathmatch](../server_mods/deathmatch/deathmatch.cpp) supplies the accepted player,
  team and signed delta once. The shadow applies the delta independently of the old
  totals. The existing code still decides eligibility, winners and phases and publishes
  all fields. Changing bodies does not change a player's key. Reusing a slot does.
- The shadow uses one allocation of **12,384 bytes per enabled match** on this build,
  including counters and both tables. This excludes allocator overhead and the
  pointer in the mod. Each row takes 12 bytes. Capacity is 1,023 players and four
  teams even for a small game. There is no per-observer allocation.
- No shadow data enters the schema, protocol, HUD or replay. This tests a server-side
  calculation. The live clients and replay still see the original results. Both paths
  share the accepted decisions, so agreement alone cannot catch a wrong scoring rule.

## Correctness

[Tests](../tests/net_test.cpp) compare the ten hand-written [match checkpoints](deathmatch-baseline.md#what-must-agree)
on the server and real hybrid clients, and compare scoreboard fields on every replay
tick against the recorded server values. The isolated traffic test runs five cases
with the shadow off and on. Final simulation hashes and exact frame, state, other and
estimated wire byte counts match for idle, individual and grouped updates, including
zero and nonzero penalties. [Integer table tests](../tests/test_main.cpp) exercise
rejected writes, slot reuse, both signed limits and reset.

**A departure exposed a mismatch.** A kill emitted in one tick can reach Deathmatch
on the tick the scorer leaves. Deathmatch clears the slot before scoring and can
still see the departing body. Removing the shadow key immediately rejected a valid
last change. The shadow now clears the outgoing row, applies the pending changes,
compares it once and retires it. A vacant legacy array entry can retain that last
value until reuse. It has no public row. The regression checks that the team keeps
its point and the next player starts at zero after an empty tick.

**Confirmed control defect.** When the bot is replaced in the same tick as
the pending award, the replacement receives **one point** with the shadow
both off and on. With delayed replacement it receives zero. The team keeps
one point in both cases. Deathmatch resolves the previous body's kill to a slot
and queues a write to that slot after clearing it for the join. The shadow
receives the same decision. This case checks parity only. It does not certify
the game's choice of recipient.

Preserve that observation for comparison. Before publishing operations to clients,
fix attribution at the server decision boundary in a separate change. Preserve the
team credit, prevent credit to the new participant and require zero on immediate
reuse in the test. A fresh table key cannot recover an identity from a slot already
assigned to the wrong recipient.

All 15 selected release tests passed. Both new tests passed ten repeats each and
another run with timing checks disabled. These are Windows headless checks.

## Paired measurements

[All 24 final runs](deathmatch-shadow.csv) use one release executable. The reference
runs with the option off and the candidate with it on. Each size and schedule has
two pairs, in opposite orders. Values below are averages of the two run means or
two p99s. The callback includes both shadow execution and verification. Verification
visits every possible player slot, including empty ones. It also checks pending
membership events, which can cost more during large joins.

| Players | Schedule | Callback off µs | On µs | Extra µs | Mean tick off → on ms | p99 off → on ms |
|---:|---|---:|---:|---:|---:|---:|
| 16 | Default | 2.455 | 4.020 | 1.566 | 0.720 → 0.720 | 1.106 → 1.148 |
| 16 | P cores | 2.751 | 4.370 | 1.620 | 0.705 → 0.695 | 1.178 → 1.154 |
| 255 | Default | 7.916 | 11.340 | 3.425 | 8.700 → 8.675 | 11.535 → 11.302 |
| 255 | P cores | 4.187 | 7.499 | 3.313 | 7.055 → 7.075 | 9.695 → 10.063 |
| 1,023 | Default | 9.840 | 13.815 | 3.975 | 42.035 → 42.270 | 60.939 → 61.302 |
| 1,023 | P cores | 7.678 | 11.861 | 4.184 | 38.505 → 38.740 | 53.687 → 54.291 |

The 12 shadow processes verified 10,800 ticks without a discrepancy. The three
sizes produced 0, 94 and 138 accepted changes per run respectively. The crowd
has no teams or round resets. The 16-player case measures verification without
awards. Use the controlled tests above for team, reset and burst coverage.

All pairs matched the archived simulation hash, plan digest and traffic summary.
Frame, state, other and estimated wire bytes also matched exactly between off and
on for every pair. These are byte counts, not packet captures. No fake client restarted.

At 1,023 players the whole tick was slower in all four pairs, by 0.05 to 0.42 ms.
The average increase on each schedule was 0.235 ms (about 0.6%). Only about 0.004 ms
of that was measured in the Deathmatch callback. Leave the rest unattributed.
Keep the exhaustive scan opt-in. Process peak memory varied by several MiB, so
the object size gives a more useful measure of the fixed allocation.

The callback timer is observed at microsecond scale. Whole-tick means are logged
to 0.01 ms per run. Two pairs per case cannot resolve small differences in overall
server speed. Neither a negative difference nor a lower p99 establishes a speedup.
The comparison measures enabling this diagnostic in one build. It does not isolate
the disabled pointer check against a binary built before integration.

## Reproduce

Use the [baseline setup and recording hashes](deathmatch-baseline.md#reproduce).
The final measurement session was `20261229-183154-702` on the same Windows
i9-14900HX. Clang RelWithDebInfo executable SHA-256
`D89EBA58D3BA45758D8B02E1E6808B972549FBCE4ADFF122D9F5632288091B1A`.
The earlier trial preceded the departure fix and is excluded. Each process warms up
300 ticks and times 600 using the same recorded inputs. Award counts span all 900
ticks. The benchmark uses simulated acknowledgements, without live transport, bot
decisions or rendering.

Set `$build` to the configured build directory. The affinity mask is machine-specific.
The archived reference folder is local. With a fresh checkout, omit `-ExpectedRun`
to establish a new reference and compare within that session.

```powershell
cmake --build $build --target cb_tests cb_net_tests cb_server --parallel 10
ctest --test-dir $build -R '^(integer_table|net_deathmatch_shadow)$' --repeat until-fail:10 -V
$exe = "$build/bin/cb_server.exe"
./scripts/bench_crowd.ps1 -ScoreShadow -Reference $exe -Candidate $exe -Packages "$build/bin/packages" -ExpectedRun build/selection/20261229-180020-933 -AffinityMasks 0,0xFFFF -Pairs 2 -CheckIsolation
```

The [runner](../scripts/bench_crowd.ps1) rejects missing or failed diagnostics,
different inputs, simulation hashes, selection digests, traffic summaries or exact
byte counts. The diagnostic must report 900 verified ticks, the expected joins,
no departures and zero errors for this fixed-roster workload.
