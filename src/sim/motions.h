#pragma once

// Motions: what a mod adds to how players move (a dash, a double jump, flight, a grappling hook),
// run by the simulation.
//
// A mod's rules run on the server, and what they decide reaches a client a round trip later, as
// commands. That is too late for movement: a dash has to start on the tick of the press, in the
// player's own prediction. So a motion is not a rule that runs somewhere: it is data every
// simulation runs, the way a character's state machine is (anim_graph.h). It is authored in Godot
// (a rules sheet's motion blocks), compiled to text by the server from the mod's sheets (and the parts
// of the scene they name, motions/<set>.cfg in the mod's item: M294), sent to every client in the
// schema, and compiled against it. The input is what a client already
// simulates ahead, so a motion is predicted and rolled back like walking is.
//
// A motion is a trigger and what it does.
//
// The trigger:
//   when        press: an action goes down, one a mod declared ("dash") or the engine's "jump" /
//               "sprint". while: for as long as its condition holds (flight, a glide). event: a mod
//               event recorded at the player this tick (a server mod's Emit: a stun)
//   if          a condition, in the expression language, over what a state machine reads (speed,
//               grounded, airborne_time, vertical_speed, board fields, item kinds, stances, events)
//               and held.<action>, pressed.<action>, linked
//   cooldown    seconds between two uses
//   uses        how many before a refill: on the ground, or some seconds after the last use
//   duration    how long a press or an event keeps it on
//   until       a condition that ends it; with one, a press keeps it on until the condition holds
//               (pressed.grapple: the next press)
//
// While it is on:
//   param       movement parameters the player has (friction 0, airborne 1)
//   force       a lasting push on a target: an acceleration, a force (divided by the target's mass)
//               or a velocity to approach, along a frame, ramped in over some seconds. It can react:
//               the other end is pushed the other way with the same momentum
//   link        a rope from the player to a target: neither end goes further out than its length.
//               What the rope takes from one it gives the other, by their masses
//
// When it starts:
//   probe       a line along the look at what is under the crosshair, up to a range. It flies there
//               at a speed and takes hold. The motion happens only if the line finds something, and
//               is on from the moment it holds until what it holds on to is gone. It may hold only
//               some things (holds: level, bodies, players); anything else stops it
//   impulse     a change of a target's velocity along a frame, added or replacing a part of it
//   change      board fields of the player: dash.charges -= 1 (in a while motion, += and -= are per
//               second and = is set when it starts)
//   emit        a mod event at the player: looks react to it, state machines enter on it, server
//               mods hear it
//
// Steps (a sheet's ability: docs/sheets.md):
//   step        what comes after the step before: it starts once its wait is over (`after` seconds
//               since the step before started, then `when` its condition holds), at the earliest the
//               tick after. With `within`, a wait that takes longer gives up: the step's timeout step
//               runs (once statements only) and the motion ends; without one, it just ends
//   guard       the statements below it count only if its condition held when the step started (a
//               sheet's if / else), decided once, so a lasting one holds for the whole step
//   end         the motion ends after this tick
// A motion with steps is on until it ends: its `duration`, its `until`, an `end`, a timeout, or
// its last step's longest `for` (a move's seconds) run out. Without steps it is as it always was.
// Its once statements (impulses, launches, changes, emits) happen when their step starts; its
// lasting ones (forces, links, parameters) act while it is the step (a parameter: for its seconds).
//
// A target is who an effect acts on: the player itself, what the motion's probe found, or the
// entity a field of the player names (a NetId a server mod wrote there: who it is bound to).
//
// The rules stay the mod's: it declares the action and the fields, and decides who may (a field
// the condition reads, an item the player has to hold). The motion is the mechanism it switches on.

#include "anim_graph.h"
#include "components.h"
#include "mod_schema.h"
#include "move_params.h"

#include <memory>
#include <string>
#include <vector>

