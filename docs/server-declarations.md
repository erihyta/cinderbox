# Server Luau and generated rules

**2026-12-16 · Isolated build experiment.** The [server module](../tests/rules/server.luau)
declares a team award, a contact that changes condition, and a material binding.
The build runs Luau once to produce a small binary definition. A separate native
observer consumes that data and the recorded messages without a Luau runtime.
The separate [thruster comparison](thruster.md) exercises continuous force.
The [scheduled examples](scheduled-rules.md) compose integer state, conditions,
arithmetic and events in Luau.
The shipped game still uses C++ server mods, sheets and cooked packages.

## Authoring

```luau
rules.teamAward { points = 10, delivery = "shared" }
rules.contact { field = "condition", wear = 1, visibility = "public", delivery = "shared" }
rules.material { source = "condition", below = 30, normal = "steel", worn = "rust" }
```

The checked-in example computes the ten points with a typed Luau helper.
Only values passed to explicit library calls enter the server plan. For the
two examples above the author can use either example alone or both together.
Each of those calls is allowed once. Their dependencies resolve by name after
the module finishes. Scheduled fields are declared before use.

| Choice | What travels to the observer |
|---|---|
| Team award, `shared` | Positive 32-bit point amount in the definition. Each award identifies the team and the exact roster version. |
| Team award, `results` | Updated public score rows. The fixed amount stays on the server. |
| Public condition, `shared` | The rule and initial values, then confirmed pairs of IDs. If only one prop is visible, send its result alone. |
| Public condition, `results` | The public rule and condition values. The observer selects the material locally. |
| Private condition, `appearance` | Material handles for visible props. Neither the condition values nor their rule travel. |

The server owns both computations. The [library](../tests/rules/server.cpp)
rejects missing or mismatched fields, unknown options, invalid numbers, unsupported
materials and attempts to share private conditions. Wear and threshold are
integers from 1 through 100. The two distinct asset names resolve to the native
handles for the [existing data-only pack](../tests/materials/view/pack).
The Godot test adapter is outside the pack. There is no general asset importer.

## Generation and cost

`cb_rulec` compiles a local source file using pinned Luau 0.750. A fresh VM
exposes a read-only `rules` table without standard libraries. The experiment
limits source to 64 KiB, VM allocation to 4 MiB and execution to 10,000
non-GC interrupt checkpoints. Checkpoints are not an exact instruction count.
The compiler operates outside the VM allocation budget. Use trusted local
modules while the host remains experimental.

The [binary format](../tests/rules/rules.cpp) uses one version byte and one
delivery byte for each of the two operations. A shared award adds four bytes
for its amount. A public condition adds four bytes for threshold, wear and
two material handles. These fields have a fixed order. The decoder rejects
unknown versions, unsupported delivery modes, invalid values or extra bytes.
Modules with `rules.heldForce` use version 2 and append an entity kind hash,
key, axis and two-byte acceleration. [Scheduled programs](scheduled-rules.md)
use version 3 with a presence flag for the optional force. The original
score and condition examples retain version 1. [Ordered graphs](chains.md)
use version 4, adding a copy count, common interval and node name per field.
The [dynamic graph fixture](recovery.md) also uses `rules.on` jobs with
period zero. A matching experimental reader is required for these jobs.

| Configuration | Definition bytes per observer |
|---|---:|
| Shared award and shared condition | 11 |
| Replicated scores and public condition results | 7 |
| Replicated scores and private appearance | 3 |

The declaration is paid once per observer in this experiment. The original
inline encodings remain the default in the standalone benchmarks.

| Application payload | Inline bytes | With declaration |
|---|---:|---:|
| Fixed shared team award | 18 | 14 |
| Public baseline for two props | 22 | 18 |
| Shared contact | 13 | 13 |
| Private baseline for two props | 18 | 18 |

For the shared example, one public baseline and two fixed awards cost
58 bytes inline and 57 with the definition included. More fixed awards
save four bytes each. This comparison excludes transport headers, score
snapshots and traffic common to both paths. It makes no claim about player
capacity. A changing award amount still needs the original dynamic operation.

## Verification

The [server fixture](../tests/rules/test_server.cpp) records messages for the
three configurations. The [native observer](../tests/rules/test_view.cpp)
checks both score updates across a team change, duplicate delivery and late
join. It uses the generated points and binding to decode messages with the
constants omitted. All 33 material frames matched the [original trace](material-bindings.md)
byte for byte, including partial visibility, re-entry and correction. The
optional Godot check applies those selections to two instances sharing a mesh.
Two different private plans produced identical definition bytes.

The score and material tests use a file to stand in for delivery at join.
The [live factory](factory-live.md) sends its definition over ENet and
identifies it in each checkpoint. Replacing a definition mid-session is open.
The server module runs at declaration time. There are no per-tick Luau
callbacks or automatic inference from arbitrary gameplay code.

## Reproduce

After the [Windows build setup](../README.md#building), run in PowerShell.
The first opt-in configure fetches Luau. Omit the Godot option and lookup
for native tests only on a fresh build.

```powershell
. ./tools/godot.ps1
$g = Find-Godot
cmake --preset clang-release -DCB_BUILD_RULES_EXPERIMENT=ON "-DCB_TEST_GODOT=$g"
cmake --build --preset clang-release --target cb_rule_tests cb_rule_view cb_materials cb_thruster cb_schedule cb_factory cb_factory_live cb_chains cb_chains_live cb_recovery
$build = Join-Path $env:LOCALAPPDATA "cinderbox-build/$(Split-Path -Leaf $PWD.Path)/clang-release"
ctest --test-dir $build --output-on-failure -R '^rule_'
```

Building `cb_generate_rules` alone generates
the modules' `.cbrules` files in `<build>/tests/rules` whenever the modules or compiler change.
For a different source use `cb_rulec INPUT.luau OUTPUT.cbrules`. The fixed
regression fixtures expect the checked-in module's exact values. The Clang
determinism CI jobs opt into the native checks on Windows, Linux and macOS.
