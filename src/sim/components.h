#pragma once

// Simulation components. These are snapshotted as raw bytes for rollback and hashing, so:
// - trivially copyable, no pointers (Box3D ids are plain indices and are fine),
// - no implicit padding (padding bytes are not guaranteed to be copied, which would corrupt the hash).
// Every component must be registered in Simulation::RegisterComponents().

#include "small_list.h"
#include "types.h"

#include "box3d/id.h"
#include "box3d/math_functions.h"

#include <cstdint>
#include <cstring>
#include <type_traits>

namespace cb
{

// Stable identity across server, clients and rollbacks. Never use flecs entity ids for this.
struct NetId
{
	uint32_t value = 0;
};

struct Transform
{
	b3Vec3 position = { 0.0f, 0.0f, 0.0f };
	b3Quat rotation = { { 0.0f, 0.0f, 0.0f }, 1.0f };
};

struct Velocity
{
	b3Vec3 linear = { 0.0f, 0.0f, 0.0f };
	b3Vec3 angular = { 0.0f, 0.0f, 0.0f };
};

enum class ShapeKind : uint8_t
{
	Box = 0,
	Sphere = 1,
	Capsule = 2,
	// A convex hull: level pieces only, its points are the map's (LevelBox::hull); halfExtents are
	// its bounds, for what draws or tests it without the points.
	Hull = 3,
	// A triangle mesh and a height field: static level pieces only (Box3D's rule), their data the
	// map's (LevelBox::hull names it in LevelLayout::meshes / heightFields); halfExtents their bounds.
	Mesh = 4,
	HeightField = 5,
};

// Collision and presentation geometry.
// Box: halfExtents. Sphere: x = radius. Capsule: x = radius, y = half distance between centers (along Y).
// Hull: halfExtents its bounds (the points are elsewhere).
// scale: how many times as big as made a loose body is now (a sheet's b.scale): its shapes are, about
// its origin; halfExtents stay as made, and what draws it multiplies.
struct Shape
{
	ShapeKind kind = ShapeKind::Box;
	uint8_t reserved[3] = {};
	b3Vec3 halfExtents = { 0.5f, 0.5f, 0.5f };
	float scale = 1.0f;
};

struct PhysicsBody
{
	b3BodyId body = {};
	b3ShapeId shape = {};
};

struct Character
{
	b3Vec3 velocity = { 0.0f, 0.0f, 0.0f };
	float pogoVelocity = 0.0f;
	float facingYaw = 0.0f;
	PlayerSlot slot = 0; // (two bytes since M252)
	uint8_t grounded = 0;
	uint8_t prevButtons = 0;
	// Ticks since the character last left the ground (0 while grounded). Drives jump/fall/land.
	uint32_t airTicks = 0;
	// Ticks since landing. Lets presentation play a land clip deterministically.
	uint32_t groundTicks = 0;
	// Tick of the most recent jump, 0 if never.
	uint32_t lastJumpTick = 0;
	// Distance walked since the last footstep, and how many steps this character has taken.
	// Presentation plays a step whenever the count changes.
	float stepDistance = 0.0f;
	uint32_t stepCount = 0;
	// Set by a Kill command, cleared by Respawn. A dead character takes no input, has its body
	// disabled, and is not drawn (its ragdoll, if it left one, is a separate entity).
	uint8_t dead = 0;
	// Set by a Freeze command: movement and jump inputs are ignored (between rounds, in a cutscene).
	uint8_t frozen = 0;
	// Set by a Facing command: the body faces where the camera looks (a shooter's stance) instead
	// of turning toward where it walks (freelook, the default).
	uint8_t faceCamera = 0;
	uint8_t sprinting = 0; // (here since M252: the slot took its byte)
	// Times this character fell below the kill plane and was put back. Mods watch it to count the
	// fall as a death; the engine only rescues the character.
	uint32_t fallCount = 0;
	// The seat it sits in (M325.3: its NetId; 0: none): carried by it, the mover off; its movement
	// keys drive what is joined to the seat. Jump stands it up.
	uint32_t seat = 0;
};

// An entity made in the game, not the map (or the map's, with a lifetime): who made it and when it
// goes. A player's spawns, a launched or spawned item lying about, rubble, a body a player let go
// of. What a player made (owner != 0) counts against the server's caps, the oldest going first.
// (A corpse keeps its lifetime on its Ragdoll: nobody made it, the ragdolls have their own cap.)
struct Spawned
{
	uint32_t owner = 0; // NetId of the player that made it, 0 for none (the level, a break)
	uint32_t spawnTick = 0;
	uint32_t despawnTick = 0; // 0 = never
};

// What the body is doing between the ground and the air. The game's "jumped" and "landed" cues are
// its changes; a character's pose is its own state machine's business.
enum class AnimMode : uint8_t
{
	Locomotion = 0, // on the ground
	JumpStart = 1,
	Fall = 2,
	Land = 3,
};

// One layer of a character's baked state machine (sim/anim_graph.h), for characters that have one.
struct AnimGraphLayerState
{
	uint8_t state = 0;
	uint8_t previous = 0; // faded out over the first fadeLength seconds of `state`
	uint8_t started = 0;  // 0 until the graph first runs (a new or respawned player)
	uint8_t source = 0;	  // 0: the character's own layer; n: animation pack n-1's layer of that name
	float time = 0.0f;		   // seconds into the state's clip, or the phase [0, 1) of a blend space
	float previousTime = 0.0f; // the same for `previous`, still advancing while it fades
	float stateTime = 0.0f;	   // seconds since `state` started
	float fadeLength = 0.0f;
	float weight = 0.0f;		// the layer's weight, eased toward its weight expression
	float blend = 0.0f;			// a blend space's input this tick (x of a 2D one)
	float previousBlend = 0.0f; // and the fading state's
	float blendY = 0.0f;		// a 2D blend space's y
	float previousBlendY = 0.0f;
};

// A player's animation, as the simulation decides it: what its state machine reads (how it moves,
// where it looks, the stances mods set) and where each layer of the machine is. Poses are sampled
// from it with ozz, on clients and on the server's hit tests alike. Times are in seconds and
// independent of clip data, so the simulation never depends on asset files.
struct AnimState
{
	AnimMode mode = AnimMode::Locomotion;
	// Set by an Aim command (a mod: "the pistol is out"): the pose turns the character's aim chain
	// toward aimYaw / aimPitch, on every client and on the server's hit tests alike.
	uint8_t aiming = 0;
	// The legs walk backwards: moving away from where it faces.
	uint8_t legsBackward = 0;
	// How much the upper body follows the camera's pitch, 0 to 255: it rises while the character
	// faces the camera (Character::faceCamera, a mod's FaceCamera) and falls back in freelook, so
	// drawing a weapon while looking down bows the character over a moment instead of at once. The
	// pose bends the character's look chain by aimPitch times this.
	uint8_t look = 0;
	float modeTime = 0.0f;	  // seconds since `mode` started
	float groundSpeed = 0.0f; // smoothed horizontal speed (m/s)
	float aimYaw = 0.0f;	  // where the player looks, relative to the body's facing (radians, [-pi, pi))
	float aimPitch = 0.0f;	  // radians, up is positive
	// How far the hips turn from the body's facing toward the direction of travel, in [-pi/2, pi/2]
	// (the spine turns back, so the upper body keeps facing). Zero when walking straight ahead.
	float legYaw = 0.0f;
	// Per layer: the stance a mod set (0 = none). A state machine reads them by name ("pistol").
	SmallList<uint8_t, 4> stances;
	// Smoothed ground velocity in the body's frame (m/s): along its facing, and to its right. Blend
	// spaces of directional clips (strafing) read them.
	float moveForward = 0.0f;
	float moveRight = 0.0f;
	// The state machine's layers.
	SmallList<AnimGraphLayerState, 4> graph;