namespace cb
{

// Who an effect acts on.
struct MotionTarget
{
	enum class Kind : uint8_t
	{
		Self = 0,  // the player the motion runs for
		Hit = 1,   // what the motion's probe found (nothing, when that is the world)
		Field = 2, // the entity whose NetId is in a field of the player (0, or gone: nobody)
		Found = 3, // inside a find: each thing it found, in turn
		Set = 4,   // every entity of a set of the player's (Motion::sets): fields holding NetIds
	};
	Kind kind = Kind::Self;
	uint16_t slot = 0; // Kind::Field: the board slot; Kind::Set: the set (Motion::sets)
	bool known = true; // false: the field is not one a mod declares, so the effect does nothing
	// Kind::Field: where a line met what it holds, in its own frame: the slots of the floats
	// FIELD.at.x, .y, .z (a sheet declares them for a field of one body), -1: none (its centre).
	int16_t at[3] = { -1, -1, -1 };
};

// A direction, as the player has it. Every effect's is the player's own, whoever it acts on.
enum class MotionFrame : uint8_t
{
	Look = 0,	// where the camera looks, pitch included
	Move = 1,	// where the movement input points (camera-relative); the facing when there is none
	Facing = 2, // where the body faces
	Up = 3,
	World = 4, // `direction`, as given
	To = 5,	   // from the player toward the target (what the probe found; the entity a field names)
	Away = 6,  // inside a find: from where the player is out to what it found, along the ground
	Marker = 7, // `direction` as drawn in the scene (a marker's forward), turned with the look
	// (M290) From the target to a point (MotionEffect::toward): the owner (a pull), a point along the
	// look, where the cast holds.
	Toward = 8,
	Across = 9, // the look's right, along the ground (a body turned about it: its far side up)
};

// A place in the world a line happens at (M290: a sheet's "at POINT", "toward POINT"), worked out
// when it acts.
struct MotionPoint
{
	enum class Kind : uint8_t
	{
		Owner = 0, // the owner's feet (a find's shape around them, as drawn); toward: its chest
		Look = 1,  // `distance` metres along the look from the chest, stopped short of the level
		Hit = 2,   // where the motion's cast holds (none: the line does nothing)
	};
	Kind kind = Kind::Owner;
	float distance = 0.0f;
	int16_t distanceExpr = -1; // (Motion::exprs; -1: `distance`)
};

struct MotionEffect
{
	enum class Kind : uint8_t
	{
		Impulse = 0, // once, when the motion starts
		Force = 1,	 // every tick it is on
		Link = 2,	 // every tick it is on
		Launch = 3,	 // once, when the motion starts: an item of a kind is thrown into the world
		Follow = 4,	 // every tick it is on: the player is carried along a path (Motion::paths)
		// (The physics gun's.) Once, when its step starts, in the order of the lines: what is
		// first along a line from the player put in a field (`target`: the field; `speed`: how far;
		// `holds`, `frame`); a body made still where it is (static: nothing moves it) or let go again;
		// the target's NetId kept in a set of the player's (`set`), or taken out.
		Pick = 5,
		Freeze = 6,
		Unfreeze = 7,
		Keep = 8,
		Drop = 9,
		// Every tick it is on: a body's turning, by the player's mouse while a motion takes it (yaw about
		// up, pitch about the look's right), at up to `speed` degrees a second; no mouse: it turns not
		// at all (it keeps the way it faces).
		Spin = 10,
		// (A loose body's authority.) Once, when its step starts, in the order of the lines, on a
		// loose body (dynamic or frozen; PhysicsEventType's Place, Orient, Scale): put somewhere at once
		// (`to`: its centre at the point `toward`; else moved `strength` metres along `frame`), turned
		// at once (`to`: as the player's look or facing is, `frame`; else `strength` degrees about the
		// axis `frame` is, by the right hand's rule), made `strength` times as big as made.
		Place = 11,
		Orient = 12,
		Scale = 13,
		// Once, when its step starts: the target joined to `other` (a field's body; `toAim`: what the
		// player's aim meets within `range`, a loose body or the level) as `joint` says (BodyJoint),
		// each held where a line met it (MotionTarget::at; the aim: where it meets it), else at its
		// centre; a rope's or a spring's `length` (0: as far apart as they are), a spring's
		// stiffness `strength`, a hinge's axis `frame`. Unjoin: every joint of the target let go.
		Join = 14,
		Unjoin = 15,
		// Once, when its step starts: a loose body gone (its joints with it; a field naming it emptied).
		Despawn = 16,
		// Once, when its step starts, on the server: an entity made where the player's aim meets
		// something within `range` (resting on it), else that far along the aim: one of a kind (the
		// map's, `mapKind`; a mod's item, `itemKind`), or a copy of the target's body (`copy`). The
		// player's (the server's caps); gone after `seconds` (`lives`; else the server's lifetime).
		Spawn = 17,
		// An entity's own (M325.1): its owner's key (`itemKind`: the action) pressed (`to`) or let go
		// of: the entities its owner made whose sheets start on that key run those abilities (a button
		// is a key).
		OwnerKey = 18,
		// An entity's own (M325.2): its axle (the hinge it was put on: `spawn ..., on axle`) driven at
		// `speed` degrees a second about its own +Z, relative to what it is on, with up to `strength`
		// newton-metres, the ticks its line acts; the others it turns free.
		Motor = 19,
		// An entity's own (M325.3, a seat's `seat user`): the player who used it sits in it, if it is free.
		Sit = 20,
	};
	enum class Replace : uint8_t
	{
		None = 0,		// the impulse is added to the velocity
		Vertical = 1,	// the vertical speed is cleared first (a jump in the air is the same jump)
		Horizontal = 2, // the horizontal velocity is cleared first
		All = 3,
	};
	enum class Push : uint8_t
	{
		Acceleration = 0, // `strength` m/s^2, whatever the target weighs
		Force = 1,		  // `strength` newtons: a heavy target answers slowly
		Velocity = 2,	  // toward `speed` m/s along the frame, at up to `strength` m/s^2
	};

