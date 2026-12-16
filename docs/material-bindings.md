# Deterministic condition and material bindings

**2026-12-16 · Isolated experiment.** A server confirms contact between two props.
Each loses one condition point, down to zero. Steel changes to rust below 30.
The [native observer](../tests/materials/material_stream.cpp) selects a material
per visible prop. A [headless Godot check](../tests/materials/view/check.gd)
applies the selections to two instances sharing a mesh. The shipped game and
its network protocol are unchanged.

## What each observer receives

The server applies the rule first. It chooses a mode per observer stream.
The two public modes send a four-byte declaration on entry with the threshold,
decrement and two installed material handles. Conditions are integers in 0–100.

| Mode | Both props visible | Only one visible |
|---|---|---|
| Replicated results | Both IDs and their new conditions. The observer evaluates the material binding. | Just the visible ID and its new condition. |
| Shared operation | Both IDs. The observer applies the same saturating subtraction and binding. | Fall back to the visible result. The observer lacks the other input. |
| Private condition | Only IDs whose appearance changed and their new material handles. No rule or conditions. | Only a change to the visible material. |

No visible prop means no contact update. Each stream advances its revision only
when it sends a message. Entering or leaving relevance, changing permissions or
rules, and repairing a gap require a fresh baseline. It replaces the entire view,
including any previously public condition values. A client can retain information
already disclosed to it. A visible change can also reveal that a threshold was
crossed. The privacy checks compare payloads, with no guarantee about timing or
information from other streams.

## Payload comparison

Windows Clang Release, one observer, both props visible, initial conditions
100 and 90, 100 confirmed contacts. The harness counts serialized application
bytes. It excludes ENet and UDP overhead, retries and the separately listed
join baseline.

| Mode | Join bytes | Update messages | Update bytes |
|---|---:|---:|---:|
| Replicated results | 22 | 100 | 1,500 |
| Shared operation | 22 | 100 | 1,300 |
| Private condition | 18 | 2 | 20 |

The public messages share a five-byte header and two four-byte IDs. A shared
contact saves two one-byte values. The paired results send both values even
after one reaches zero. A sender suppressing unchanged rows could narrow the
difference. For these small pairs the shared operation saves 13.3% of update
bytes and requires both inputs to be available.

**Choose what the observer needs first.** When only the appearance matters,
the two threshold crossings suffice. A condition bar requires the public
information. This test measures neither the CPU cost of maintaining many
observer views nor player capacity. Full view replacement on every relevance
change could dominate these small savings in a busy scene.

## Checks

* The [native test](../tests/materials/test_materials.cpp) covers all 10,201
  initial condition pairs for a shared contact. A second declaration changes
  the decrement, threshold and material mapping.
* Each mode runs over reliable ENet loopback with 25 ms simulated latency,
  5 ms jitter and seed 42. Starting at 31 and 33, the first prop stays steel
  at 30 and turns rusty at 29. One prop leaves view, then both leave. After
  three hidden contacts, both return rusty. A new observer given the same
  baseline agrees. An authoritative correction restores steel at 30.
* The observer ignores stale updates and old baselines. Replaying received
  messages reproduces every recorded view. Separate tests omit a message,
  check gap detection and supply a replacement baseline. Malformed updates
  leave the previous view intact. This fixture has no automated repair request
  or game replay file.
* Different hidden IDs, values and contact order produce identical bytes for
  the single visible row. Two private histories with different numbers of
  contacts produce identical messages, including revisions.
* Godot 4.8 reads the native trace of material handles and visibility. It checks
  11 frames in three modes for both instances, including the unchanged shared
  mesh. The [pack](../tests/materials/view/pack) contains only two material
  resources. The adapter lives outside it. This checks resource selection
  headlessly. Live rendering and Luau generation are still future work.

## Reproduce

From the repository root on Windows with the [Clang preset](../README.md#building)
and the repo's Godot installation, run the following in PowerShell.

```powershell
. ./tools/godot.ps1
$g = Find-Godot
cmake --preset clang-release "-DCB_TEST_GODOT=$g"
cmake --build --preset clang-release --target cb_materials
$build = Join-Path $env:LOCALAPPDATA "cinderbox-build/$(Split-Path -Leaf $PWD.Path)/clang-release"
ctest --test-dir $build -R material_bindings --output-on-failure -V
```

The native test runs by default when tests are enabled. Set `CB_TEST_GODOT`
to an absolute executable path to enable the optional Godot test. CTest
generates the trace before Godot runs. For the payload table alone run
`cb_materials` directly. Add `--trace FILE` to save the selections.