	bool operator==( const AnimState& ) const = default;

	size_t Layers() const
	{
		return stances.size() > graph.size() ? stances.size() : graph.size();
	}
};

// A player has as many layers as the server says (SimConfig::layers), so in a simulation, and
// wherever it is sent or compared as words, an AnimState is a block of bytes for that many: what
// comes before the stances, a stance per layer (up to a whole word), the two speeds, then the
// layers. A whole number of 32-bit words.
inline constexpr size_t kAnimStateHead = 24;

inline size_t AnimStanceBytes( size_t layers )
{
	return ( layers + 3 ) & ~size_t( 3 );
}

inline size_t AnimStateBytes( size_t layers )
{
	return kAnimStateHead + AnimStanceBytes( layers ) + 8 + layers * sizeof( AnimGraphLayerState );
}

inline void PackAnimState( const AnimState& s, size_t layers, uint8_t* out )
{
	std::memset( out, 0, AnimStateBytes( layers ) );
	out[0] = uint8_t( s.mode );
	out[1] = s.aiming;
	out[2] = s.legsBackward;
	out[3] = s.look;
	const float head[5] = { s.modeTime, s.groundSpeed, s.aimYaw, s.aimPitch, s.legYaw };
	std::memcpy( out + 4, head, 20 );
	s.stances.copy_to( out + kAnimStateHead, layers );
	uint8_t* rest = out + kAnimStateHead + AnimStanceBytes( layers );
	std::memcpy( rest, &s.moveForward, 4 );
	std::memcpy( rest + 4, &s.moveRight, 4 );
	for ( size_t l = 0; l < layers; ++l )
	{
		const AnimGraphLayerState layer = s.graph[l];
		std::memcpy( rest + 8 + l * sizeof( AnimGraphLayerState ), &layer, sizeof( AnimGraphLayerState ) );
	}
}

inline void UnpackAnimState( const uint8_t* in, size_t layers, AnimState& s )
{
	s.mode = AnimMode( in[0] );
	s.aiming = in[1];
	s.legsBackward = in[2];
	s.look = in[3];
	float head[5];
	std::memcpy( head, in + 4, 20 );
	s.modeTime = head[0];
	s.groundSpeed = head[1];
	s.aimYaw = head[2];
	s.aimPitch = head[3];
	s.legYaw = head[4];
	s.stances.assign( in + kAnimStateHead, layers );
	const uint8_t* rest = in + kAnimStateHead + AnimStanceBytes( layers );
	std::memcpy( &s.moveForward, rest, 4 );
	std::memcpy( &s.moveRight, rest + 4, 4 );
	s.graph.resize( layers );
	if ( layers > 0 )
	{
		std::memcpy( static_cast<void*>( s.graph.data() ), rest + 8, layers * sizeof( AnimGraphLayerState ) );
	}
}

// Values a server mod published about an entity, for presentation to read by name. The schema
// (which slot is which field, and its type) travels to clients when they join; the simulation only
// stores what SetField commands write. Floats are stored as their bits.
//
// As many values as the server's mods declared fields (SimConfig::fields): in a simulation an
// entity's board is a block of that size (Simulation::GetBoard / SetBoard), and this is the value
// everything else passes around. A slot nobody wrote reads 0.
using BoardValues = SmallList<int32_t, 32>;

struct Blackboard
{
	BoardValues values;