	Kind kind = Kind::Impulse;
	MotionTarget target;
	MotionFrame frame = MotionFrame::Move;
	b3Vec3 direction = { 0.0f, 1.0f, 0.0f }; // MotionFrame::World
	// Impulse: m/s. Force: see Push.
	float strength = 0.0f;
	Replace replace = Replace::None;
	Push push = Push::Acceleration;
	// Force. Acceleration, Force: the speed along the frame past which it pushes no more (0: none).
	// Velocity: the speed it brings the target to.
	// Impulse (M292, a sheet's "top"): the change of velocity it gives at most, m/s (0: none): a
	// momentum's on something light.
	float speed = 0.0f;
	float ramp = 0.0f;	// Force: seconds from nothing to full strength
	// Force: the other end (the player, or what the probe found) is pushed back. Link: the rope pulls
	// both ends by their weights; off, the player alone (what it holds is as if it were the world).
	bool react = false;
	// Link. The rope's length in metres; 0: the distance when the motion's probe takes hold.
	float length = 0.0f;
	float reel = 0.0f; // metres of rope taken in a second
	// Launch. The item kind thrown (schema index; `known` false: no mod declares it, nothing is
	// thrown), at `strength` m/s along the frame with `lift` m/s upward added and the player's own
	// velocity, from `ahead` metres in front of where its look starts. It is removed after
	// `seconds` (0: it stays, like anything dropped).
	uint16_t itemKind = 0;
	bool known = true;
	// Not a new one: the copy of that kind the player carries (the one in a hand first, else the
	// lowest slot's), its fields and all; none carried, nothing is thrown.
	bool carried = false;
	float lift = 0.0f;
	float ahead = 0.7f;
	// Launch: its lifetime; Follow: how long its path takes; Force: how long it acts from when its step
	// starts (0: while it is the step).
	float seconds = 0.0f;
	// The step's guard it is under (MotionStep::guards), -1: none.
	int8_t guard = -1;
	// Impulse, Force, Launch: its strength (a launch's speed) as an expression, read when it acts
	// (Motion::exprs; -1: `strength`).
	int16_t strengthExpr = -1;
	// The other amounts as expressions, read when it acts (-1: the number above): a force's `speed`,
	// a link's `length` and `reel`, a launch's `lift`, `ahead` and `seconds`.
	int16_t speedExpr = -1;
	int16_t lengthExpr = -1;
	int16_t reelExpr = -1;
	int16_t liftExpr = -1;
	int16_t aheadExpr = -1;
	int16_t secondsExpr = -1;
	// Its direction turned after its frame gives it: by a heading (right is positive) and a pitch (up
	// is positive), as cosines and sines worked out once, the same on every machine.
	bool turned = false;
	float yawCos = 1.0f, yawSin = 0.0f, pitchCos = 1.0f, pitchSin = 0.0f;
	// Launch: where it starts, a marker's place in the player's frame (its feet, forward +Z), turned
	// with its heading; without one, ahead of where its look starts.
	bool fromMarker = false;
	b3Vec3 from = {};
	// Follow: the path (Motion::paths), over `seconds`.
	int16_t path = -1;
	// Impulse: `strength` is momentum (N s), shared out by what the target weighs, not a change of
	// velocity whatever it weighs.
	bool momentum = false;
	// MotionFrame::Toward: the point (M290).
	MotionPoint toward;
	// Impulse (a sheet's "throw ... marks EVENT for S", M290): a body thrown is marked as the owner's
	// for `markSeconds`: a player it strikes in that time has `markEvent` said (A the thrower, B the
	// one struck, its value the speed). -1: no mark.
	int16_t markEvent = -1;
	float markSeconds = 0.0f;
	// In a find's or a grab's lines: its condition (MotionFind::onlys), decided for each thing found;
	// -1: none (M290: an if under a find).
	int8_t only = -1;
	// Pick: what it may take (kProbeHolds bits). Keep, Drop: the set (Motion::sets).
	uint8_t holds = 0;
	int8_t set = -1;
	// Place, Orient: to a point, a way to face (else by an amount).
	bool to = false;
	// Join: how, and with what.
	uint8_t joint = 0;
	MotionTarget other;
	bool toAim = false;
	float range = 0.0f;
	// Spawn: a kind of the map by its name (Fnv32; 0: none), or a copy of `target`; how long it
	// lasts said (`seconds`), or the server's.
	uint32_t mapKind = 0;
	bool copy = false;
	bool lives = false;
	bool welded = false; // (to what the aim met, as it is put there)
	bool axle = false;	 // (on an axle instead: a hinge along the face's normal, through its centre: a wheel)
	bool upright = false; // (welded, but upright and turned as the player looks: a seat)
};

// A direction turned as an effect says (MotionEffect::turned).
b3Vec3 MotionTurn( const MotionEffect& effect, b3Vec3 direction );

// What a probe may hold on to: the level (anything static: map pieces, a static entity, a wall that
// breaks), bodies (props, items lying about, rubble, ragdolls), characters (a player's, an NPC's), and
// of those the players' alone (a character a person drives: GMod's IsPlayer; bots too).
inline constexpr uint8_t kProbeHoldsLevel = 1;
inline constexpr uint8_t kProbeHoldsBodies = 2;
inline constexpr uint8_t kProbeHoldsCharacters = 4;
inline constexpr uint8_t kProbeHoldsPlayers = 8;
inline constexpr uint8_t kProbeHoldsAll = 15;

// A motion slot's untilTick for one that lasts until something ends it.
inline constexpr uint32_t kForever = 0xFFFFFFFFu;

// How many guards (a sheet's if / else) a step may have: a bit each in its slot.
inline constexpr int kMotionGuards = 16;
// How many steps a motion may have.
inline constexpr int kMotionSteps = 64;

// Where a find's shape turned as the player looks (MotionFrame::Look) pitches about: a point this
// far up from its origin, the chest, as a sheet draws a body (the fist's box is 1 m up).
inline constexpr float kFindLookPivot = 1.0f;

// How many bodies a grab holds at once (M290), and a thrower's marks out at once.
inline constexpr int kGrabMost = 8;
inline constexpr int kThrownMarks = 8;

// A find (a sheet's "find SHAPE"): everything the shape overlaps when its step starts, each in turn,
// nearest first. Its shape is in the player's frame (its feet, forward +Z), turned as `frame` says.
struct MotionFind
{
	// A convex piece of the shape: points (a sphere one, a capsule two, a box eight, a hull its own)
	// and a radius around them.
	struct Piece
	{
		std::vector<b3Vec3> points;
		float radius = 0.0f;
	};
	std::vector<Piece> pieces;
	MotionFrame frame = MotionFrame::Facing; // Facing, Look (with the pitch) or World (not turned)
	uint8_t who = kProbeHoldsCharacters | kProbeHoldsBodies; // characters (or players alone), bodies (kProbeHolds bits)
	bool self = false;								   // the player itself may be found
	uint8_t most = 16;								   // at most this many, the nearest
	int8_t guard = -1;
	// (M290) Where its shape is: around the owner's feet (as drawn), or moved to a point (its shape's
	// own offset kept: about the point instead). Players before bodies, the nearest of each first
	// (none found: the bodies). A grab: what it finds is held while its step lasts (at most
	// kGrabMost): its lasting lines (forces) act on each every tick, its once lines when the step
	// starts; a held body lets go once it is further from the shape's middle than the shape's own
	// size, and the shape takes others in while it holds fewer than it may.
	MotionPoint at;
	bool charactersFirst = false;
	bool grab = false;
	// (M292) Only what the level does not hide from its place: a line from a little above the place
	// to each thing (its middle) that nothing static stops (a blast behind a wall does nothing).
	bool inSight = false;
	// Its lines' conditions (an if under it), each decided for each thing found: a bit each.
	std::vector<AnimExpr> onlys;
	// What it goes through instead of a shape: a set of the player's (Motion::sets; -1: none), as the
	// tick found it, its entities in the order of its fields.
	int8_t fromSet = -1;
	// What it found kept in a set of the player's, or taken out of it (Motion::sets): added while the
	// set has room and does not hold it (a body the player threw is out of its hands while its mark
	// lasts), or its field emptied.
	struct Keep
	{
		int8_t set = -1;
		bool add = true;
		int8_t only = -1;
	};
	std::vector<Keep> keeps;
	// What happens to each: impulses (on what it found, unless they say), emits (with what it found,
	// at it), and movement parameters given to a player it found for their seconds.
	std::vector<MotionEffect> effects;
	struct Emit
	{
		int event = -1;
		int8_t only = -1;
	};
	std::vector<Emit> emits;
	struct Move
	{
		uint8_t param = 0;
		float value = 0.0f;
		float seconds = 0.0f;
		int16_t expr = -1; // its value as an expression, read for each thing found (-1: `value`)
		int8_t only = -1;
	};
	std::vector<Move> moves;
	// Changes of the owner's fields, once for each thing found (a count of what was hit).
	struct Change
	{
		uint16_t slot = 0; // board slot of the owner's field
		BoardType type = BoardType::Int;
		uint8_t op = 0; // MotionStep::ChangeOp: set, add, subtract
		float value = 0.0f;
		int16_t expr = -1; // its value as an expression, read for each thing found (-1: `value`)
		bool item = false; // a field of the motion's item (M287: the bat's heat when it hits)
		int8_t only = -1;
	};
	std::vector<Change> changes;
	// Statuses on each player it found (M288): status, seconds (a number or an expression).
	struct Apply
	{
		int status = -1;
		float seconds = 0.0f;
		int16_t expr = -1;
		int8_t only = -1;
	};
	std::vector<Apply> applies;
	// How far out along the ground its shape reaches from the player (its points and radius): what
	// "reach" is a share of.
	float extent = 0.0f;
	// Its shape's middle (the mean of its points, in the player's frame) and how far its farthest
	// edge is from it: a grab lets go past twice that (M290).
	b3Vec3 middle = {};
	float size = 0.0f;
};
inline constexpr int kFindMost = 16;

// A number a statement says: as written, or an expression read when it acts (Motion::exprs).
struct MotionValue
{
	float number = 0.0f;
	int16_t expr = -1;
};

struct MotionStep
{
	enum class ChangeOp : uint8_t
	{
		Set = 0,
		Add = 1,
		Sub = 2,
	};
	struct Change
	{
		uint16_t slot = 0; // board slot of the player's field
		BoardType type = BoardType::Int;
		ChangeOp op = ChangeOp::Set;
		float value = 0.0f;
		int8_t guard = -1;
		int16_t expr = -1; // its value as an expression, read when it happens (-1: `value`)
		bool item = false; // a field of the motion's item, not the player's (M287: "item:FIELD")
	};
	struct Param
	{
		uint8_t param = 0; // MoveParam
		float value = 0.0f;
		float seconds = 0.0f; // from when the step starts; 0: while it is the step
		int8_t guard = -1;
		// Its value as an expression (-1: `value`): read when its step starts and kept for as long as
		// it holds (MoveValues: the mover has no expression's inputs at hand).
		int16_t expr = -1;
	};
	// A status applied (M288: "apply stunned for 0.8"): on the owner, or in a find on each player it
	// found. Its seconds a number or an expression.
	struct Apply
	{
		int status = -1; // schema status; -1: no mod declared it
		MotionValue seconds;
		int8_t guard = -1;
	};
	struct Emit
	{
		int event = -1; // schema event; -1: no mod declared it (nothing is emitted)
		int8_t guard = -1;
		// Its value (M287: "emit EVENT value V"): the event record's, read when it happens. -1: none.
		int16_t valueExpr = -1;
		float value = 0.0f;
	};

