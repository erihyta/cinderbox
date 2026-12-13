# Playtest checklist

Roadmap [step 1](../ROADMAP.md#1-stabilize-m215-to-m234): M215 to M234 played together, under
latency and loss, by one person with two games. Part of the [manual](../README.md#the-manual).

## How

```powershell
powershell -ExecutionPolicy Bypass -File tools\playtest.ps1 [-Add MODS] [-Character NAME] [-Option NAME=VALUE] [-Move NAME=VALUE]
```

| It starts | |
|---|---|
| `cb_server` | on `test_ground`, recording a replay and a view file |
| `cb_netsim` in front of it | +75 ms each way (a 150 ms round trip), 1% lost each way |
| two games, **A** (left) and **B** (right) | each with a config of its own (`user://playtest_A.cfg`), joining through the simulator |

- Play A with the mouse and keyboard, then click B's window and play B. The window you are not in
  keeps running: its player stands still.
- Closing both games ends the session: the server writes its recording, the replay is
  re-simulated (`cb_replay verify`: a desync shows even if nothing looked wrong), and the logs
  are searched for errors. Everything is in the folder it prints.
- `-Autoplay 90` runs it with nobody at the keys (both games play by themselves): what a script
  can see. This checklist is what it cannot.
- F1 is the debug HUD: ticks, round trip, rollbacks, the motion lines.

**What to write down**: what you did, what you saw, what you expected, the session's folder. A
problem is worth a line even when it is small: "B saw A's slam land a second late", "the crate
shook against the wall".

## 1. The default mods

`tools\playtest.ps1`

| # | Do | Expect |
|---|---|---|
| 1.1 | Both join | each sees the other, with names; F1's round trip about 150 ms |
| 1.2 | A: the fist (1), click three times at B | two jabs and a finisher on A's screen at once, each hitting when the fist is out (not on the click), each played out before the next even when the button is spammed; B is pushed and loses health, the finisher tosses B as a ragdoll and B gets up where it lands (guarding: only pushed); B sees A's punches a little late but without jumps |
| 1.3 | A: dash strike (2), uppercut (3), slam (4, in the air) at B | each moves A at once; the slam's shockwave throws B; B's health drops |
| 1.4 | B: guard (hold 5) while A jabs | B slows; the jab takes a quarter |
| 1.5 | A: a skill again while it cools down, then F1 | the skill does not start; F1 says why (its cooldown or its `if`) (M215) |
| 1.6 | A: the bat (its key is on the hotbar), swing at B and at a crate | the swing plays at once with its sound; B is hit (health, sound), the crate flies; the bat glows after hitting B (it shows late: the server sets it, known) |
| 1.7 | A: the pistol at B's body, then the head | hit sounds, health drops more for the head; the ammo counts down at once; reload (R) |
| 1.8 | A: a frag (H) at `BrickWall` | it rolls, goes off after 2.5 s on both screens at once; the wall loses the pieces near it, the same on both screens; the rest stands |
| 1.9 | Kill B | B falls as a ragdoll, the same on both screens; B comes back after a moment |
| 1.10 | A: first person (`` ` ``), walk, shoot | the arms and the item in view, steady; shots go where the crosshair is |
| 1.11 | A: walk into `CrateA`, jump onto it; then walk into `BallA` and `BallB` | the crate stops A as a wall does and does not move; A stands on it. A walks into the balls, which are shoved away, the same on B's screen (M246) |
| 1.12 | A: punch the crate (the fist), then walk into a frag lying on the ground | the punch moves the crate; the frag is kicked aside (an item lying about is pushed by characters) |

## 2. Bodies

`tools\playtest.ps1 -Add possess`

| # | Do | Expect |
|---|---|---|
| 2.1 | A: walk to the `Critter` the map places, press P | A drives the critter; A's old body stands where it was, still, on both screens; first person does nothing (the critter has no camera) (M218 to M220, M225) |
| 2.2 | A, as the critter: walk, jump, sprint | it walks with its own animations; the camera follows (M219) |
| 2.3 | A: P near A's old body | A drives it again, as before |
| 2.4 | A: the pistol out, P to another body, then back | the pistol was put away on the body A left (not dropped), and is still there when A comes back (M220) |
| 2.5 | A: P near `CrateA`, drive it | it walks upright; the camera stands further back for a bigger body; it does not go through walls or `HeavyCrateA`, slides along them, turns in a corner without sticking (M221, M225, M226) |
| 2.6 | A drives a crate into a gap narrower than it (a hole a frag made, or between two crates) | it stops at the gap, and comes out of it again |
| 2.7 | B shoots and punches the crate A drives | the crate is hit as its own shape |
| 2.8 | A: P away from the crate | it is a loose crate again, falls, solid (a skill moves it, walking does not) |
| 2.9 | A: die while driving the crate | the crate is a loose crate again; A comes back as itself |
| 2.10 | A: west of the spawn, the crate hanging under the beam and the door on its post: punch or push each (the physics gun) | the crate swings on its rope and stays under the beam; the door turns about its post only; both the same on B's screen |

## 2b. The physics gun

`tools\playtest.ps1 -Add physgun` (slot 9 when it is free; the default starter pack fills the hotbar first, so it is in the bag: drag it onto the hotbar in the inventory screen, I)

| # | Do | Expect |
|---|---|---|
| 2b.1 | A: the gun out, hold the left button at a crate near, then at one far off; turn while holding | grabbed, it stays where it is (not pulled in or pushed out), held by the point the crosshair was on; it follows the crosshair at that distance, smoothly, on both screens (a little behind it: bodies move by the server's events), never jumping; held still in the air, it does not tremble |
| 2b.2 | A, holding: the wheel up and down | it goes further and comes nearer (1.5 m to 40 m); the camera does not zoom meanwhile |
| 2b.3 | A, holding: hold E and move the mouse | the crate turns with the mouse (left, right, up, down) and the view holds still; let go of E: the view turns again, the crate keeps the way it faces |
| 2b.4 | A, holding: the right button | the crate stays where it is, in the air, on both screens; A holds nothing (still holding the left button: the wheel zooms again; pressed again, it grabs); walking into it, a blast, a bat: it does not move |
| 2b.5 | A: R at the frozen crate | it falls |
| 2b.6 | A: freeze two crates, then R twice quickly, looking away | both fall |
| 2b.7 | A, holding: flick the mouse and let go | the crate flies on with its speed |
| 2b.8 | A: hold the left button at B, at the floor | nothing is grabbed (players and the level cannot be) |
| 2b.9 | A: the left button, the right button, R and R twice, each at the sky | no sound; holding the left button, the wheel still zooms |
| 2b.10 | A: R at a crate that is not frozen | nothing happens, no sound |
| 2b.11 | B dies (its ragdoll lies there); A: hold the left button at its arm, then the right button | the arm comes up, the body hanging from it, on both screens; frozen, it stays in the air; R lets it fall |

## 2c. The tool gun

`tools\playtest.ps1 -Add toolgun,physgun` (slot 8; in the bag when the hotbar is full: drag it onto the hotbar, I)

| # | Do | Expect |
|---|---|---|
| 2c.1 | A: the gun out, [E] a few times | the HUD names each tool: weld, rope, elastic, axis, ball socket, no-collide, inflator, remover, duplicator, thruster, balloon, button, wheel, seat, then weld again |
| 2c.1b | A: hold [E], move the mouse toward a tool, let go | a ring of the tools in the middle of the screen while E is held (a tap shows none), the one pointed at yellow, the view still; letting go takes it; let go without moving: the tool stays |
| 2c.2 | A, weld: click a crate, then another | the second click joins them; push one (the physics gun): the other comes with it, as they were, on both screens |
| 2c.3 | A, rope: click a crate, then the ceiling or a wall high up | the crate hangs from where you clicked, by the point you clicked it at; pull it away: the rope holds it |
| 2c.4 | A, elastic: a crate to another | pulled apart, they spring back |
| 2c.5 | A, axis: click a crate (a wheel), then look at another's side and click it | the first turns on the second about the line you looked along |
| 2c.6 | A, ball socket; no-collide | the first swings every way on the second; with no-collide they pass through each other |
| 2c.7 | A, inflator: [LMB] at a crate, [RMB] at it | a quarter bigger, then smaller; it is drawn as big as it is (B sees it too), and stands on the floor as big |
| 2c.8 | A: [R] at a joined crate | its joints let go; [RMB] after a first click forgets it (a sound) |
| 2c.9 | A, remover: at a crate welded to another | it is gone on both screens; the other falls free |
| 2c.10 | A, rope: a dead B's hand, then the ceiling; then remover at its leg | the body hangs by its hand; the remover takes the whole body |
| 2c.11 | A: a crate made bigger (the inflator) and frozen (the physics gun: held, its [RMB]); duplicator: [RMB] at it, then [LMB] at the floor, a wall, the top of another crate | a copy each time, a round trip after the click, on both screens: as big, frozen, resting on what you looked at (not in it); the copies stay (a minute later too) until Z or the remover; past 100 of A's things the oldest goes (`--spawns-per-player`) |
| 2c.12 | A: weld two crates, copy one with the duplicator, then [Z] three times (any tool, or none in hand) | the copy goes, then the weld (the crates fall apart); the third takes what A made before (a ball its F threw), never the map's crates nor B's things |
| 2c.13 | A, thruster (tool 10): at a crate's side (it stands out of the face), then hold Y, then one on another crate's top (it stands up); balloon (tool 11): two at another crate's top | the crate goes away from the thruster's side (away from where you stood) while Y is held; the one on top pushes its crate down, on both screens (B's Y moves none of A's); the ballooned crate rises and floats off; Z takes the newest |
| 2c.14 | A, thruster on a crate's side; button (tool 12) on another crate. A: put the gun away (another slot), look at the button from near; then B does the same | with the gun in hand no prompt shows over anything; put away, `[E]  Press Button` shows on the button while A looks at it from within 2.5 m (gone when A looks away or steps back); E: A's thruster fires until the next E; B's E on A's button does the same (it is A's key) |
| 2c.15 | A, wheel (tool 13): two on each long side of a crate (or a plank), low on the side | each stands out of the side, turning about the side's normal; the crate stands on them; pushed (the physics gun, a walk into it), it rolls along on them (nobody sits in a seat on it), on both screens; Z takes the newest wheel |
| 2c.16 | A, a car: a plank (or a crate), four wheels low on its long sides (tool 13), a seat on top (tool 14, facing along the plank). A: put the gun away, E on the seat; then W, S, A, D; then jump. B: E on the seat while A sits | A sits on the seat and rides with it; W drives the car toward the seat's front, S back, A and D turn it (the wheels on one side drive, the others hold back), no key: it holds still; on both screens; jump: A stands on top of the seat and the wheels turn free; B cannot sit while A does |
| 2c.17 | A: T, `/spawn buggy`, Enter, looking at the floor ahead; put the gun away, E on its seat, drive; then Z (or the remover at a wheel) | a blue buggy, whole, resting on its wheels (they ride up and down a little), facing the way A looked; W and S drive it, A and D steer its front wheels (it turns as a car, not a tank), no key: it holds still; B: E on its blue seat: B rides beside A, B's keys drive nothing; Z (or the remover at any part) takes all of it at once |

## 2d. A mod's kinds

`tools\playtest.ps1 -Map "" -Add physgun` (the built-in sandbox: no spawnable kind of its own)

| # | Do | Expect |
|---|---|---|
| 2d.1 | A: F with empty hands, a few times | a crate, a beach ball or a plank each time (the props mod's kinds), drawn as their scenes on both screens; the ball bounces |
| 2d.2 | B: the physics gun, a plank onto a crate | a seesaw: it tips as a body, as a map's plank would |

## 2e. /spawn

`tools\playtest.ps1` (the default mods)

| # | Do | Expect |
|---|---|---|
| 2e.1 | A: T, `/spawn`, Enter | A alone reads what there is, in a few lines; B reads nothing |
| 2e.2 | A: `/spawn crate`, `/spawn Beach Ball`, `/spawn bugy`, each looking at the ground a few metres off | each stands where A looked, on both screens, the buggy on its wheels, its front away from A; A reads its name (`vehicles.buggy` for the misspelled one) |
| 2e.3 | A: `/spawn buggy` looking at its own feet, then at a near wall, then at the sky | it stands clear of A: on the ground ahead, against the wall, on the ground ahead |
| 2e.4 | A: `/spawn rifle` | a rifle lies an arm's length ahead until someone's E |
| 2e.5 | A: `/spawn nonsense`, `/fly`, then six `/spawn crate` at once | only A is told: nothing is called that; no such command, and which there are; to slow down |

## 3. Another character

`tools\playtest.ps1 -Character critter`

| # | Do | Expect |
|---|---|---|
| 3.1 | Both join | both are critters, drawn and animated as the critter (M216, M217) |
| 3.2 | A: the bat, the pistol, a grenade (H) | the critter does not hold them in a hand it lacks; skills (the fist's jab, the dash) still work (M219); the grenade is thrown (M238) |
| 3.3 | Kill B | no ragdoll (the critter has none): B goes, then comes back (M219) |
| 3.4 | A shoots B's tail, then its head | the hit zones are the critter's |

## 4. Waves of NPCs

`tools\playtest.ps1 -Add waves`, then `-Add waves -Option waves.first=32`

| # | Do | Expect |
|---|---|---|
| 4.1 | Wait | NPCs stand up on a ring, find their way around the walls and the tower to the nearest of A and B, and jab (M227 to M229) |
| 4.2 | Fight them | they are hurt, killed (ragdolls), credited to whoever killed them; the next wave comes, bigger (M224) |
| 4.3 | Blow a hole in a wall with a frag | NPCs still find a way (they do not know about the hole: the mesh is not mended, known) |
| 4.4 | B mid-wave: Esc, Leave server, then join again from the menu's recent servers | B joins into the wave from a snapshot: NPCs where they are, nothing missing, no desync |
| 4.5 | With 32 NPCs: F1 | the frame rate holds; rollbacks do not pile up |
| 4.6 | After the session: watch its view file to the end (the command is printed) | it plays to the end without a crash |

## 5. The hybrid network model

`tools\playtest.ps1` (the hybrid is the default since 2026-11-01). Then the same with `-NetModel inputs` to compare.

| # | Do | Expect |
|---|---|---|
| 5.1 | Both join, F1 | `net_model hybrid`; the round trip about 150 ms; rollbacks count up about 30 a second (each a state taken); checksums count up, no desyncs; the confirmed tick (the physics') 15 to 25 behind the tick |
| 5.2 | A: walk, run, jump, turn, dash | as instant as in the inputs model; no shaking or snapping back |
| 5.3 | A punches and shoots B | A's own punches and shots play at once; B is pushed and hurt a round trip later on A's screen (the server decides) |
| 5.4 | B watches A move | smooth, a little behind (A is drawn where the server had A, at the physics' time) |
| 5.5 | Kill B; a frag at `BrickWall` | the ragdoll and the wall's pieces look the same on both screens, a little late |
| 5.6 | A: wade through `BallA`, `BallB`; walk into `CrateA` | the balls scatter a round trip after A reaches them; the crate stops A like a wall |
| 5.7 | A takes over a body (possess), drops an item, picks one up | no desync; the dropped item lands a round trip later |
| 5.8 | Compare with `-NetModel inputs` | write down what felt better or worse |

## After every session

- The script's verdict: the replay verified (no desyncs), the games exited cleanly, the logs clean.
- Anything odd: the session's folder and a line here or in the roadmap's step 1.
