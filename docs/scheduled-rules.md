# Reusable integer rules and scheduled production

The [farming module](../tests/rules/farming.luau) and a
[pausable countdown](../tests/rules/countdown.luau) run in the same native
executable. All gameplay decisions live in the server Luau declarations.
The [runner](../tests/rules/test_schedule.cpp) takes a compiled definition
and a table of external inputs and expected values. It has no Luau runtime.
The shipped game is unchanged.

[Ordered graphs](chains.md) extend these operations to connected nodes.
Their explicit stages can consume earlier writes within one boundary.
The ordinary simultaneous jobs below retain their original semantics.

## Declaring a cycle

The example assumes 60 ticks per second, three seeds, three initial units of
water and space for one two-unit harvest. Once per second, an empty plot
consumes a seed. A growing plant spends one unit of water per stage. A ripe
plant waits for an empty bin. Collection transfers the contents and clears
the bin in one operation. Refilling and collecting are confirmed events.

This is the growth step from the module. The variables hold field names
returned by `rules.integer`, and `r` is a local alias for `rules`.

```luau
r.every {
    ticks = second,
    when = { r.ge(stage, 1), r.lt(stage, 3), r.ge(water, 1) },
    apply = { r.sub(water, 1), r.add(stage, 1) },
}
```

| Primitive | Meaning |
|---|---|
| `integer { name, initial, min, max }` | Declare a signed 32-bit field before using it. Bounds are inclusive. |
| `eq`, `lt`, `ge` | Compare a field to an integer or another field. Every listed condition must hold. |
| `set`, `add`, `sub` | Write a value, add or subtract using a literal or another field. |
| `every { ticks, when, apply }` | Run on positive multiples of the period from tick zero. |
| `on { event, when, apply }` | Run after scheduled work for the event tick, in confirmed sequence order. |

## Execution and recovery

The [shared program](../tests/rules/schedule.cpp) skips directly to the next
due tick. All scheduled actions due together read the same pre-tick values.
For example, a seed planted at tick 60 first consumes water at tick 120.
A second write to the same field in one boundary fails. Arithmetic uses
64-bit intermediates and rejects results outside each field's bounds.
On conflict, range failure or excess work the entire call leaves state
unchanged. An event whose conditions fail still consumes its sequence number.

One program allows 32 fields and 16 periodic or event rules. Each rule allows
eight conditions and eight writes. One advance handles up to 4,096 due ticks.
Longer catch-up needs smaller confirmed intervals or a newer snapshot. The
caller must know which external events precede the target tick. An unseen late
event or sequence gap requests repair through the return status. Duplicates
are ignored. The caller still has to supply a baseline or replay the gap.

Version 3 embeds the program in the existing definition format. Older examples
retain their original bytes. A snapshot holds a 64-bit program fingerprint,
tick, event sequence and four bytes per field. The fingerprint detects
accidental mismatches. It does not authenticate a sender. This prototype
assumes public fields and shared execution. Live join transport, permission
filtering and a results-only mode for these new operations remain open.

## Results

Windows Clang Release. Both examples ran tick by tick and by jumping between
checkpoints. Every checkpoint was also restored into a fresh state and its
remaining inputs replayed.

| Fixture | Fields | Rules | Definition | Snapshot | Simulated ticks | Confirmed events | Restore points |
|---|---:|---:|---:|---:|---:|---:|---:|
| [One plot](../tests/rules/farming.txt) | 5 | 5 | 265 B | 36 B | 216,000 | 4 | 22 |
| [Countdown](../tests/rules/countdown.txt) | 3 | 4 | 161 B | 28 B | 104 | 4 | 14 |

The plot ran dry, resumed after a refill, waited for storage and produced six
units. Changing just the Luau yield to one in a temporary module changed the
first harvest at tick 240 and the final total to three. The same executable
passed the revised expectations.

The last collection is at tick 1,000. Most of the simulated hour tests an
idle plot with no seeds. These sizes describe serialized data only. See the
[10,000-machine comparison](factory.md) for sustained work, execution strategies
and payload measurements.

## Reproduce

After the [opt-in setup](server-declarations.md#reproduce), run in PowerShell.

```powershell
cmake --build --preset clang-release --target cb_schedule cb_rule_tests
$build = Join-Path $env:LOCALAPPDATA "cinderbox-build/$(Split-Path -Leaf $PWD.Path)/clang-release"
ctest --test-dir $build --output-on-failure -V -R '^rule_(farming|countdown|declarations)$'
& "$build/bin/cb_schedule.exe" "$build/tests/rules/farming.cbrules" --run 0 60 240 420 480:refill 600 660:collect 750:collect 1000:collect
```

For another module, use `cb_rulec INPUT.luau OUTPUT.cbrules`. The
`--run` option prints CSV at the supplied ticks, applying each named event
after the scheduled actions at its tick. To check expected values instead,
use `cb_schedule OUTPUT.cbrules CHECKPOINTS.txt`. The first two columns are
`tick` and `event` (`-` for no event). Remaining columns are expected integer
values in declaration order. This table is test data and never ships with
the definition.
