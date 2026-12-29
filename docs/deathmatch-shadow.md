# Deathmatch score shadow

**Opt-in diagnostic, revision `afd2ee5b`.** The [existing scoreboard](deathmatch-baseline.md)
retains authority. Enable the shadow with `--mod-option deathmatch.score_shadow=1`.
It compares membership and all occupied player scores and four team totals every server tick.
The first mismatch reports the tick, operation and row to stderr. Shutdown prints totals.
A discrepancy fails the benchmark and the CTest shadow check. It does not stop a live match.

For the separate switch that makes the tables authoritative, see
[replicated results](deathmatch-results.md). The measurements below used the shadow alone.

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

### Participant identity on departure

At `c9c67743` both paths credited a replacement with the previous player's pending
kill on immediate slot reuse. A pending fall could transfer its penalty in the same
way. Even without a replacement, an award in a vacant slot could trigger the
individual kill limit.

Deathmatch reads the previous tick's events while the outgoing body is still
visible. A command addressed to its slot applies after this tick's leaves and
joins. The server now credits an individual only when that participant continues
in the slot. It applies the team change independently using the original body's
team. The shadow retires the outgoing key on leave and checks that unoccupied
slots stay at zero. Possession alone keeps the same key.

`net_deathmatch_shadow` checks the expected totals independently with the shadow
off and on, then compares the results. For immediate and delayed slot reuse, a
pending kill leaves the replacement at zero and its predecessor's team at one.
A pending fall leaves the replacement at zero and the team at minus one. With
an individual kill limit of one, the replacement's own next kill wins the round.

All 15 selected release tests passed. Both new tests passed ten repeats each and
another run with timing checks disabled. These are Windows headless checks.

## Paired measurements

[All 24 runs](deathmatch-shadow.csv) used the release executable at `afd2ee5b`,
before the participant identity fix. These runs use a fixed roster. The reference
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
