# Step 6c: the sheet language, settled

Added 2026-12-02, right after 6b, from the owner's language review
([Rules sheet language review](https://claude.ai/artifact/4P4SrbH9AEfUTMLWF6Rwzf): 37 shipped sheets
read without the manual) and the chat it came from
([claude.ai/share/f9156712…](https://claude.ai/share/f9156712-61d7-43be-8370-a6bed9b9fdf8), whose last
part proposes a redesigned language: **not read yet**, as the shared page is drawn by JavaScript; its
design goes in [§3](#3-the-design) once its text is here).

**Why now**: modders will copy the shipped sheets, and 4c writes the owner's weapons on them. A
spelling changed after that is a change for everyone; changed now, it is the 37 sheets and a
converter. Every change is reconsidered before it is made, and what was dropped is said here.

## 1. The review, checked against the manual and the code

The review read the sheets alone. Much of what it found unstated is in the manual (`docs/sheets.md`,
`docs/motions.md`); the manual is long, so the review's point stands: a modder reading a sheet does not
see these rules. Checked 2026-12-02:

| The review asks | What holds today | Where it is said |
|---|---|---|
| Does a `cast` decide whether its whole motion happens? | yes: no hold, no motion (`MotionInputs::attach`) | `sheets.md`, Finding, in passing ("or the motion does not happen") |
| Do conditions read a start-of-tick snapshot? | yes: fields and motions as the tick found them | `motions.md` ("Conditions read the fields as the tick found them") |
| `when`: once, or every tick? | once, on the tick it turns true | `sheets.md`, Triggers |
| A `while` motion's lines: once or every tick? | every tick it holds; no steps | `sheets.md`, Triggers |
| Does `react while` undo what it set and made? | yes: a property put back, a scene taken away, an animation stopped | `looks.md` |
| `every T`: its first step at once? | at once, then every T while the step lasts | `motions.md` |
| A bare `use`: once per press, or while held? | `motion Use on use`: starts on the press, on while held (a guard holds; the boots dash once) | `sheets.md`, Triggers |
| Whose `if local`? | the subject's (`as actor` + `if local`: the actor is the viewer) | `sheets.md`, Words in expressions |
| `look D` stops at the level? | yes, a little short of anything static | `sheets.md`, Finding |
| What `marks` does | the first other player the body strikes within S has the event said | `sheets.md`, Lines |
| Built-in actions and fields (`use`, `jump`, `grounded`, `linked`) | the engine's, never declared | partly (`motions.md`'s list) |
| A field's default owner | the player | `sheets.md`, Declarations |

Its suspected bugs, checked:

| Suspected | Checked |
|---|---|
| The hurt flash plays for the attacker | **no**: `combat.hurt` is said at the victim (`a` the victim), and the reaction is `as actor` |
| The rifle's first automatic shot comes one interval late | **no**: `every` acts when its step starts |
| The bat's glow stays on | **no**: a `react while` puts the property back |
| The boots dash again every 0.4 s while held | **no**: `on use` stays on while held; its lines run once |
| The fist's finisher works while grappled, the jab does not | **true** (`Finisher` has no `not linked`): intended or not is the owner's |
| Telekinesis Throw finds the bodies again; Hold may grab the thrown ones back | **true** as written: Throw does not end Hold or use what it held |
| A rifle hit is a player's or a surface's by `event.value` (damage) | **true**: a player hit for 0 would look like a surface |
| Uppercut's `until` cannot matter (`lasts 0.05 s`) | **true** |
| Uppercut and Pull on a miss start no cooldown | to check (a cast gating its motion: no start, no cooldown) |
| The sword's `# SparksOnHit` names the wrong block | **true** (reactions have no names) |

## 2. What the review proposes

From its "How to make it better". Each is a decision; the right column is my recommendation.

| # | Change | Kind | Recommendation |
|---|---|---|---|
| L1 | One trigger grammar: `on press X` / `on release X`, `on EVENT`, `while COND` (buttons as `down X`), `when COND`; `held.X`, `using.X` and `until` go | semantics | yes for one spelling of a button's state (`down X`, `pressed X`); keep `until` (a held motion with steps needs it) |
| L2 | One subject word, `as ROLE`, in motions and reactions; `on` only triggers, `for` only measures time | spelling | yes |
| L3 | One duration word, `for TIME`; `seconds` goes (`lasts` stays) | spelling | yes |
| L4 | Time is a step (`wait T`, `wait for X or T`, `every T`); `within` + `timeout` go, and the strike blocks written twice with them | spelling | yes |
| L5 | Units on every quantity, named axes for shapes (`box across 1.2 m up 1.6 m ahead 2.4 m`), `dB`, `kg`, `m/s²` | spelling | yes |
| L6 | Named results: `-> held` after a query, used by later lines and other motions (`release Hold.held`) | engine | yes, scoped: within a motion first; across motions needs the simulation to keep the set |
| L7 | Named reactions: `react HitPlayer on item.hit` | spelling | yes |
| L8 | Every outside name declared, a mod's published ones too (`from mod frag: param frag.radius`) | organization | with L19 |
| L9 | Typed event fields (`event.target is player`, `event.damage`) instead of `event.value` | engine | yes for the target's kind (cheap: the event names both entities); more fields later |
| L10 | Explicit overrides: `override param gun.capacity 30` | spelling | yes |
| L11 | `true` / `false` for bools; `tag` / `status` in `blocked by` | spelling | yes |
| L12 | A cast never gates its motion; a miss is an `else` | semantics | yes: one rule a reader can see; dash strike becomes one motion again |
| L13 | Every motion named, with a trigger (no bare `use`): `motion Guard while down use` | spelling | yes |
| L14 | One form per kind of name: input (`down use`), fields through their owner (`item.gun.reloading`) | spelling | yes |
| L15 | Shared headers: `uses brawl/common.cbsheet` for every brawl skill's `tag guard`, `status pulled` | organization | yes (several `uses`) |
| L16 | Templates: one sheet for near-identical ones (frag and grenade reactions, the skill HUDs), its names as params | organization | later: after L15, if copies remain |
| L17 | A declared animation state (`state Throwing for 0.45 s on press use`) instead of an empty motion | semantics | yes |
| L18 | `not` only; `!` goes | spelling | yes |
| L19 | A names sheet per mod: its fields, events and actions, wherever its files are packed | organization | yes |
| L20 | `uses` only imports; charges get `charges 1 refill on ground` | spelling | yes |
| L21 | Named participants: `if local is target` | spelling | yes |
| L22 | `else` in a HUD's text; a HUD template (slot, label, motion) | spelling | yes for `else`; the template with L16 |
| L23 | One path syntax per kind, listed: scene `/`, property `:`, an entity by field `@`, names `.` | spec | yes (it is so already; the spec says it) |
| L24 | A toggle in one motion: `change flight.on = not flight.on` | semantics | yes (a change's value an expression) |

Not language: **a physics gun** (freezing a body, turning it, the mouse while a key is held, the
wheel as actions) is four engine changes; it goes to [4c](../ROADMAP.md#4c-the-slice-continued) or
later, as the owner says.

## 3. The design

To come: the redesigned language at the end of the review's chat, read and set beside §2. The owner
chooses between them, or what of each.

## 4. Milestones

Numbers follow M308. Each: its sheets converted, the golden files and every check passing, the
manual and the editor's words (completions, colours, the VS Code grammar) with it.

| # | Milestone | What | Done when |
|---|---|---|---|
| M309 | **The spec on one page** | the rules §1 found in the manual, at the top of `sheets.md` in one page: triggers, steps and blocks, what each query gives and for how long, units, where every name comes from, the tick snapshot, a field's owner, whose `if local`; the true bugs of §1 fixed or the owner's to keep | a reader finds each of §1's answers on the one page |
| M310 | **One spelling per idea** | the spelling changes chosen (L2 to L5, L7, L10, L11, L13, L14, L18, L20 to L23): `cbsheet 2`, a converter from version 1 (`cb_sheet convert`), every sheet converted | every shipped sheet is version 2, read the same (the golden files' rules unchanged where the meaning is) |
| M311 | **What the language could not say** | the semantics chosen (L1, L6, L9, L12, L17, L24) | the telekinesis throw uses what Hold held; dash strike is one motion |
| M312 | **Names in one place** | L8, L15, L19 (and L16 if copies remain) | every sheet can be checked alone against its mod's names sheet |

**Done when** every shipped sheet is version 2, the one-page spec answers the review's questions, and
the owner's playtest finds nothing changed that was not meant to.
