# Thruster comparison

**2026-12-16 · Isolated experiment.** In Windows Clang Release, the generated
rule matched the shipped sheet on each of 120 ticks with free props and another
120 with one prop welded to a block. The existing sheet already uses key
transitions. Changing how we author it saved **zero frame bytes**.

## What changed

The [server module](../tests/rules/thruster.luau) declares one continuous action.

```luau
rules.heldForce {
    entity = "props.thruster",
    key = "Y",
    axis = "facing",
    acceleration = 160,
}
```

The [server compiler](../tests/rules/server.cpp) validates the declaration.
The [native binding](../tests/rules/held_force.h) builds three motions directly.
Press sets a per-entity boolean, release clears it, and the simulation applies
acceleration along the prop's forward axis while the boolean is true. Both paths
use the same Box3D simulation and entity motion runner. The comparison executable
links the sheet compiler for the reference and has no Luau dependency.

The fixture supports one known kind, one owner action, one boolean slot, a
single-letter key, facing or up, and integral acceleration in 1–1,000 m/s².
It tests shared execution only. The rule data is immutable for the session.
The proposed general declaration API and a live join protocol remain open.

## What we compared

The [test](../tests/rules/test_thruster.cpp) bakes the actual
[thruster sheet](../server_mods/props/client/rules/thruster.cbsheet) through
`MotionsFromParts` and `CompileMotions`. The candidate loads the generated
binary. Both play the same in-memory input recording from tick 25 at 60 Hz.
The fixture uses the [prefab](../server_mods/props/client/scenes/prefabs/thruster.tscn)
box dimensions and mass, two owners facing their props in opposite directions
and an unowned control. In the second run a confirmed joint event attaches
the first prop to a 2 kg block. The fixture checks that the block moves.

| Per 120-tick run, free or welded | Shipped sheet | Generated |
|---|---:|---:|
| Owner key transitions | 8 | 8 |
| Encoded hybrid frame bodies | 1,092 B | 1,092 B |
| Inputs-model ticks with incorrect predicted firing | 14 | 14 |
| Rollbacks after delayed confirmation | 4 | 4 |
| Inputs-model ticks replayed | 14 | 14 |
| Hybrid character ticks replayed | 114 | 114 |
| Motion text or binary definition | 249 B | 11 B |

Frame bytes count `FrameCodec::EncodeBody` output without character inputs,
optional checksums, batching or transport overhead. The last row compares raw
baked motion text with a binary that relies on an installed native operation
and fixed slots. It excludes the rest of the schema, assets and snapshot.
It cannot establish total join savings, CPU improvement or player capacity.

* **Authority.** Compare physics hashes, full simulation hashes, firing flags
  and encoded frame bytes at each tick. Independently check the two owners'
  expected firing states, motion direction and inactive control. A local
  negative control changing acceleration from 160 to 159 produced a mismatch
  at sample 5, the first press.
* **Hybrid.** Predict the local character, then apply decoded physics inputs.
  Verify the physics checksum and flags every tick. Reconcile with delayed
  character states every six ticks. The prop physics runs once per confirmed
  frame. The test also loads a portable snapshot during overlapping holds and
  checks that a new follower stays in sync without seeing the original presses.
* **Inputs model.** Predict remote inputs by repeating the last known values.
  Compare both implementations' predicted hashes before confirmation. Deliver
  six authoritative frames together and require full state equality with the
  server after each correction.
* **Cross-platform.** Clang CI builds save the definition, hashes, firing
  flags and encoded frames. The cross-load jobs compare those traces byte
  for byte across Windows, Linux and macOS ARM64.

## Reproduce

After the [opt-in Luau setup](server-declarations.md#reproduce), run in
PowerShell from the repository root.

```powershell
cmake --build --preset clang-release --target cb_thruster
$build = Join-Path $env:LOCALAPPDATA "cinderbox-build/$(Split-Path -Leaf $PWD.Path)/clang-release"
ctest --test-dir $build --output-on-failure -V -R '^rule_thruster$'
```

CTest writes `<build>/tests/rules/thruster-trace.bin`. The comparison uses
synthetic input and in-process delivery. It exercises neither the placement
UI nor a live multiplayer connection.
