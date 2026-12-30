#pragma once

// Types shared by server, client and tools. Everything that crosses the network or feeds the
// simulation is integer-quantized so it is identical on every machine.

#include "move_params.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace cb
{

// Players on one server (M252): a slot is two bytes, 0 to 1022, and 1023 is no one's (kNoPlayer,
// where a player may be none). (An inventory's slots are another thing: kNoSlot below.)
inline constexpr int kMaxPlayers = 1023;
using PlayerSlot = uint16_t;
inline constexpr PlayerSlot kNoPlayer = PlayerSlot( kMaxPlayers );

// A value for every player slot, kept on the heap: with 1023 slots, objects that held such arrays
// in place overflowed stacks (M252: a test holding a few view frames). Copied, compared and
// indexed as the array is; `{}` is every slot's default value.
template <typename T>
class PerPlayer
{
public:
	using Array = std::array<T, kMaxPlayers>;
	PerPlayer()
		: m_values( std::make_unique<Array>() )
	{
	}
	PerPlayer( const Array& values )
		: m_values( std::make_unique<Array>( values ) )
	{
	}
	PerPlayer( const PerPlayer& other )
		: m_values( std::make_unique<Array>( *other.m_values ) )
	{
	}
	// (A move leaves a full array behind too: nothing reads a slot of nothing.)
	PerPlayer( PerPlayer&& other ) noexcept
		: m_values( std::make_unique<Array>() )
	{
		m_values.swap( other.m_values );
	}
	PerPlayer& operator=( const PerPlayer& other )
	{
		*m_values = *other.m_values;
		return *this;
	}
	PerPlayer& operator=( PerPlayer&& other ) noexcept
	{
		m_values.swap( other.m_values );
		return *this;
	}
	PerPlayer& operator=( const Array& values )
	{
		*m_values = values;
		return *this;
	}
	T& operator[]( size_t slot )
	{
		return ( *m_values )[slot];
	}
	const T& operator[]( size_t slot ) const
	{
		return ( *m_values )[slot];
	}
	T* data()
	{
		return m_values->data();
	}
	const T* data() const
	{
		return m_values->data();
	}
	static constexpr size_t size()
	{
		return size_t( kMaxPlayers );
	}
	auto begin()
	{
		return m_values->begin();
	}
	auto end()
	{
		return m_values->end();
	}
	auto begin() const
	{
		return m_values->cbegin();
	}
	auto end() const
	{
		return m_values->cend();
	}
	const Array& Values() const
	{
		return *m_values;
	}
	bool operator==( const PerPlayer& other ) const
	{
		return *m_values == *other.m_values;
	}

private:
	std::unique_ptr<Array> m_values;
};

// Buttons the engine itself understands. "Use" uses the item in the hand (what using it does is
// its mod's). Everything else a game adds (reload, spawn a prop) is a mod action instead: a bit in
// PlayerInput::actions whose meaning only the server's mods know.
enum InputButton : uint8_t
{
	BtnJump = 1 << 0,
	BtnSprint = 1 << 1,
	BtnUse = 1 << 2,
};
inline constexpr uint8_t kEngineButtons = BtnJump | BtnSprint | BtnUse;

// Slots: what a player carries, in numbered places (0 .. SimConfig::slots - 1). The slot that is
// selected has its item in the hand; the others' items are stowed. Which item is in which slot is
// on the item (HeldItem::slot); which slot is selected is on the player (Slots).
inline constexpr int kMaxSlots = 36;
inline constexpr uint8_t kNoSlot = 255;

// What a player asks of its slots, in its input: so every simulation runs it, the player's own
// prediction included. An intent is carried out once, on the tick PlayerInput::intentSeq changes.
enum class SlotIntent : uint8_t
{
	None = 0,
	Select = 1, // intentA: the slot. The selected slot again, or kNoSlot: its item is put away, empty hands
	Move = 2,	// intentA to intentB: the two slots trade what they hold (either may be empty); onto a
				// stack of the same kind, as many as fit go onto it instead
	Drop = 3,	// intentA: the slot, or kNoSlot for the selected one. Its item is thrown out
	Split = 4,	// intentA to intentB: half of intentA's stack (rounded up) goes to intentB, empty or a
				// stack of the same kind with room
	Open = 5,	// the container the player looks at, within reach, is open to it (its slots are
				// kContainerSlotBit | index in the others)
	Close = 6,	// the open container is closed
};
inline constexpr uint8_t kLastSlotIntent = uint8_t( SlotIntent::Close );
// An intent a mod declares ("shop.buy"): kFirstModIntent + its place in the schema's intents, with
// intentA and intentB as its two numbers. The simulation carries it and does nothing with it; the
// mod reads it (Context::Intents) and answers.
inline constexpr uint8_t kFirstModIntent = 32;
inline constexpr bool KnownIntent( uint8_t intent )
{
	return intent <= kLastSlotIntent || intent >= kFirstModIntent;
}
// In an intent's slot: the open container's slot of this index, not the player's own.
inline constexpr uint8_t kContainerSlotBit = 0x80;
// How far a container is reached to open it, and how far the player may go before it closes.
inline constexpr float kContainerReach = 3.0f;
inline constexpr float kContainerKeep = 4.0f;

// Mod actions per player: a bit each in the input, held or not. The server tells clients which
// bit is which (and the default key for it) when they join. An input is a record of one size,
// copied for every player every tick, so the bits are a word of 64; what is sent is only the
// bytes of it that are in use (ActionByteCount).
using ActionBits = uint64_t;
inline constexpr int kMaxActions = 64;

// How many of an action word's bytes are not zero at the top: what a packet carries of it.
inline int ActionByteCount( ActionBits actions )
{
	int bytes = 0;
	while ( actions != 0 )
	{
		++bytes;
		actions >>= 8;
	}
	return bytes;
}

// Camera pitch is limited to just short of straight up or down (full turn = 65536).
inline constexpr int16_t kMaxCameraPitch = 16000;

// Which camera a player looks through: the player's choice. The server's mods read it to know
// where the player's line of sight starts (mods::Context::ViewPosition), so that what is under the
// crosshair is what is aimed at; and in first person the character faces where the camera looks
// (anim_controller.h FacesCamera), as it does with a weapon out.
enum class ViewMode : uint8_t
{
	ThirdPerson = 0,   // behind the player, orbiting the point above its body
	FirstPerson = 1,   // from the character's eye height, on its mover (it does not follow the animation)
	ShoulderRight = 2, // third person, moved sideways by kShoulderOffset
	ShoulderLeft = 3,
};
inline constexpr uint8_t kViewModes = 4;
inline constexpr float kShoulderOffset = 0.45f; // metres to the side of the pivot
// The eye, from the head joint: ahead along the look (metres), and above the joint.
inline constexpr float kEyeAhead = 0.14f;
inline constexpr float kEyeUp = 0.09f;
// The point a third-person camera orbits, above the character's centre (metres).
inline constexpr float kViewPivotHeight = 0.4f;

// One player's input for one tick. No padding.
struct PlayerInput
{
	int8_t moveRight = 0;	 // [-127, 127]
	int8_t moveForward = 0;	 // [-127, 127]
	uint16_t cameraYaw = 0;	 // full turn = 65536, 0 looks down +Z
	int16_t cameraPitch = 0; // full turn = 65536, positive looks up, within +/- kMaxCameraPitch
	uint8_t buttons = 0;	 // InputButton bits (held state; the sim detects edges)
	uint8_t view = 0;		 // ViewMode
	ActionBits actions = 0;	 // mod action bits (held state)
	uint8_t intent = 0;		 // SlotIntent, carried out when intentSeq changes
	uint8_t intentA = 0;
	uint8_t intentB = 0;
	uint8_t intentSeq = 0;	 // counts the player's intents (it wraps)
	uint16_t slotKeys = 0;	 // the slots' keys held, a bit each (slot 1: bit 0); the sim detects edges
	// The hybrid (M250): how many ticks before this input's the other characters were, as the
	// player saw them (their state's tick). The server's hit tests for this player take them as
	// they were then (lag compensation): its mods' casts, and its motions' finds and probes in a
	// simulation whose config compensates (SimConfig::compensation). 0: as they are.
	uint8_t seenBack = 0;
	// The mouse wheel's notches this tick (up is positive), and the mouse's own movement this tick in
	// the camera's units (a full turn 65536; right and up positive): sent only while a motion of the
	// player's takes them (Motion::takesWheel, takesPointer: a physics gun's distance and turn), when
	// the camera neither turns nor zooms with them; 0 otherwise. Motions read them (wheel, mouse_x,
	// mouse_y; a sheet's wheel, mouse.x, mouse.y).
	int8_t wheel = 0;
	int16_t pointerX = 0;
	int16_t pointerY = 0;
	uint32_t spare = 0;

	bool operator==( const PlayerInput& ) const = default;
};
static_assert( sizeof( PlayerInput ) == 32, "PlayerInput has padding" );
// The bytes of it a command carries (PackInput): all but the mouse's (a mod's driven body has none).
inline constexpr size_t kPackedInputBytes = 24;

enum class PlayerEventType : uint8_t
{
	Join = 1,
	Leave = 2,
};

struct PlayerEvent
{
	PlayerEventType type = PlayerEventType::Join;
	PlayerSlot slot = 0;

	bool operator==( const PlayerEvent& ) const = default;
};

struct Float3
{
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;

	bool operator==( const Float3& ) const = default;
};

// The motions of a player that are on, by their index in the server's list (sim/motions.h), as
// others see them (M295): another player's body, a look ("motion.<name>"), a view file. Its own
// simulation reads them all (Simulation::RunMotions); this holds as many as are on at once, up to
// kMotionsOnShown (the lowest indices first): a count of skills in use together, not of how many
// motions the mods have (until M295 a mask of the server's first 64).
inline constexpr int kMotionsOnShown = 16;
struct MotionsOn
{
	uint16_t ids[kMotionsOnShown] = {};
	uint8_t count = 0;
	uint8_t reserved = 0; // (no padding: a puppet is hashed as bytes)

	bool Has( uint16_t motion ) const
	{
		for ( int i = 0; i < count; ++i )
		{
			if ( ids[i] == motion )
			{
				return true;
			}
		}
		return false;
	}
	void Add( uint16_t motion )
	{
		if ( count < kMotionsOnShown )
		{
			ids[count++] = motion;
		}
	}
	bool operator==( const MotionsOn& other ) const
	{
		return count == other.count && std::memcmp( ids, other.ids, sizeof( uint16_t ) * count ) == 0;
	}
};

// A player's motion clock (M296), for its own HUD: what ready.X, cooldown.X and uses.X read, for the
// motions not at rest (not ready, cooling down, or with uses left to count), and its statuses with
// the seconds each has left. A motion it does not list is ready, with no cooldown and no uses.
struct MotionClockEntry
{
	uint16_t motion = 0;
	bool ready = true;
	uint16_t uses = 0;
	float cooldown = 0.0f;
	bool operator==( const MotionClockEntry& ) const = default;
};
struct StatusClockEntry
{
	uint16_t status = 0;
	float remaining = 0.0f;
	bool operator==( const StatusClockEntry& ) const = default;
};
struct MotionClock
{
	std::vector<MotionClockEntry> motions;
	std::vector<StatusClockEntry> statuses;
	// A motion that is on takes the mouse, the wheel (Motion::takesPointer, takesWheel): the
	// game sends them in the input instead of turning the camera with them.
	bool takesPointer = false;
	bool takesWheel = false;
	bool operator==( const MotionClock& ) const = default;
};

// --- Commands ------------------------------------------------------------------------------------
//
// What the server's gameplay mods decide, in a form every simulation can apply. Mods run only on
// the server; they never touch the simulation directly. Instead each authoritative frame carries
// the commands they produced, and clients apply them exactly like inputs, so the world stays
// deterministic while the rules stay on the server.
//
// A command names its target by NetId, by player slot with SlotTarget(), or as the item a player
// holds in a socket with ItemTarget(). Commands whose target does not exist (any more) are
// ignored, identically everywhere.

enum class CommandType : uint8_t
{
	// target (0: the global board), index = board slot, value.
	SetField = 1,
	// index = event type, target = entity A, other = entity B, value, a = point, b = vector.
	Event = 2,
	// mode = shape kind, index = yaw (full turn = 65536), target = owner (0: the level),
	// other = lifetime in ticks (0: forever), value = kind (template index, -1: a plain shape),
	// a = position, b = velocity, c = half extents; of a kind, c = the normal of the face it is put on
	// at a, resting there (none: its origin at a).
	Spawn = 3,
	// target.
	Destroy = 4,
	// target, mode = ImpulseMode, a = world point, b = impulse or velocity change.
	Impulse = 5,
	// target (a player), mode = 1 leaves a ragdoll, other = its lifetime in ticks (0: forever),
	// value = most ragdolls kept (oldest go first; 0: no limit), a = hit point,
	// b = velocity change of the body part nearest the hit point.
	Kill = 6,
	// target (a player), mode = 1 places it at a with yaw index, otherwise at its spawn point.
	Respawn = 7,
	// target (a player), mode = 1 freezes it (it stands, falls and can be pushed, but its movement
	// and jump inputs are ignored), 0 releases it.
	Freeze = 8,
	// target (a player), mode = 1 turns its aim chain toward where it looks, 0 lets it go.
	Aim = 9,
	// target (a player), mode = 1: the body faces where the camera looks; 0: it turns toward where
	// it walks (freelook, the default).
	Facing = 10,
	// target (a player), index = layer (schema order), value = stance + 1, or 0 for none.
	Stance = 11,
	// target (the player who holds it), index = item kind (schema order), mode = socket (schema
	// order). A new entity with its own board, drawn in that socket; what that socket held is
	// dropped at the holder's chest. Destroy removes it; it also goes when its holder leaves.
	// value = 1: it is given stowed instead (mode: its holster socket, or kNoSocket), and nothing drops.
	// target 0: the item lies in the world instead, at a (its grip) turned by c (a unit
	// quaternion's x, y, z; w >= 0 follows), moving at b.
	SpawnItem = 12,
	// target (a player), index = the character's layer (graph order), value = source: 0 plays its
	// own layer again, n plays animation pack n-1's layer of the same name. The layer starts over.
	SwapLayer = 13,
	// target (a held item), a = its grip, c = its rotation (as SpawnItem), b = velocity: it leaves
	// the hand and lies in the world, with a body of its kind's shape.
	DropItem = 14,
	// target (a player), other = an item lying in the world, mode = socket: the player holds it.
	// Nothing happens when that socket is taken, or the item is held already.
	// value = 1: it is taken stowed (mode: its holster socket, or kNoSocket), whatever the hands hold.
	PickUpItem = 15,
	// target (a held item), mode = socket, value = 1 stows it (mode: its holster socket, or
	// kNoSocket), 0 takes it in use into that socket. Nothing happens when it is not held, or the
	// socket already has an item in use (stow that one first, in the same frame).
	MoveItem = 16,
	// target (a player), index = MoveParam, mode = 1: a.x is that player's value for the parameter
	// (clamped to its range) until mode = 0 gives it back to the server's (SimConfig::move).
	SetMove = 17,
	// target (a breakable: an entity whose template has pieces), a = where the blast is, b.x = the
	// speed (m/s) a piece at the blast is sent away with (less with distance: b.x / (1 + metres)),
	// other = the pieces' lifetime in ticks (0: forever). The entity goes, its pieces come.
	Break = 18,
	// target (a player), index = character (ModSchema::characters): from the next tick its body is
	// that character's: its capsule (the feet stay where they are), its state machine (its layers
	// start over). An index the schema does not have does nothing.
	SetCharacter = 19,
	// index = character (ModSchema::characters), a = where its feet stand, value = its yaw (the
	// input's units, 65536 a turn): a body of that character nobody drives (IdleBody). target = a
	// slot (SlotTarget): that slot possesses it at once, as Possess does.
	SpawnBody = 20,
	// target = a slot (SlotTarget), other = a body nobody drives: a character's (IdleBody), or a
	// prop (a loose body: not an item, a ragdoll, a container or static): the slot drives it from now
	// on. The body it drove is left: what it held is put away (not dropped), and it stands where it
	// is, nobody's (a prop is a loose body again, with the speed it had); a dead one is removed with
	// what it carried. Nothing happens for a body someone drives, or anything else.
	Possess = 21,
	// target = a body, mode = 1: a mod drives it with the input packed in a, b, c (PackInput), from
	// this tick on and with that input until the next Drive says otherwise: a character's body
	// nobody drives, or a loose prop, gets the controller (as Possess gives it, with no slot). mode
	// = 0: it is driven no more and stands where it is, nobody's. An NPC is a body a mod drives.
	Drive = 22,
	// target = a living character (M249): tossed, a ragdoll in the physics world going at its
	// velocity, then hit as a killed one's is (M275: at `a`, the part nearest it given `b` m/s; the
	// joints pass it on), down and not dead (it does not move, nothing hits its capsule).
	// It gets up where the ragdoll lies once that has been still for a moment, or after `value`
	// ticks (0: 5 seconds). While it flies, its ragdoll breaks a breakable it hits at `c.x` m/s or
	// more (0: none), its hole's radius `c.y` m at 30 m/s, wider the faster, as a thrown item's
	// (0: 1). A character without a ragdoll, a driven prop, a dead or downed one: nothing. (More
	// speed for the whole body: an Impulse on the character first, in the same frame.)
	Toss = 23,
	// target (a player), index = status (schema order), value = ticks it lasts (M288). The same
	// status again: the longer stands.
	ApplyStatus = 24,
	// target (a player): what it made taken away (an Undo physics event, decided here: whose reads the
	// characters): mode 0 the newest one thing (a body it spawned, a joint it made), 1 all of it.
	Undo = 25,
	// target (a player) uses the entity `other` (its prompt: a button, a door): a Used physics event,
	// on every machine.
	Use = 26,
};
inline constexpr uint8_t kLastCommandType = uint8_t( CommandType::Use );

enum ImpulseMode : uint8_t
{
	ImpulseLinear = 0,	// b is an impulse in N*s
	ImpulseVelocity = 1, // b is a change of velocity in m/s (mass independent)
	// The same change of velocity for the whole of it: every part of a ragdoll, where the two above
	// hit the part nearest the point (a shot). A blast, a wind.
	ImpulseThrow = 2,
};

inline constexpr uint32_t kSlotTargetBit = 0x80000000u;
inline constexpr uint32_t SlotTarget( PlayerSlot slot )
{
	return kSlotTargetBit | uint32_t( slot );
}

// The item the player in `slot` holds in `socket` (schema order): an item a command spawned this
// very tick can be addressed before anyone knows its NetId.
inline constexpr uint32_t kItemTargetBit = 0x40000000u;
inline constexpr uint32_t ItemTarget( PlayerSlot slot, uint32_t socket )
{
	return kItemTargetBit | ( ( socket & 0xFFu ) << 16 ) | uint32_t( slot );
}

// Sockets every character has (the first in every schema); characters may add their own.
inline constexpr uint32_t kSocketRightHand = 0;
inline constexpr uint32_t kSocketLeftHand = 1;

// How many fields a scope has (an entity's board, the game's, a player's private one) is what the
// server's mods declared: SimConfig::fields and globalFields. This is only what a field's number
// can say in a command and in the schema (16 bits).
inline constexpr int kFieldLimit = 65535;
// Likewise for motions (SimConfig::motions): what a motion's number can say where it is kept.
inline constexpr int kMotionLimit = 65535;
// Most commands one frame can carry.
inline constexpr size_t kMaxCommandsPerFrame = 1024;

struct SimCommand
{
	CommandType type = CommandType::SetField;
	uint8_t mode = 0;
	uint16_t index = 0;
	uint32_t target = 0;
	uint32_t other = 0;
	int32_t value = 0;
	Float3 a;
	Float3 b;
	Float3 c;

	// Bitwise, so a NaN never makes a frame unequal to itself (which would roll back forever).
	bool operator==( const SimCommand& o ) const
	{
		return std::memcmp( this, &o, sizeof( SimCommand ) ) == 0;
	}
};
static_assert( sizeof( SimCommand ) == 52, "SimCommand has padding" );

// A PlayerInput in a command's a, b, c: three of its bytes to each float, as a whole number below
// 2^24, which a float holds exactly (and is always finite, so the command can be sent). Its first
// kPackedInputBytes: the mouse is not a driven body's.
inline void PackInput( const PlayerInput& in, SimCommand& c )
{
	uint8_t bytes[27] = {};
	std::memcpy( bytes, &in, kPackedInputBytes );
	float* out[9] = { &c.a.x, &c.a.y, &c.a.z, &c.b.x, &c.b.y, &c.b.z, &c.c.x, &c.c.y, &c.c.z };
	for ( int i = 0; i < 9; ++i )
	{
		*out[i] = float( uint32_t( bytes[3 * i] ) | ( uint32_t( bytes[3 * i + 1] ) << 8 ) | ( uint32_t( bytes[3 * i + 2] ) << 16 ) );
	}
}
inline PlayerInput UnpackInput( const SimCommand& c )
{
	uint8_t bytes[27] = {};
	const float in[9] = { c.a.x, c.a.y, c.a.z, c.b.x, c.b.y, c.b.z, c.c.x, c.c.y, c.c.z };
	for ( int i = 0; i < 9; ++i )
	{
		const uint32_t v = in[i] >= 0.0f && in[i] < 16777216.0f ? uint32_t( in[i] ) : 0u;
		bytes[3 * i] = uint8_t( v );
		bytes[3 * i + 1] = uint8_t( v >> 8 );
		bytes[3 * i + 2] = uint8_t( v >> 16 );
	}
	PlayerInput out;
	std::memcpy( static_cast<void*>( &out ), bytes, kPackedInputBytes ); // (its first bytes: the rest stay 0)
	return out;
}

// Everything the simulation consumes for one tick. The server's copy is authoritative.
// Events are applied first, then commands in the order listed, then inputs.
// Where a character's pusher stands for a tick (M246; ROADMAP step 3): a capsule in the physics
// world that shoves the bodies pushed by characters. Everything the physics world needs is here:
// a simulation that follows another's physics places pushers from these alone. Its centre on a
// 1/1024 m grid, its size in millimetres.
inline constexpr float kPusherGrid = 1024.0f;
// Where the characters' NetIds start (SimGlobals::nextCharacterId); the physics world's are below.
inline constexpr uint32_t kCharacterIdBase = 0x10000000u;
// Where a hybrid client's own NetIds for the characters' side start (M248): what its simulation
// makes there itself (a mod's character, an item given, in the physics' past or predicted) is never
// the server's, whose characters come in its states; the next state removes it.
inline constexpr uint32_t kLocalCharacterIdBase = 0x70000000u;
struct PusherPlace
{
	uint32_t netId = 0; // the character's
	int32_t x = 0, y = 0, z = 0;
	uint16_t radius = 0, halfHeight = 0;

	bool operator==( const PusherPlace& ) const = default;
};

// What a character does to the physics world (M246; ROADMAP step 3): every write to a physics
// body that reads a character (its motions' pushes and breaks, what it launches or lets go of, the
// ragdoll it leaves) is one of these, queued and applied at one of two points in the step (after
// the characters move, before the physics step; after the items' own motions), self-contained: a simulation that follows another's
// physics applies these as they are, whatever its own characters do. (A mod's command whose
// numbers are all in it is applied directly: every simulation has the frame's commands.)
enum class PhysicsEventType : uint8_t
{
	Push = 0,	   // an impulse on a body: `netId`, at `at`, `vector`
	Break = 1,	   // the breakable `netId` breaks: blast at `at`, radius `vector.x`, speed `vector.y`, rubble lasts `ticks`
	IntoWorld = 2, // the item `netId` (made with that NetId when missing: of `kind`, `count`, `board`) is put at
				   // `at` (its grip), turned `turn`, going `vector`; `owner` != 0 also makes it a prop of
				   // `owner`'s that lasts `ticks` (0: for ever)
	Ragdoll = 3,   // a ragdoll of the player `netId` (slot `slot`): its feet at `at`, facing `yaw`, going
				   // `vector`, weighing `mass`, lasting `ticks`; then hit (`hitAt`, `hitVector`, `mode`), and
				   // the ragdolls kept to `count` (0: no cap). It is made with the NetId `made`. `kind` 1: a
				   // toss (M249), the player down, not dead: it breaks walls at `breaking.x` m/s, its hole
				   // `breaking.y`. `kind` 2: no new one: the toss's ragdoll `made` is the dead player's
				   // now, lasting `ticks`, the ragdolls kept to `count`, and hit as a new one is (M275)
	// Bodies between the two worlds (M247): what a character takes from the physics world or gives
	// back to it.
	Remove = 4,	  // the entity `netId` is gone (an item its own motion removed)
	TakeOver = 5, // the body of `netId` leaves the physics world (a prop driven, a body taken over, an item picked up)
	Enter = 6,	  // the body of `netId` joins it: as `body` describes it (Simulation::DescribeBody), made dynamic,
				  // its shapes of category `kind`, at `at` turned `turn`, going `vector` (a driven prop let go);
				  // `mode` 1: a prop of `owner`'s, gone at tick `ticks` (0: never)
	Idle = 7,	  // `netId` is a body nobody drives (a player's left behind): of character `kind`, its capsule
				  // `hitAt` (radius, half height), its centre at `at` turned `turn`, going `vector`, weighing `mass`
	Spawn = 8,	  // `mode` 0: a mod's SpawnShape or SpawnKind as `command` says, its owner (`command.target`)
				  // the NetId it named: what a player spawned is the player's (its caps), which a simulation
				  // without the characters could not tell. A sheet's spawn: `mode` 1 one of the map's kinds
				  // (`kind`), 2 a copy of `netId`'s body (its kind or shape, its size, frozen if it is); at
				  // `at`, turned `turn` (a copy: as its body is), resting on the face of normal `hitVector`
				  // (zero: none); `owner`'s, gone after `ticks` (0: never); welded to the body `made` names
				  // (a loose body, a piece of the level; 0: none), where it was put; `count` 1: on an axle
				  // on it instead (a hinge along the face's normal, through its centre: a wheel)
	// (The physics gun's.)
	Freeze = 9, // the body of `netId` made still where it is (`mode` 1: static, nothing moves it) or let go
				// again (`mode` 0: dynamic, at rest)
	Spin = 10,	// the body of `netId` turning at `vector` (radians a second, about the world's axes)
	// (A sheet's: a loose body's authority.) Its speed kept, it is
	Place = 11,	 // put where `mode` 0: its centre at `at`; 1: moved by `vector`
	Orient = 12, // turned (about its centre) `mode` 0: to `turn`; 1: by `turn` (about the world's axes)
	Scale = 13,	 // made `vector.x` times as big as it was made (its shapes about its origin; its mass with them)
	// Two bodies joined: `netId` a loose body, `owner` a loose body or a piece of the level, held where
	// `at` (in the first's frame) and `hitAt` (in the second's) are. `mode` says how (BodyJoint);
	// `yaw` a rope's or a spring's length (0: as far apart as they are), `mass` a spring's stiffness
	// (cycles a second), `vector` a hinge's axis (the world's); `made` who made it (a player's NetId,
	// 0: nobody's), kept with the joint for its undo.
	Join = 14,
	Unjoin = 15, // every joint of `netId`'s let go
	// What `owner` (a player's NetId) made, taken away: `mode` 0 the newest one thing (a body it
	// spawned, a joint it made: Simulation::UndoMade), 1 all of it.
	Undo = 16,
	// `owner` (a player's NetId) pressed (`mode` 1) or let go of (0) the action `kind` (its bit):
	// the entities it made whose sheets start on that key run those abilities (RunEntityMotions).
	EntityKey = 17,
	// `owner` (a player's NetId) used `netId` (its prompt): its sheet's `starts on used` abilities run.
	Used = 18,
	// The seat `netId`: `owner` sits in it (0: nobody does), holding its movement keys `mode`: bits
	// 0-1 forward + 1 (0 back, 1 none, 2 forward), bits 2-3 right + 1 (M325.3).
	Seat = 19,
};

// How two bodies are joined (a sheet's weld, rope, spring, hinge, pivot, nocollide).
enum class BodyJoint : uint8_t
{
	Weld = 0,	   // as they are now, rigidly
	Rope = 1,	   // no further apart than its length; slack, and they still meet
	Spring = 2,	   // pulled back toward its length, and pushed
	Hinge = 3,	   // their points held together, turning about one axis
	Pivot = 4,	   // their points held together, turning every way
	NoCollide = 5, // they pass through each other, nothing else
	// A wheel on its chassis (M326.1, a CbWheel: Box3D's wheel joint): B turns about its axle, rides
	// up and down on a spring, and may steer about the chassis's up.
	Wheel = 6,
	Count = 7,
};

// What a body may be scaled to (Shape::scale), times as made: smaller is lost in the physics'
// margins, bigger outgrows the level.
inline constexpr float kMinBodyScale = 0.1f;
inline constexpr float kMaxBodyScale = 10.0f;

struct PhysicsEvent
{
	PhysicsEventType type = PhysicsEventType::Push;
	// Where in the step it is applied: 0 after the commands (a kill's ragdoll, a body taken over), 1
	// after the characters move, 2 after the items' own motions (after the physics step: a frag's
	// blast). Nothing waits for a later tick.
	uint8_t phase = 0;
	// Phase 0: after which of the frame's commands (0: the players' joins and leaves; k + 1: command
	// k). Each command's are applied before the next command runs, which may read what they did (a
	// body left behind, taken over in the same tick by another player).
	uint16_t after = 0;
	uint8_t mode = 0;
	uint16_t kind = 0;
	PlayerSlot slot = 0;
	uint8_t count = 0;
	uint32_t netId = 0;
	uint32_t owner = 0;
	uint32_t ticks = 0;
	uint32_t made = 0; // the entity it made (a ragdoll), once applied
	Float3 at, vector, hitAt, hitVector;
	Float3 breaking; // Ragdoll kind 1: what its ragdoll breaks (Tossed: x its speed, y its hole)
	float turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	float yaw = 0.0f, mass = 0.0f;
	std::vector<int32_t> board; // IntoWorld: the item's fields (empty: none)
	std::vector<uint8_t> body;	// Enter: the body's description
	SimCommand command;			// Spawn

	bool operator==( const PhysicsEvent& ) const = default;
};

// Absolute presentation values. A player row follows a participant across
// possession changes. A zero body retires that row. Globals have no owner.
struct IntegerResult
{
	PlayerSlot player = kNoPlayer;
	uint16_t field = 0;
	uint32_t generation = 0;
	uint32_t body = 0;
	int32_t value = 0;

	uint32_t Id() const { return ( uint32_t( player ) << 16 ) | field; }
	bool Removed() const { return player != kNoPlayer && body == 0; }
	bool operator==( const IntegerResult& ) const = default;
};

inline constexpr size_t kMaxIntegerResults = 4096; // three public counters per participant plus globals

// Ordered operations on public bindings after this frame's roster changes.
// Player additions name the generation, never just the reusable slot.
struct IntegerOperation
{
	enum Kind : uint8_t
	{
		Add,
		ResetPlayers, // all active rows of one shared entity field
		ResetGlobal,
		AddPlayers, // all active bindings for this field at the confirmed tick
	};

	Kind kind = Add;
	uint16_t field = 0;
	PlayerSlot player = kNoPlayer;
	uint32_t generation = 0;
	int32_t delta = 0;
	bool operator==( const IntegerOperation& ) const = default;
};

inline constexpr size_t kMaxIntegerOperations = 128;

struct InputFrame
{
	uint32_t tick = 0;
	std::vector<PlayerEvent> events;
	std::vector<SimCommand> commands;
	std::array<PlayerInput, kMaxPlayers> inputs{};
	// The physics world's inputs for a simulation that follows another's physics
	// (Simulation::SetFollowsPhysics): where the pushers stand, and what the characters did to it.
	// Empty otherwise, and never sent (yet: M248).
	std::vector<PusherPlace> pushers;
	std::vector<PhysicsEvent> physics;

	// Confirmed presentation output only. Never fed into simulation decisions.
	std::vector<IntegerResult> results;
	std::vector<IntegerOperation> operations;
	uint64_t resultDigest = 0; // live checkpoint after this frame, independent of the physics checksum

	bool operator==( const InputFrame& ) const = default;
};

// Must be identical on server and clients; the server sends it on join.
// Animation layers per player (a character's state machine has them; mods name the ones they set
// stances on) and stances (names a state machine's conditions read: "pistol"). A stance index in
// AnimState is the schema's index + 1; 0 is none.
// How many layers there are is the server's (SimConfig::layers: its character's and its mods');
// this is only what a layer's number can say in the schema (a byte).
inline constexpr int kLayerLimit = 255;
inline constexpr int kMaxStances = 254;
// A layer's weight eases to where its weight expression says over this long.
inline constexpr float kStanceFadeSeconds = 0.2f;

struct SimConfig
{
	uint32_t tickRate = 60;
	uint32_t subSteps = 4;
	uint64_t seed = 0xC1DEB0C5ull;

	// How long the spawn button's props last (the props mod reads it; nothing else expires by it: what
	// a sheet or a mod spawns lasts as long as it says, else its kind's lifetime, else for ever).
	uint32_t spawnLifetimeSeconds = 20;
	// What a player may leave in the world, and everyone together: the oldest go first.
	uint32_t spawnsPerPlayer = 100;
	uint32_t spawnsGlobal = 512;
	float killY = -20.0f;

	// Memory reserved for Box3D. Only the used part is copied per snapshot.
	uint32_t physicsArenaMB = 256;

	// How players move, unless a mod says otherwise for one of them (move_params.h): the engine's
	// defaults, with the server's options and then its character's values laid over them.
	MoveParams move;

	// How many slots a player has (0: none; a mod then holds items in sockets itself), and the
	// socket (schema order) the selected slot's item is held in.
	uint8_t slots = 0;
	uint8_t slotHand = 0;

	// How much state the server's mods asked for: the fields an entity's board has and the game's
	// (the schema's, per scope). Every simulation of a session sizes its state by these, so they
	// are part of what a snapshot and a state hash are.
	uint16_t fields = 0;
	uint16_t globalFields = 0;
	// And how many motions its mods' sets have, all together: a player has a slot for each.
	uint16_t motions = 0;
	// And how many animation layers a player has: the most its character's state machine or the
	// mods name.
	uint8_t layers = 0;
	// The hybrid's lag compensation (M250): how many ticks back a player's motions (its finds and
	// probes) may meet the other characters, as its input says it saw them (PlayerInput::seenBack).
	// 0: as they are (the inputs model: every client simulates them now). Only a simulation that
	// moves its characters itself keeps them (the server's, a replay's of it).
	uint8_t compensation = 0;

	bool operator==( const SimConfig& ) const = default;

	float TimeStep() const
	{
		return 1.0f / float( tickRate );
	}

	uint32_t SpawnLifetimeTicks() const
	{
		return spawnLifetimeSeconds * tickRate;
	}
};

} // namespace cb