	// How it is reached (not the first step): `after` seconds since the step before started, then
	// when `wait` holds. `within`: seconds after which the wait gives up (0: never).
	AnimExpr wait;
	std::string waitText; // (as written: for the debug HUD)
	float after = 0.0f;
	float within = 0.0f;
	bool timeout = false; // the step a wait that gave up runs: once statements, then the motion ends
	// A wait that gives up goes on: after `within` without its condition the step starts anyway (a
	// sheet's "wait for X or S", M287), instead of the timeout or the end.
	bool goOn = false;
	int next = -1;		  // the step after this one (-1: the last)
	int onTimeout = -1;	  // this step's timeout step, when its wait gives up (-1: the motion ends)
	float length = 0.0f;  // its longest parameter's seconds: how long a last step keeps the motion on

	std::vector<AnimExpr> guards; // decided when the step starts: a bit each in the slot
	std::vector<Param> params;
	std::vector<Change> changes;
	std::vector<Emit> emits;
	std::vector<Apply> applies;		   // statuses on the owner (M288)
	std::vector<int8_t> ends;		   // an "end" each, under a guard (-1: none)
	std::vector<MotionEffect> effects; // in the order of the nodes
	std::vector<MotionFind> finds;	   // after its effects
	// Walls broken where the owner is (a sheet's "break"): those within `radius` (metres) lose the
	// pieces that near, flung at `speed`, staying `seconds` (0: for good).
	struct Break
	{
		MotionValue radius, speed, seconds;
		int8_t guard = -1;
		MotionPoint at; // (M290) where: the owner, or a point
	};
	std::vector<Break> breaks;
	std::vector<int8_t> removes; // an item's "remove self" each, under a guard
	// What it does again and again (a sheet's "every S": the lines after it): once when the step
	// starts and every `every` seconds while it is the step, as long as it is (M295: no count; a
	// repetition costs only its own tick). Its once statements
	// only (changes, emits, impulses, launches, finds, breaks); its guards are this step's.
	float every = 0.0f; // (0: every tick)
	std::vector<MotionStep> repeats; // empty, or one
	// Another motion of its set started now (as if it were asked: its cooldown, uses, condition and
	// what blocks it still hold) or stopped now; one stopped does not start again until its stop's
	// condition holds (Motions::stops; none: it may start again at once).
	struct Order
	{
		std::string name;	 // as written: the motion's node name in the set
		int16_t motion = -1; // (CompileMotions: its index; -1: none)
		bool stop = false;
		int16_t condition = -1; // a stop's condition (Motion::stopConditions, then Motions::stops)
		int8_t guard = -1;
	};
	std::vector<Order> orders;
};
inline constexpr float kMotionMomentumLimit = 100000.0f; // N s

// Whether a step's repeat happens on `tick` (its step started at `stepStart`).
bool MotionRepeatsNow( const MotionStep& step, uint32_t stepStart, uint32_t tick, uint32_t tickRate );

struct Motion
{
	enum class When : uint8_t
	{
		Press = 0, // `action` goes down
		While = 1, // every tick `condition` holds
		Event = 2, // the mod event `trigger` was recorded at the player this tick
		Edge = 3,  // once, on the tick `edge` turns true (it was false on the tick before)
		// (M288) `action` comes up; comes up within `holdSeconds` of going down (a tap); is still down
		// `holdSeconds` after it went down (a hold: on that tick).
		Release = 4,
		Tap = 5,
		Hold = 6,
		// An entity's (M325.1): a player used it (its prompt: a Used event).
		Used = 7,
	};
	using ChangeOp = MotionStep::ChangeOp;
	using Change = MotionStep::Change;
	using Param = MotionStep::Param;