	bool operator==( const Blackboard& ) const = default;
};

// A ragdoll left behind by a Kill command. One entity holds every body part: the bodies live in
// RagdollBodies, and their poses are mirrored into RagdollPose each tick like any other body.
inline constexpr int kRagdollParts = 11;
// Each part is a body of its own (a sheet's `body`: the physics gun holds a forearm, a weld holds a
// hand): its id is a NetId after the ragdoll's, in the parts' order, kept for it when the ragdoll is
// made (no entity ever has it: Simulation::PartOf). The ragdoll is the entity: what is removed whole.
inline uint32_t RagdollPartId( uint32_t ragdoll, int part )
{
	return ragdoll + 1u + uint32_t( part );
}

struct Ragdoll
{
	uint32_t owner = 0; // NetId of the player it came from (may no longer exist)
	PlayerSlot slot = 0;
	uint8_t reserved[2] = {}; // (the slot is two bytes since M252)
	uint32_t spawnTick = 0;
	uint32_t despawnTick = 0; // 0 = never
	float yaw = 0.0f;		  // facing when it was created: the parts' rest orientation
};

// A character tossed (M249: CommandType::Toss): down, not dead, until it gets up where its
// ragdoll (`ragdoll`, 0 until the physics events made it) lies. `stillTicks`: how long the ragdoll
// has been still; `mostTicks`: down no longer than that.
struct Downed
{
	uint32_t ragdoll = 0;
	uint32_t since = 0;
	uint32_t stillTicks = 0;
	uint32_t mostTicks = 0;
};
// The ragdoll of a tossed character (its `player`'s NetId): it breaks a breakable it hits at
// `breakSpeed` m/s or more (0: none), its hole's radius `hole` m at 30 m/s (ItemShape::breakHole).
struct Tossed
{
	uint32_t player = 0;
	float breakSpeed = 0.0f;
	float hole = 1.0f;
};

struct RagdollBodies
{
	b3BodyId body[kRagdollParts] = {};
	b3ShapeId shape[kRagdollParts] = {};
};

struct RagdollPose
{
	Transform part[kRagdollParts];
	b3Vec3 linear[kRagdollParts] = {};
};

// The movement parameters a mod set for this player (SetMove commands): a bit of `mask` per
// MoveParam, and its value. The rest are the server's (SimConfig::move). A player nobody set one
// for has no such component.
struct MoveOverrides
{
	uint32_t mask = 0;
	float values[kMoveParams] = {};
};

// Where a player's motions are (sim/motions.h): a slot per motion of the server, in the schema's
// order. Players have it only on a server whose mods provide motions. As many slots as the
// server has motions (SimConfig::motions): in a simulation it is a block of that size
// (Simulation::GetMotionState / SetMotionState), and this is the value that is passed around.

struct MotionSlot
{
	uint32_t lastTick = 0;	// the tick of its last use, plus one; 0: never
	uint32_t untilTick = 0; // it is on (its movement parameters hold) while the tick is below this
	uint32_t used = 0;		// uses since the last refill
	uint32_t sinceTick = 0; // the tick it took effect (a probe: when it took hold): forces ramp from it
	// Its steps (a sheet's motion block): the tick its current step started (not the first's: that
	// is sinceTick), which step, and its guards' answers when it started (a bit each).
	uint32_t stepTick = 0;
	uint16_t step = 0;
	uint16_t guards = 0;
	// A When::Edge motion's condition on the tick before: bit 0, it was asked; bit 1, it held.
	uint8_t edge = 0;
	// kSlotWasOn, kSlotAsked (sim/motions.h); a stopped motion's stop: 1 + the condition it waits for
	// (Motions::stops), 0: none.
	uint8_t flags = 0;
	uint8_t stopped = 0;
	uint8_t unused = 0; // (no padding the compiler fills: the slots are copied as bytes)
};

// A status a player has (M288: stunned, rooted): which (schema index), until when (the tick it ends;
// it holds while the tick is below). endTick 0: none.
struct MotionStatus
{
	uint16_t status = 0;
	uint16_t reserved = 0;
	uint32_t endTick = 0;
};
inline constexpr int kMaxStatuses = 8;
// The actions whose time down a motion can ask (on tap, on hold): the first 16 action bits.
inline constexpr int kTimedActions = 16;

struct MotionState
{
	ActionBits prevActions = 0; // the mod actions held last tick: a press is one that was not
	SmallList<MotionSlot, 16> slots;
	// (M288) Its statuses (up to 8: the one that ends first goes for a new one), and the tick each of
	// the first 16 actions went down, plus one (0: up).
	MotionStatus statuses[kMaxStatuses] = {};
	uint32_t downTicks[kTimedActions] = {};
};
inline constexpr uint32_t kMotionStateTail = uint32_t( sizeof( MotionStatus ) ) * kMaxStatuses + 4u * kTimedActions;

// What a motion's probe holds on to (sim/motions.h): a line the motion threw at what the player
// looked at. Its effects act on it ("hit"), and a link is a rope to it (a grappling hook). Players
// have the component once they have thrown one; `on` says whether one is out now.
struct MotionHold
{
	uint32_t anchor = 0;	// NetId of what it holds on to (a prop, a player); 0: a point of the world
	b3Vec3 point = {};		// the world point; on an anchor, the point in that body's frame
	float length = 0.0f;	// a link's rope, in metres; 0: not measured yet (or no link)
	uint32_t startTick = 0; // when it was thrown
	uint32_t holdTick = 0;	// when it takes hold (it flies until then); flying: when it reaches its range
	uint16_t motion = 0;	// the motion it belongs to
	uint8_t on = 0;
	// 1: it found nothing: it flew out its range to `point`, takes hold of nothing, and its motion
	// ends when it gets there (holdTick)
	uint8_t missed = 0;
	// 1: in flight, a projectile: from `origin` toward `point` (the end of its range), it is traced
	// tick by tick, and what it meets first it takes hold of (then `point` and `holdTick` are that)
	uint8_t flying = 0;
	uint8_t reserved[3] = {};
	b3Vec3 origin = {};
};

// What a player's grab holds (M290: a sheet's "grab", sim/motions.h): up to eight bodies or players,
// by NetId, for the step of the motion it is in. A player has it once it has grabbed; `count` 0:
// nothing held.
struct MotionGrab
{
	uint16_t motion = 0;  // the motion whose grab it is
	uint16_t step = 0;	  // its step, and which of the step's finds
	uint8_t find = 0;
	uint8_t count = 0;
	uint8_t reserved[2] = {};
	uint32_t sinceTick = 0; // when its step started: a new step (or start) grabs again
	uint32_t held[8] = {};
};

// The bodies a player threw marked (M290: a sheet's "throw ... marks EVENT for S"): while a mark
// lasts, the first other player the body strikes has its event said (A the thrower, B the one
// struck, the value its speed), and the mark is spent. A player has it once it has thrown one.
struct ThrownMark
{
	uint32_t body = 0;	   // NetId; 0: an empty place
	uint32_t untilTick = 0; // it lasts while the tick is below
	uint16_t event = 0;	   // schema event
	uint16_t reserved = 0;
};
struct ThrownMarks
{
	ThrownMark list[8] = {};
};

// A seat someone sits in (M325.3), in the physics world: who, and the movement keys they hold (-1,
// 0, 1: back or forward, left or right), from the server's events. What is joined to it reads them
// (a wheel's sheet: driven, drive_forward, drive_right).
struct SeatState
{
	uint32_t driver = 0;
	int8_t forward = 0;
	int8_t right = 0;
	uint8_t passenger = 0; // (M326.1) its sitter only rides: what is joined to it is not driven
	uint8_t reserved = 0;
};

// How a wheel is driven (M326.1: a CbWheel, its kind's or its car's), on the wheel's entity: by whoever
// sits in a seat joined to it, through its joint (a wheel joint, or the axle it was put on).
struct WheelRole
{
	float torque = 150.0f;
	float topSpeed = 8.0f; // its rim's, metres a second
	float radius = 0.4f;
	float steer = 0.0f; // the most it steers, radians (a wheel joint's)
	uint8_t roles = 0;	// kWheelDrives | kWheelSteers | kWheelBrakes
	uint8_t reserved[3] = {};
};

// A part of a kind of several bodies (M326: a car's wheel): made with its whole, `root` (its NetId),
// and gone with it (undone, removed: the whole goes).
struct PartOfWhole
{
	uint32_t root = 0;
};

// Tag: part of the static level.
struct StaticGeometry
{
};

// A piece of a breakable left standing when a blast took out the pieces near it: static, until a
// blast takes it too or nothing holds it up any more. `wall` is the NetId the whole wall had (all
// its standing pieces share it), `wallTemplate` the wall's template (its pieces and links),
// `piece` which of them it is.
struct WallPiece
{
	uint32_t wall = 0;
	uint32_t wallTemplate = 0;
	uint32_t piece = 0;
};

// Movement parameters another's motion gave a player for a while: a find's "move for" (a slow, a
// root). Laid over its own after its motions' (the newest wins a parameter); a few at once, a new
// one taking the place of one that is over, else of the oldest.
inline constexpr int kMoveEffects = 6;
struct MoveEffect
{
	uint32_t sinceTick = 0; // when it was given
	uint32_t untilTick = 0; // it holds while the tick is below this; 0: an empty place
	float value = 0.0f;
	uint8_t param = 0; // MoveParam
	uint8_t reserved[3] = {};
};
struct MoveEffects
{
	MoveEffect list[kMoveEffects] = {};
};

// Which character a body is (ModSchema::characters): its capsule, its state machine, its hitboxes,
// its look. Only a body that is not the server's own character (0) has it.
struct CharacterKind
{
	uint16_t index = 0;
	uint16_t reserved = 0;
};

// A prop a slot drives (M221): its own physics body (kinematic while driven, dynamic again when
// left) and its own shapes (CatDriven); the mover walks it with a capsule fitted to it, its feet at
// the prop's bottom. Its upright bounds go along and hold the move back where they would hit.
struct DrivenProp
{
	float radius = 0.0f; // the walking capsule's
	float halfHeight = 0.0f;
	float drop = 0.0f;  // the body's origin below the mover's centre
	float low[3] = {};  // its bounds at the identity rotation, from the body's origin
	float high[3] = {};
	uint32_t category = 0; // its shapes' collision category before (given back when it is left)
};

// A body a mod drives (M222): the input it moves by, the last a Drive command gave (it goes on with
// it until the next one: a client predicts it with that). An NPC.
struct ModDriven
{
	PlayerInput input;
};

// A character's pusher (M246): a kinematic capsule in the physics world that shoves the bodies
// pushed by characters (CatPusher), placed every tick from the frame's PusherPlace. An entity of
// the physics world's own (M247), named by its character's NetId, so a simulation without the
// characters has it too; disabled while its place is not given (far from anything pushable), gone
// after kPusherIdleTicks of that.
inline constexpr uint32_t kPusherIdleTicks = 600;
struct Pusher
{
	b3BodyId body = {};
	b3ShapeId shape = {};
	uint32_t character = 0;
	uint16_t radius = 0, halfHeight = 0; // its capsule's, mm (made again when they change)
	uint32_t active = 0;
	uint32_t idleTicks = 0; // while not given a place
};

// Only in a simulation that follows a server's states (the state network model,
// Simulation::ApplyState), and never in a snapshot or a hash. StandIn: an entity the server
// simulates and this simulation only places (a tag). StateBody: the server's description of its
// bodies, hashed, so a body is built again only when the server's changed.
struct StandIn
{
};
struct StateBody
{
	uint64_t hash = 0;
};

// A character's body that nobody drives (M220): no controller (no Character, no animation state),
// a physics body of its capsule with its rotation locked, so it stands, falls and is pushed, and
// the physics engine sleeps it. A slot possessing it gives it the controller again.
struct IdleBody
{
	uint16_t character = 0; // ModSchema::characters
	uint16_t reserved = 0;
};

// The values of a player's own motions' moves that are expressions (a sheet's "move speed 2 *
// t.power"), read when their step started: the mover reads parameters with no expression's inputs at
// hand, so they are kept here while they hold. A place per value, keyed by its motion and its place
// in its step; a step that starts takes its motion's places again. Only players whose motions have
// such moves have it.
inline constexpr int kMoveValues = 16;
struct MoveValue
{
	uint16_t motion = 0; // the motion (Motions::list), plus one; 0: an empty place
	uint8_t index = 0;	 // the parameter's place in its step (MotionStep::params)
	uint8_t reserved = 0;
	float value = 0.0f;
};
struct MoveValues
{
	MoveValue list[kMoveValues] = {};
};

// "This entity did not come from a template."
inline constexpr uint32_t kNoTemplate = 0xFFFFFFFFu;

// Something a player holds (a sword, a torch): an entity of its own, with its own board and
// events, drawn in its holder's socket. The kind names its look (declared by a mod).
// An item: held in a socket, or (holder 0) lying in the world with a body of its kind's shape.
// A held item is in use (in a hand: mods and state machines see it there) or stowed (carried but
// put away: nothing asks about it; it is drawn in its socket if it has one, a holster).
inline constexpr uint8_t kNoSocket = 255;
struct HeldItem
{
	uint32_t holder = 0; // NetId of the player; 0: in the world
	uint16_t kind = 0;	 // schema item kind
	uint8_t socket = 0;	 // schema socket (kNoSocket: stowed out of sight)
	uint8_t stowed = 0;	 // 1: carried, not in use
	uint8_t slot = kNoSlot; // which of its holder's slots it is in (kNoSlot: none: a mod holds it)
	// How many it is: a stack of its kind (ItemShape::stack), one entity with one set of fields.
	// 0 is one (what every item made without a count is).
	uint8_t count = 0;
	uint8_t reserved[2] = {};
};
inline uint32_t StackOf( const HeldItem& item )
{
	return item.count == 0 ? 1u : uint32_t( item.count );
}

// A player's slots (types.h): how many, which one is selected (kNoSlot: empty hands), and the
// last intent carried out. Only on players of a server that has slots (SimConfig::slots).
struct Slots
{
	uint8_t count = 0;
	uint8_t selected = kNoSlot;
	uint8_t seq = 0;
	// 1: a slot has just taken this body over: the next tick takes its input's intent count and keys
	// as they are, without acting on them (they were sent for the body it drove before).
	uint8_t resync = 0;
	uint16_t prevKeys = 0; // the slot keys held last tick: a press is one that was not
	uint16_t reserved2 = 0;
	uint32_t open = 0; // the container open to it (a chest's NetId; 0: none)
	uint32_t reserved3 = 0;
	ActionBits prevActions = 0; // the mod actions held last tick: an item kind's own key (ItemShape::useAction)
};

// Slots of an entity that is not a player: a chest. Its items are held by it (HeldItem::holder),
// out of sight, in its slots; a player who opens it moves them to and from its own.
struct Container
{
	uint8_t slots = 0;
	uint8_t reserved[3] = {};
};

// The map template this entity was created from (see reflect.h). The simulation only carries it so
// that presentation can look up which prefab to draw.
struct TemplateRef
{
	uint32_t index = kNoTemplate;
};

#define CB_CHECK_COMPONENT( T, size )                                                                                            \
	static_assert( std::is_trivially_copyable_v<T> );                                                                            \
	static_assert( sizeof( T ) == size, #T " layout changed: check for padding" )

CB_CHECK_COMPONENT( NetId, 4 );
CB_CHECK_COMPONENT( Transform, 28 );
CB_CHECK_COMPONENT( Velocity, 24 );
CB_CHECK_COMPONENT( Shape, 20 );
CB_CHECK_COMPONENT( PhysicsBody, 16 );
CB_CHECK_COMPONENT( Character, 56 );
CB_CHECK_COMPONENT( Spawned, 12 );
CB_CHECK_COMPONENT( AnimGraphLayerState, 40 );
CB_CHECK_COMPONENT( TemplateRef, 4 );
CB_CHECK_COMPONENT( WallPiece, 12 );
CB_CHECK_COMPONENT( MoveEffect, 16 );
CB_CHECK_COMPONENT( MoveEffects, 16 * kMoveEffects );
CB_CHECK_COMPONENT( CharacterKind, 4 );
CB_CHECK_COMPONENT( IdleBody, 4 );
CB_CHECK_COMPONENT( DrivenProp, 40 );
CB_CHECK_COMPONENT( ModDriven, 32 );
CB_CHECK_COMPONENT( MoveValue, 8 );
CB_CHECK_COMPONENT( MoveValues, 8 * kMoveValues );
CB_CHECK_COMPONENT( HeldItem, 12 );
CB_CHECK_COMPONENT( Slots, 24 );
CB_CHECK_COMPONENT( Container, 4 );
CB_CHECK_COMPONENT( Ragdoll, 20 );
CB_CHECK_COMPONENT( RagdollBodies, 16 * kRagdollParts );
CB_CHECK_COMPONENT( RagdollPose, 40 * kRagdollParts );
CB_CHECK_COMPONENT( MoveOverrides, 4 + 4 * kMoveParams );
CB_CHECK_COMPONENT( MotionSlot, 28 );
CB_CHECK_COMPONENT( MotionHold, 48 );
CB_CHECK_COMPONENT( MotionGrab, 44 );
CB_CHECK_COMPONENT( ThrownMarks, 12 * 8 );
CB_CHECK_COMPONENT( SeatState, 8 );
CB_CHECK_COMPONENT( PartOfWhole, 4 );
CB_CHECK_COMPONENT( WheelRole, 20 );

#undef CB_CHECK_COMPONENT

// Collision categories. Characters read the physics world and never write it themselves (M246):
// a body is either solid to them (they stand on it and are stopped by it; only events and
// explosions move it) or pushed by characters (they walk through it, and their pushers shove it).
enum CollisionCategory : uint64_t
{
	CatStatic = 1 << 0,
	// A solid body (a crate, a body nobody drives).
	CatProp = 1 << 1,
	CatPlayer = 1 << 2,
	// A ragdoll's parts: pushed by characters.
	CatRagdoll = 1 << 3,
	// Rubble (a broken wall's pieces): solid, as a prop.
	CatDebris = 1 << 4,
	// A prop a player drives (M221): its own shapes, moved with the mover. Others walk into it and
	// shots hit it; its own mover's ground ray does not stand on it (nor anyone's: as a player).
	CatDriven = 1 << 5,
	// A body pushed by characters (a CbBody's flag; an item lying about): movers' casts never meet it;
	// the mover stands on it from above where it is not too steep to stand on (mover.cpp, kTopWeight, SphereGround).
	CatPushable = 1 << 6,
	// A character's pusher (M246): a capsule in the physics world, placed every tick where the
	// character is; it shoves pushed-by-characters bodies and ragdolls, and nothing else meets it.
	CatPusher = 1 << 7,
};

// What a shape of a category collides with (Box3D's mask: both sides must agree) and is found
// by. Characters' own shapes touch no physics body in the physics step; pushable bodies are not
// met by movers (they query as CatPlayer or CatDriven); a pusher meets only what it shoves.
inline uint64_t CollisionMask( uint64_t category )
{
	constexpr uint64_t bodies = CatProp | CatRagdoll | CatDebris | CatPushable;
	if ( category & ( CatPlayer | CatDriven ) )
	{
		return ~( bodies | CatPusher );
	}
	if ( category & ( CatPushable | CatRagdoll ) )
	{
		return ~uint64_t( CatPlayer | CatDriven );
	}
	if ( category & CatPusher )
	{
		return CatPushable | CatRagdoll;
	}
	return ~uint64_t( CatPusher );
}

} // namespace cb
