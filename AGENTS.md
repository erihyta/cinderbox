# Working on Cinderbox

Start with [the roadmap's current work](ROADMAP.md#current-work). Check `git status --short`
and the latest commit before editing. The repository root is the directory containing this file.

| Question | First place to look |
|---|---|
| What actually runs? | [DESIGN.md](DESIGN.md), then the implementation and tests. [README.md](README.md) covers building and playing. |
| Where is the architecture heading? | [Universal presentation client](docs/presentation-client-plan.md). The [server Luau experiment](docs/server-declarations.md) includes [reusable scheduled integer rules](docs/scheduled-rules.md) alongside the [scoreboard](docs/scoreboard.md), [material bindings](docs/material-bindings.md) and [thruster](docs/thruster.md). |
| What has shipped? | [HISTORY.md](docs/HISTORY.md) by milestone and [versions.md](docs/versions.md) for formats. Search by milestone number. |
| What should I measure? | [Testing](docs/testing.md) and [scaling](docs/scaling.md). Match the workload, build and player count before comparing numbers. |

The game still uses C++ server mods, sheets and cooked packages. Keep those paths working for
comparison during the presentation-client experiments. Luau authoring and logic-free asset
packs are design goals. Earlier step plans document the work of their time. The current work
section records changes in direction.

* Keep deterministic simulation changes covered by replay, join and cross-platform checks where
  applicable. Use focused CTest runs during development and report exactly what was run.
* Keep local editor state (`.obsidian/`), licensed content and generated build output local.
  See [.gitignore](.gitignore). Avoid republishing packages during unrelated work.
* When the direction changes, update the current work link. For a shipped milestone, follow the
  [history convention](docs/HISTORY.md) and update the affected manual pages. Keep experimental
  measurements with their setup and limitations.