	std::string name; // "dash.moves/Dash": the set and the node
	When when = When::Press;
	int action = -1;  // When::Press. -1: no mod declared it, so it never happens
	int trigger = -1; // When::Event: the schema event. -1: no mod declared it, so it never happens
	AnimExpr edge;	  // When::Edge
	AnimExpr condition;
	std::string conditionText; // (as written: for the debug HUD)
	float cooldown = 0.0f;
	uint32_t uses = 0;			 // 0: no limit
	bool refillOnGround = false; // uses come back when the player stands
	float refillSeconds = 0.0f;	 // ... or this long after the last use (0: never by time)
	float duration = 0.0f;
	AnimExpr until; // ends it; with one (or a probe) a press keeps it on until then
	// A probe (When::Press and When::Event): thrown when the motion happens.
	bool probe = false;
	float probeRange = 0.0f;  // metres the line reaches
	float probeTravel = 0.0f; // m/s it flies at, traced tick by tick (a projectile); 0: it holds at once
	bool probeFacing = false; // thrown level along the body's facing (cast ... along facing), not the camera's look
	int holdEvent = -1;		  // schema event said where and when the probe takes hold; -1: none
	// Statuses on the player the probe takes hold of, when it does (M290: an apply under a cast).
	struct HoldApply
	{
		int status = -1;
		float seconds = 0.0f;
		int16_t expr = -1;
	};
	std::vector<HoldApply> holdApplies;
	// What it may hold on to (kProbeHolds bits). Something else in its way stops it: it holds nothing.
	uint8_t probeHolds = kProbeHoldsAll;
	// The motion happens whether its line holds something or not (a sheet's "let x = first ...": a miss
	// is an else, not a motion that does not happen). One that does not fly.
	bool probeOptional = false;
	// Its shape (a sheet's cast of a shape): points around the line's tip in the frame of the line
	// (forward +Z), and a radius around them. None: a line (a ray).
	std::vector<b3Vec3> probePoints;
	float probeRadius = 0.0f;
	// What it does, step by step: the first is what happens when it starts. Never empty.
	std::vector<MotionStep> steps = std::vector<MotionStep>( 1 );
	// The curves its expressions read ("curve(Falloff, reach)"), and the expressions its effects'
	// strengths are (MotionEffect::strengthExpr).
	std::vector<AnimCurve> curves;
	std::vector<AnimExpr> exprs;
	// The paths its follows carry the player along: points at even steps along them from where it
	// starts (0, 0, 0), in the player's frame (forward +Z).
	struct Path
	{
		std::string name;
		std::vector<b3Vec3> points;
	};
	std::vector<Path> paths;
	// Run by an item lying in the world, not by players (a sheet's "owner item"): its kind (schema
	// index; -1: the set is no item's, and it never runs). One step, once, when its event is said at
	// the item (its own expiry: "<kind>.expired").
	bool ownerItem = false;
	int itemKind = -1;
	// Run by an entity of a kind (a sheet's "entity KIND": "owner entity"), on every machine in the
	// physics world: its kind's name (Fnv32 of the set's name: the kind's). `runs while` on its own
	// fields every tick; `starts when KEY pressed|released` on its owner's key (an EntityKey event).
	bool ownerEntity = false;
	uint32_t entityKind = 0;
	// A player's motion that is an item's (M287: a sheet's "item KIND hand|carried" line, written when
	// its lines name the item's own fields): the copy of the kind in the hand, or the first carried
	// (`carried`), whose board "item:FIELD" reads and writes. -1: none.
	int heldKind = -1;
	bool heldCarried = false;
	// Sets of the player's it names (MotionTarget::Set, MotionFind::fromSet and keeps): each its fields'
	// board slots, NetIds or 0.
	std::vector<std::vector<uint16_t>> sets;
	// The fields of the player's (or of its item's) it keeps entities in: a field naming an entity that
	// is gone is emptied (Motions::entitySlots).
	std::vector<uint16_t> entitySlots;
	// What it does when it ends, whatever ends it (a sheet's "on end"): once statements only. Its guards
	// are decided then.
	bool hasEnd = false;
	MotionStep onEnd;
	// Its stops' conditions (MotionStep::Order), before CompileMotions numbers them among the server's.
	std::vector<AnimExpr> stopConditions;
	// While it is on, the player's mouse turns no camera and the wheel zooms nothing: their
	// movement goes in its input (PlayerInput::pointerX, wheel) for motions to read.
	bool takesPointer = false;
	bool takesWheel = false;

	// How skills meet (M288). As written, resolved for every motion of a server (CompileMotions):
	// what it is (tags), what keeps it from starting while it is on (a tag of a motion that is on, a
	// motion, or a status of the player's), what it ends when it starts (tags, motions), and the
	// cooldown it shares with every motion that names the same.
	std::vector<std::string> tagNames, blockedNames, cancelNames;
	std::string sharedCooldown;
	std::vector<uint16_t> tags, blockedTags, cancelTags; // tag numbers, in order (M295: no limit)
	std::vector<uint16_t> blockedMotions, cancelMotions, blockedStatuses;
	int16_t sharedGroup = -1;
	float holdSeconds = 0.25f; // Tap, Hold

	// On from when it starts until something ends it (its condition, what its probe holds going away,
	// a wait for its next step).
	bool Held() const
	{
		return when != When::While && ( ( probe && probeOptional == false ) || until.Empty() == false || steps.size() > 1 );
	}
	// What it does when it starts (and all it does, without steps).
	const MotionStep& First() const
	{
		return steps.front();
	}
};

// Every motion of a server, in the order of its sets and of the nodes in them: at most kMaxMotions
// (components.h MotionState has a slot for each).
struct Motions
{
	// The timer fields (BoardField::timer, M287): board slots that count down a second a second, a
	// player's (on its board) and the game's (on the global board).
	std::vector<uint16_t> entityTimers;
	std::vector<uint16_t> globalTimers;
	// The fields that start at a value (BoardField::start): a player's, set when it joins, and the
	// game's, set when it starts. Board slot, then the value as the board holds it.
	std::vector<std::pair<uint16_t, int32_t>> entityStarts;
	std::vector<std::pair<uint16_t, int32_t>> globalStarts;
	std::vector<Motion> list;
	// The board slots that hold entities (Motion::entitySlots): one naming an entity that is gone is
	// emptied before the motions run.
	std::vector<uint16_t> entitySlots;
	// The conditions of every motion's stops (MotionStep::Order): a stopped motion's slot names one.
	std::vector<AnimExpr> stops;
};

// Compiles one set's text against the schema, appending to `out`. An action, a field or an event
// that no mod declares is listed in `warnings` and does nothing (the motion never happens, the
// change is skipped, nothing is emitted); a malformed file fails with `error`. The editor's bake
// calls it with an empty schema to check the text.
bool CompileMotionSet( const std::string& set, const std::string& text, const ModSchema& schema, std::vector<Motion>& out,
					   std::string& error, std::string& warnings );

// The names of a schema's motions, in the order CompileMotions gives them ("dash.moves/Dash"): what
// "motion.<name>" in a condition is looked up in.
std::vector<std::string> MotionNames( const ModSchema& schema );
// The place of the motion a condition names ("dash.moves.Dash", or "Dash" when one motion has that
// node name). -1: none; -2: several have the node name.
int FindMotionByName( const ModSchema& schema, const std::string& name );
// True while MotionNames is at work (a condition compiled then is not to look a motion up).
bool ListingMotionNames();
// The motions of a player that are in effect at `tick`, by index, in order: all of them (M295: until
// then a mask of the server's first 64). `out` is cleared first.
void MotionsOnAt( const MotionState& state, uint32_t tick, std::vector<uint16_t>& out );
// The same as others see them: the first kMotionsOnShown.
MotionsOn ShownMotionsOn( const MotionState& state, uint32_t tick );

// A player's motion clock at `tick` (M296: MotionClock, sim/types.h).
void MotionClockAt( const Motions& motions, const MotionState& state, uint32_t tick, uint32_t tickRate, MotionClock& out );

// Every set of a schema. A set that does not compile is left out; motions past kMaxMotions too.
// Null when there are none.
std::shared_ptr<const Motions> CompileMotions( const ModSchema& schema, std::string& warnings );

// What one tick of motions needs to know about a player, besides its components.
// Why a motion that was asked to start (pressed, its event heard, its edge turned) did not: for the
// debug HUD's motion lines (Simulation::DescribeMotions). Not state: nothing reads it back.
struct MotionRefusal
{
	enum class Why : uint8_t
	{
		None = 0,
		Frozen = 1,		   // the player may not act
		On = 2,			   // it is on already, and held on
		Cooldown = 3,	   // its cooldown has not run out
		Uses = 4,		   // its uses are spent
		Condition = 5,	   // its condition does not hold
		NothingToHold = 6, // its cast found nothing
		Blocked = 7,	   // a motion that is on, or a status, blocks it (M288)
	};
	uint16_t motion = 0;
	Why why = Why::None;
};
const char* MotionRefusalText( MotionRefusal::Why why );

struct MotionInputs
{
	const PlayerInput* input = nullptr;
	uint8_t pressedButtons = 0; // engine buttons that went down this tick
	bool canAct = true;			// false: frozen. Nothing starts, but held keys are remembered
	bool down = false;			// its player died (or went down): every motion ends now, none starts
	uint32_t netId = 0;			// the player's: whose events a When::Event motion answers
	uint32_t tick = 0;
	uint32_t tickRate = 60;
	// What conditions read (the same values a state machine reads, as they are before this tick's
	// movement).
	const AnimGraphInputs* values = nullptr;
	// The motion whose probe holds on to something for this player (-1: none), and whether what it
	// holds on to is still there. The simulation's: it owns the ray and the hold.
	int held = -1;
	bool holdAlive = false;
	// Throws a motion's probe for this player: false when the line finds nothing (the motion then
	// does not happen, unless its probe is optional). `holdTick` is when it takes hold.
	bool ( *attach )( void* user, const Motion& motion, size_t index, uint32_t& holdTick ) = nullptr;
	void* user = nullptr;
	// Where to say why a motion asked to start did not (none: not said).
	std::vector<MotionRefusal>* refusals = nullptr;
	// The boards of what the player carries (M287), for its items' motions: the simulation's, which
	// writes back those `changed`.
	struct ItemBoard
	{
		uint16_t kind = 0;
		bool stowed = false;
		Blackboard board;
		bool changed = false;
	};
	std::vector<ItemBoard>* items = nullptr;
};

// A motion that is on this tick, for the simulation to apply its effects.
struct MotionActive
{
	uint16_t index = 0;
	bool started = false; // this is the tick its step took effect: impulses happen now
	bool ending = false;  // it ended: its end's statements (Motion::onEnd) happen now
};

// A motion slot's flags (MotionSlot::flags): it was in effect when its motion last ran (for its end's
// statements: only a motion that has them keeps it), and another motion asked it to start (an order).
inline constexpr uint8_t kSlotWasOn = 1;
inline constexpr uint8_t kSlotAsked = 2;
// Another motion stopped it this tick: its effects that were to apply this tick do not.
inline constexpr uint8_t kSlotHalted = 4;

// The tick a motion's current step took effect (the first: when the motion did, or its probe held).
uint32_t MotionStepStart( const MotionSlot& slot );
// Whether a statement under `guard` counts in the slot's step.
bool MotionGuardHolds( const MotionSlot& slot, int8_t guard );
// A status on a player until endTick (M288; the same one again: the longer stands), and whether it
// has one now.
void ApplyMotionStatus( MotionState& state, int status, uint32_t endTick, uint32_t tick );
bool HasMotionStatus( const MotionState& state, int status, uint32_t tick );
// A step's guards as they are now: a bit each (what a step's start decides).
uint16_t MotionGuardBits( const MotionStep& step, const AnimGraphInputs& values );
// A statement's number now, held within lo and hi.
float MotionValueOf( const Motion& m, const MotionValue& value, const AnimGraphInputs& values, float lo, float hi );
// An amount: `number`, or the motion's expression `expr` (-1: none) read now, within lo and hi.
float MotionAmount( const Motion& m, float number, int16_t expr, const AnimGraphInputs& values, float lo, float hi );
// An effect's strength now: its number, or its expression read against `values`, held within `limit`.
float MotionStrength( const Motion& m, const MotionEffect& effect, const AnimGraphInputs& values, float limit );
// Limits of an effect's strength: an impulse's m/s, a force's newtons or m/s^2.
inline constexpr float kMotionImpulseLimit = 200.0f;
// A body moved at once at most this far (m), turned at most this much (degrees), by one line.
inline constexpr float kMaxMotionPlace = 1000.0f;
inline constexpr float kMaxMotionTurn = 3600.0f;
float MotionForceLimit( const MotionEffect& effect );

// Decides the player's motions for one tick, before the mover: which start, which go on, which
// end. Changes `board` and appends the events they emit (`point` and `tick` are the caller's to
// fill in); `boardChanged` is set when a field was written. `active` gets the motions whose
// effects apply this tick, in order.
void RunMotions( const Motions& motions, const MotionInputs& in, MotionState& state, const Character& c, Blackboard& board,
				 bool& boardChanged, std::vector<ModEventRecord>& events, std::vector<MotionActive>& active );

// A find's change of its owner's field (once for each thing found), on `board`.
void ApplyFindChange( const MotionFind::Change& change, Blackboard& board );

// Lays the movement parameters of the motions that are on at `tick` over `params`, in order. A
// parameter whose value is an expression takes the value read when its step started (`read`; none
// there: it is left out).
void ApplyMotionParams( const Motions& motions, const MotionState& state, uint32_t tick, uint32_t tickRate, MoveParams& params,
						const MoveValues* read = nullptr );

// A frame's direction for a player (unit length). MotionFrame::To is the caller's: it is toward a
// target only the simulation can find. World and Marker take `world`: as it is, or turned with the look.
b3Vec3 MotionDirection( MotionFrame frame, b3Vec3 world, const Character& c, const PlayerInput& in );

// Where a path is a share `u` (0 to 1) of the way along it.
b3Vec3 MotionPathAt( const Motion::Path& path, float u );

// How much of a force is there `ticksOn` ticks after its motion took effect: 0 to 1.
float MotionRamp( const MotionEffect& effect, uint32_t ticksOn, uint32_t tickRate );

} // namespace cb
