#pragma once

// The deterministic game simulation. Server and clients run exactly this code.
//
// Determinism contract:
//   Same SimConfig + same sequence of InputFrames => bit-identical state on every platform.
// All state lives in (a) the flecs sim world, (b) SimGlobals and (c) the Box3D arena, and all
// three are captured by Save()/Load().

#include "bytes.h"
#include "components.h"
#include "events.h"
#include "level.h"
#include "mod_schema.h"
#include "motions.h"
#include "physics_arena.h"
#include "physics_threads.h"
#include "puppet.h"
#include "types.h"
#include "world_lifetime.h"

#include "box3d/id.h"
#include "box3d/types.h"
#include "flecs.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <utility>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace cb
{

struct AnimGraph;
class IntegerResults;

// Server-only projection of a hybrid packet. The layout stays identical,
// with constant zero slots where the same body's public results take over.
struct HybridBoardFilter
{
	std::span<const uint16_t> fields;
	const IntegerResults* results = nullptr;
};

// Surface values Box3D needs when a shape is created. Authored through the Material component.
struct ShapeMaterial
{
	float density = 40.0f; // kg/m^3: a crate 0.8 m across is 20 kg
	float friction = 0.6f;
	float restitution = 0.0f;
	// Rolling resistance (balls and capsules: a ball on the ground slows by about `rolling` times
	// gravity), and drag: how fast its speed and spin fade in the air and everywhere, per second.
	float rolling = 0.0f;
	float drag = 0.0f;
};

// The hybrid's lag compensation (M250, SimConfig::compensation): where every character that can be
// hit stood as a tick began (its capsule's centre and size), by NetId.
struct PastCapsule
{
	uint32_t netId = 0;
	b3Vec3 position = {};
	float radius = 0.0f;
	float halfHeight = 0.0f;
};
struct PastCapsules
{
	uint32_t tick = 0;
	std::vector<PastCapsule> capsules; // sorted by NetId
	const PastCapsule* Find( uint32_t netId ) const
	{
		auto at = std::lower_bound( capsules.begin(), capsules.end(), netId, []( const PastCapsule& c, uint32_t id ) { return c.netId < id; } );
		return at != capsules.end() && at->netId == netId ? &*at : nullptr;
	}
};

struct Snapshot
{
	uint32_t tick = 0;
	uint64_t hash = 0;
	std::vector<uint8_t> ecs;	  // canonical ECS + globals image (also what gets hashed)
	std::vector<uint8_t> physics; // arena image followed by the b3World struct
	std::vector<PastCapsules> past; // the characters as the last ticks began, when the config compensates
};

// Singleton sim state that is not a component.
// A player's animation state, copied out of a simulation (where it is a packed block): used like
// a pointer that may be null.
class AnimStateCopy
{
public:
	AnimStateCopy() = default;
	explicit AnimStateCopy( const AnimState& state )
		: m_has( true )
		, m_state( state )
	{
	}
	const AnimState* operator->() const
	{
		return &m_state;
	}
	const AnimState& operator*() const
	{
		return m_state;
	}
	explicit operator bool() const
	{
		return m_has;
	}
	bool operator==( std::nullptr_t ) const
	{
		return m_has == false;
	}
	const AnimState* get() const
	{
		return m_has ? &m_state : nullptr;
	}

private:
	bool m_has = false;
	AnimState m_state;
};

// Hashed as raw bytes, so it must stay free of padding.
struct SimGlobals
{
	uint32_t tick = 0;
	// NetIds come from two counters (M247): the physics world's entities' from 1, the characters'
	// (players, the items they make) from kCharacterIdBase. So a simulation without the characters
	// (following another's physics) still names every physics body as the server does.
	uint32_t nextNetId = 1;
	uint32_t nextCharacterId = kCharacterIdBase;
	uint32_t reserved = 0;
	uint64_t rngState = 0;
	uint32_t playerNetIds[kMaxPlayers + 1] = {}; // 0 = slot empty (the last, kNoPlayer, is no one's: no padding after)
	// Only ever grows, so presentation can tell how many impacts it missed. The ring holds the
	// most recent ones, newest at (impactCount - 1) % kImpactHistory.
	uint32_t impactCount = 0;
	// Same shape for mod events.
	uint32_t modEventCount = 0;
	ImpactRecord impacts[kImpactHistory] = {};
	ModEventRecord modEvents[kModEventHistory] = {};
};

static_assert( sizeof( SimGlobals ) == 24 + 4 * ( kMaxPlayers + 1 ) + 8 + kImpactHistory * sizeof( ImpactRecord ) +
											 kModEventHistory * sizeof( ModEventRecord ),
			   "SimGlobals has padding: it is hashed as raw bytes" );

// What a ray hit, for server mods (hitscan weapons, line of sight).
struct RayHit
{
	uint32_t netId = 0; // 0: the level has no entity for it (never happens today)
	// The body it met, when a ray found it: a ragdoll's part's own id (RagdollPartId), else `netId`;
	// 0 when not known (a player's hitbox, a wall's piece).
	uint32_t body = 0;
	b3Vec3 point = {};
	b3Vec3 normal = {};
	float fraction = 1.0f;
	// The hitbox zone ("head", "torso") when the server's hit test found a player; null otherwise.
	const char* zone = nullptr;
};

class Simulation
{
public:
	// `map` is the level to build. It must be identical on the server and every client; the server
	// sends the bytes it loaded to each client on join.
	explicit Simulation( const SimConfig& config, const LevelLayout& map = GetLevelLayout() );
	~Simulation();

	Simulation( const Simulation& ) = delete;
	Simulation& operator=( const Simulation& ) = delete;

	// Advance one tick. frame.tick must equal Tick().
	void Step( const InputFrame& frame );

	// Where the steps' time went, in nanoseconds, since the simulation was made (a tool's figures:
	// nothing in the simulation reads them).
	struct StepProfile
	{
		uint64_t steps = 0;
		// Recorded crowd benchmarks only. These overlap commands, mods and simulation.
		mutable uint64_t holderRebuilds = 0;
		mutable uint64_t holderRebuildNs = 0;
		uint64_t holderObserverNs = 0;
		uint64_t commandsNs = 0;   // events and commands
		uint64_t charactersNs = 0; // the characters' movement, motions and animation
		uint64_t physicsNs = 0;	   // the physics step
		uint64_t afterNs = 0;	   // what is read back from the physics, and the rest
		uint64_t slotsNs = 0;	   // of the characters' part: the slots (selecting, moving, settling)
		uint64_t motionsNs = 0;	   // of it: every driver's motions (the first pass)
		uint64_t moverNs = 0;	   // of it: the movers (the second pass)
		uint64_t animNs = 0;	   // of it: their animation (state and state machine)
		// The physics step's own parts, in milliseconds (the physics library's figures).
		double pairsMs = 0.0;	   // finding new pairs of shapes that may touch
		double collideMs = 0.0;	   // working out the contacts
		double solveMs = 0.0;	   // the solver, all of it: the four below are inside it
		double constraintsMs = 0.0; // contacts and joints solved
		double transformsMs = 0.0; // bodies moved, their boxes kept
		double refitMs = 0.0;	   // the tree of boxes kept
		double sleepMs = 0.0;	   // islands put to sleep
		double sensorsMs = 0.0;
	};
	// What the physics world holds now.
	struct PhysicsCounts
	{
		int bodies = 0, awakeBodies = 0, shapes = 0, contacts = 0, awakeContacts = 0, joints = 0, islands = 0;
	};
	PhysicsCounts CountPhysics() const;
	const StepProfile& Profile() const
	{
		return m_profile;
	}
	void ProfileHolderIndex( bool enabled )
	{
		m_profileHolderIndex = enabled;
	}

	// The tick that the next Step() will simulate.
	uint32_t Tick() const
	{
		return m_globals.tick;
	}

	// Fast in-process snapshot for rollback. Only valid for this Simulation instance.
	void Save( Snapshot& out );
	void Load( const Snapshot& snapshot );

	// Self-contained state for another process (late join, desync recovery). Slower. Without the
	// characters' past (lag compensation): no simulation that loads one moves the characters with it
	// (a hybrid's clients follow the server's; an inputs server compensates nothing).
	void SavePortable( std::vector<uint8_t>& out, HybridBoardFilter filter = {} );
	// False when the bytes are not an image this simulation can load (M266: never an abort).
	bool LoadPortable( const std::vector<uint8_t>& in );

	// The physics world's inputs (M246; ROADMAP step 3; physics_inputs.cpp). Characters read the
	// physics world and never write it themselves: what they do to it goes in by its inputs, which
	// each step makes (PhysicsMade: the pushers' places) or, following another simulation's physics,
	// takes from its frame instead (InputFrame::pushers), whatever its own characters do.
	void SetFollowsPhysics( bool follows )
	{
		m_followsPhysics = follows;
	}
	bool FollowsPhysics() const
	{
		return m_followsPhysics;
	}
	// What the last step put into the physics world (its tick, its pushers' places, the physics
	// events it applied, each with what it made): what a follower is given for that tick.
	const InputFrame& PhysicsMade() const
	{
		return m_physicsMade;
	}
	// Of the last step's commands, by index, those a follower skips and could do without (M256: a
	// hybrid server leaves them out of its clients' frames): its FollowerSkips, but an item into a
	// container (that uses up a NetId of the physics world even there). Empty for a follower.
	const std::vector<uint8_t>& FollowerSkipped() const
	{
		return m_followerSkipped;
	}
	// Every mod event the last step recorded (the ring keeps the last kModEventHistory), once asked
	// for (a server: its mods read them, M258; a hybrid one sends each to its clients with the
	// character it is at, M257): whether a command said it (a mod's Emit) or the simulation did (a
	// motion, a marker, a slot's use: what a player's own game says of its own character too), and
	// the character it is at (EventCharacter then; 0: none).
	struct StepEvent
	{
		ModEventRecord record;
		uint32_t character = 0;
		bool command = false;
	};
	void KeepStepEvents( bool keep )
	{
		m_keepStepEvents = keep;
	}
	// A host's threads for the characters' movers and animation (M258), or none (this thread): `run`
	// calls fn( i ) for every i below count, on any of them, and returns when all are done. Each
	// mover reads the world as the tick found it (its bodies move in the step), so the results are
	// the same on any number of threads.
	using ParallelFor = std::function<void( size_t count, const std::function<void( size_t )>& fn )>;
	void SetParallelFor( ParallelFor run )
	{
		m_parallelFor = std::move( run );
	}
	// A mod's events at characters leave the frames (FollowerSkipped): they go with the characters
	// (a hybrid server sending states by priority, M257).
	void SendEventsWithCharacters( bool with )
	{
		m_eventsWithCharacters = with;
	}
	const std::vector<StepEvent>& StepEvents() const
	{
		return m_stepEvents;
	}
	// The character an event at this entity is at: it, or who holds it (0: neither).
	uint32_t EventCharacter( uint32_t netId ) const;
	// The events every client hears, said by a mod (ModSchema::eventsForEveryone): never with a
	// character, always in the frames.
	void SetEventsForEveryone( std::vector<uint8_t> everyone )
	{
		m_eventsForEveryone = std::move( everyone );
	}
	// Hash of the physics world alone: every body that is not a character's, by its components
	// (not its physics handles: those are this world's own).
	uint64_t PhysicsHash() const;
	// Hash of the physics world as Box3D serializes it (M247): every body, shape, joint, contact and
	// its caches. Two simulations with it equal step on alike.
	uint64_t PhysicsWorldHash();
	// Those bytes (tests that say where two worlds differ).
	void PhysicsWorldBytes( std::vector<uint8_t>& out );
	// Which section of the bytes PhysicsWorldBytes last made a byte is in ("contacts, 1234 in"), and
	// the sizes of Box3D's structs as this build lays them out.
	static std::string PhysicsByteSection( size_t at );
	// What that byte is, when it is in the contacts (`bytes`: what PhysicsWorldBytes made).
	static std::string PhysicsContactByte( const std::vector<uint8_t>& bytes, size_t at );
	static std::string PhysicsStructSizes();

	// The characters' states, for the hybrid network model (M248; ROADMAP step 3; stand_ins.cpp).
	// The characters' side of the world is every entity that is not in the physics world: the
	// characters (players, NPCs) with their bodies in the characters' world, what they hold, a prop
	// one drives (CharacterSide). No physics engine internals cross: SaveState writes those entities
	// and the globals, and a description of their bodies (its type, its shapes). `only` != 0: just
	// that character and what it holds.
	// `compact`: what is sent to clients. Where things are and how they move rounded (positions to
	// 1/1024 m, rotations to 1/32768 and then made unit again, velocities to 1/256 m/s): their
	// changes then take fewer bits. Of the globals, whose the slots are alone (all ApplyState reads;
	// M256: the event rings were ~1 KB of every state). This world's own state stays exact.
	void SaveState( std::vector<uint8_t>& out, bool compact = false, uint32_t only = 0, HybridBoardFilter filter = {} );
	// ApplyState makes the characters' side of this world the server's as those bytes have it:
	// every entity's components but its physics handles; a body kept when the server's description
	// of it is the one it was built from, built from the description otherwise; what the server no
	// longer has removed. The physics world is never touched: what is in it here stays (an item
	// the server's character has picked up is taken by the physics event, when this world's physics
	// reaches that tick). `Others`: everyone but `own`'s character and what it holds, which are then
	// stand-ins (nothing in Step() moves or drives them; placed where the server has them), and the
	// globals the characters' side has (the slots' bodies, the mods' global fields). `Own`: only
	// those (a prediction made the server's again). From the first state on Step() moves no
	// character (StepCharacters moves the own one). False (and nothing changed) for bytes that are
	// not a state of this simulation's kind (its config, its components).
	enum class StateApply : uint8_t
	{
		Others,
		Own,
	};
	// `puppets` (M253, Others only): the characters in it that are puppets (by NetId: sim/puppet.h),
	// whose records came without what a puppet's client keeps of its own (PuppetView), and what
	// they hold: of a stand-in already here those components stay as they are (ApplyPuppets moves
	// it); a new one gets them as the record has them (zeros) until ApplyPuppets.
	bool ApplyState( const uint8_t* data, size_t size, PlayerSlot own, StateApply which, const std::vector<PuppetEntry>* puppets = nullptr );
	// Puppets (M253, M254; sim/puppet.h). A server's: whether an entity is a character a client
	// draws as one (a slot's or a mod's, not a driven prop or a body nobody drives), and the puppet
	// of one in the world as it is (`input` the slot's last, for its view; null: an NPC's own).
	bool IsPuppet( flecs::entity e ) const;
	// What a character carries, by kind, and which of them are in use (a bit each): of its items, or
	// as its puppet says on a client (M260). At most kPuppetKinds.
	void KindsOf( uint32_t netId, uint16_t* kinds, uint8_t& count, uint16_t& inUse ) const;
	// Its index of who holds what, made now if it is stale: then threads may read it (KindsOf).
	void IndexItems() const
	{
		ItemsOf( 0 );
	}
	bool PuppetOf( uint32_t netId, const PlayerInput* input, Puppet& out ) const;
	// Where a puppet says its character is, and facing.
	static Transform PuppetPlace( const Puppet& p );
	// A record of SaveState as a puppet's client is sent it (the entity's or what it holds): what that
	// client keeps of its own as zeros (where it is and how it moves, its character and animation, its
	// motions, its movement, a mod's driving; its slots' last keys), so they never change.
	void PuppetView( const uint8_t* record, uint32_t size, std::vector<uint8_t>& out ) const;
	// The same into `out` (`size` bytes), on any thread once PrepareViews ran on the simulation's
	// (M258: a state's thousands of views are made on the state threads, with no lookups in the
	// world there). PrepareViews again when the components or the shared fields change.
	void PrepareViews();
	void PuppetViewTo( const uint8_t* record, uint32_t size, uint8_t* out ) const;
	// Which entity fields (by board slot) a puppet's view keeps (M255: BoardField::shared); the rest
	// are zeros there, their player's alone. Unset (empty): all of them.
	void SetSharedFields( std::vector<uint8_t> shared )
	{
		m_sharedFields = std::move( shared );
		m_viewKinds.clear(); // (PrepareViews again)
	}
	// A client's, after ApplyState with them: each stand-in placed where its puppet says at `tick`
	// (gone on from there a little when that one is older), its character as it says, and, with
	// `step`, its animation run up to the state (the end of the tick before `tick`), each of its
	// layers in the state the puppet says.
	void ApplyPuppets( const std::vector<PuppetEntry>& puppets, uint32_t tick, bool step = true );
	// Whether ApplyState has run: the characters are the server's.
	bool FollowsServer() const
	{
		return m_followsServer;
	}
	bool IsStandIn( uint32_t netId ) const;
	// For tests of the hybrid: every body on the characters' side (characters, what they hold, a
	// driven prop) moved by up to `metres` and given a velocity of its own, from `seed`. A follower's
	// physics world must not change at all for it (the physics reads no character: it is given the
	// pushers' places and the events).
	uint32_t ScrambleCharacters( uint32_t seed, float metres ); // (how many it moved)
	// The hybrid's prediction: `slot`'s character (the one that is not a stand-in) and what it holds
	// do tick `tick` with `input`, against the physics world as it is (in the past: the physics is
	// stepped by Step(), and nothing here changes it; what the character does to it is the
	// server's to say, by its events). Tick() stays. `before`: what its motions said on the predicted
	// tick before (M297.5): heard on this one, as the server's motions hear what was said late on the
	// tick before them (a marker the clip crossed, a motion's emit).
	void StepCharacters( uint32_t tick, PlayerSlot slot, const PlayerInput& input, const std::vector<ModEventRecord>& before = {} );
	// An event about another character (M297.5): one a player's motion says with another's body as
	// its B (a punch that landed, a pull). What happens to another player is the server's to say: a
	// player's game does not show its own prediction of one, and the server sends it back.
	bool AboutAnotherCharacter( const ModEventRecord& record ) const;
	// What the own character's motions launched while predicted (M249): the server's own copy comes
	// in its events a round trip and the physics' buffer later, so a client draws this one at once
	// (HybridSession::OwnLaunches). `position` is its grip, `item` the carried copy thrown (0: a
	// new one of `kind`). Taken: the list is empty after.
	struct PredictedLaunch
	{
		uint32_t tick = 0;
		uint16_t kind = 0;
		b3Vec3 position = {};
		b3Quat rotation = b3Quat_identity;
		b3Vec3 velocity = {};
		uint32_t item = 0;
	};
	std::vector<PredictedLaunch> TakePredictedLaunches()
	{
		return std::move( m_predictedLaunches );
	}
	// The mod events the own character's prediction said (its item's use, its motions' events: a
	// shot's item.use), taken as the launches are (M297.1): StepCharacters keeps none of its globals,
	// the ring they are in, so its game would show none of them (the server sends a character's own
	// motions' events to everyone but its player, who says them itself).
	std::vector<ModEventRecord> TakePredictedEvents()
	{
		return std::move( m_predictedEvents );
	}
	// Where something thrown with `velocity` from `from` is after `ticks`, flying as a body of the
	// item kind `kind` does (gravity, its drag), stopped at the first thing in its way; `velocity`
	// is then its velocity there (zero once stopped). `ignore`: its own NetId, if it is in the world.
	b3Vec3 FlyItem( uint16_t kind, b3Vec3 from, b3Vec3& velocity, uint32_t ticks, uint32_t ignore = 0 );
	// The components a state's record holds, in its mask's order: each one's name and size (tools
	// that say where a state's bytes go).
	std::vector<std::pair<std::string, uint32_t>> StateComponents() const;

	// Box3D handles for a PhysicsBody component.
	// A kind's parts and the joints between its bodies (M326), made with `root` (where it is now; its
	// owner's, as long as it lasts): the parts, in its list's order (an invalid one for a part whose
	// kind the map lacks).
	std::vector<flecs::entity> MakeParts( flecs::entity root, uint32_t kind, uint32_t owner );
	// An entity, and its whole if it is a part of one, or its parts if it is a whole: all of it goes.
	void DestroyWhole( flecs::entity e );
	// An entity's axle: the hinge it was put on (`spawn ..., on axle`), its motor; false: none.
	bool AxleOf( b3BodyId body, b3JointId& out ) const;
	b3BodyId BodyOf( const PhysicsBody& pb ) const;
	// A ragdoll's part's body, live (its stored handle says the physics world as 0).
	b3BodyId PartBody( const RagdollBodies& parts, int part ) const;
	b3ShapeId ShapeOf( const PhysicsBody& pb ) const;
	// The two Box3D worlds (M247): the physics world (the level, props, debris, items lying about,
	// ragdolls, pushers: a function of its inputs alone) and the characters' (their capsules, a
	// driven prop's body). A body is in one or the other; a stored handle says which (world0: 0 the
	// physics world, 1 the characters'), BodyOf and ShapeOf give the live one.
	b3WorldId PhysicsWorld() const
	{
		return m_physicsWorld;
	}
	b3WorldId CharacterWorld() const
	{
		return m_characterWorld;
	}

	// Hash of the canonical ECS image. Every physics body's pose and velocity is mirrored into
	// components each tick, so this covers the physics state too.
	uint64_t ComputeHash();

	const SimConfig& Config() const
	{
		return m_config;
	}
	const SimGlobals& Globals() const
	{
		return m_globals;
	}
	flecs::world& World()
	{
		return m_world;
	}

	bool IsPlayerActive( PlayerSlot slot ) const
	{
		return slot < kMaxPlayers && m_globals.playerNetIds[slot] != 0;
	}

	// --- Read-only queries (server mods, tools) ------------------------------------------------
	// None of these change the state, and none are used by Step().

	// 0 if the slot is empty.
	uint32_t PlayerNetId( PlayerSlot slot ) const
	{
		return slot < kMaxPlayers ? m_globals.playerNetIds[slot] : 0; // (kNoPlayer: a body no player drives)
	}
	// Null if the slot is empty.
	const Character* PlayerCharacter( PlayerSlot slot ) const;
	// How the player in `slot` moves (move_params.h): the server's parameters, with what mods set for
	// that player. The server's alone when the slot is empty.
	MoveParams PlayerMove( PlayerSlot slot ) const;
	// What a probe of the entity's motions holds on to, if one is out: where the line's end is now
	// (flying toward where it will hold, or holding), whether it holds, and the motion that threw
	// it. False when it has none.
	bool EntityHold( uint32_t netId, b3Vec3& end, bool& holds, uint16_t& motion, bool* missed = nullptr ) const;
	// Who threw it, for an item a motion launched (the player's NetId; 0: nobody, or it was
	// picked up since).
	uint32_t LaunchedBy( uint32_t netId ) const;
	const Transform* EntityTransform( uint32_t netId ) const;
	// A player's animation state, or null.
	AnimStateCopy EntityAnimState( uint32_t netId ) const;
	// A player's motions that are on, as others see them (MotionsOn: up to kMotionsOnShown at once).
	MotionsOn EntityMotionsOn( uint32_t netId ) const;
	// A player's motion clock (M296: its HUD's ready, cooldown, uses and statuses); empty for a puppet.
	// `tick`: the tick its own clock has reached, when not this simulation's (a hybrid client's own
	// character runs ahead of the physics: HybridSession::PredictedTick); 0: this simulation's.
	MotionClock EntityMotionClock( uint32_t netId, uint32_t tick = 0 ) const;
	// Every item a player carries, in the hand or put away, in NetId order.
	std::vector<uint32_t> CarriedItemsOf( uint32_t holder ) const;

	// A new copy of an item kind: its own fields as its kind says they start (ItemShape::fieldDefaults).
	void StartItemFields( flecs::entity item, uint16_t kind );
	bool HasAnimState( flecs::entity e ) const;
	AnimState GetAnimState( flecs::entity e ) const;
	// The entity's board value, or 0 when it has none.
	int32_t BoardValue( uint32_t netId, int slot ) const;
	int32_t GlobalBoardValue( int slot ) const
	{
		return slot >= 0 ? m_globalBoard[size_t( slot )] : 0;
	}
	// The global board: values a mod publishes about the whole game (a round timer, a score). As
	// many as the config says (SimConfig::globalFields).
	const BoardValues& GlobalBoard() const
	{
		return m_globalBoard;
	}
	// An entity's board: all 0 when it has none.
	bool HasBoard( flecs::entity e ) const;
	Blackboard GetBoard( flecs::entity e ) const;
	// A player's motions: where each is (all never used when it has none).
	bool HasMotionState( flecs::entity e ) const;
	MotionState GetMotionState( flecs::entity e ) const;
	// The motions of the player in `slot`, for the debug HUD: a line each that is on (its step, what
	// it waits for, how long, what its cast holds), and the last start refused in the last 3 s and
	// why. Empty without motions.
	std::string DescribeMotions( PlayerSlot slot ) const;
	// The closest thing a ray from `origin` along `translation` hits, skipping entity `ignoreNetId`
	// and disabled bodies (and every player's capsule with `skipPlayers`). Returns false when it hits
	// nothing.
	bool CastRay( b3Vec3 origin, b3Vec3 translation, uint32_t ignoreNetId, RayHit& hit, bool skipPlayers = false );
	// The breakable walls near a point, nearest first: one entity each (a standing piece of it, or
	// the whole wall), to break with BreakWall. A wall is near when one of its pieces' centres is.
	std::vector<uint32_t> BreakablesNear( b3Vec3 point, float radius ) const;
	// (M292) Whether something static (the level, a wall that breaks) is in the way from `from` to
	// `to`: a blast's cover.
	bool LevelBetween( b3Vec3 from, b3Vec3 to ) const;
	// A motion's probe from `origin` along `translation`: its shape swept, turned to the line (a line
	// without one: CastRay). What it meets first.
	bool CastProbe( const Motion& m, b3Vec3 origin, b3Vec3 translation, uint32_t ignoreNetId, RayHit& hit );
	// How far a ball of `radius` travels from `origin` along `direction` (unit length) before the
	// static level stops it (every shape it has, meshes and terrain included), at most `maxDistance`.
	// A camera's question: presentation only, nothing in the simulation depends on it.
	float StaticFreeDistance( b3Vec3 origin, b3Vec3 direction, float maxDistance, float radius );
	// The level this simulation was built from (templates, spawn template).
	const LevelLayout& Map() const
	{
		return m_map;
	}
	// Where a player in `slot` appears when joining or respawning.
	b3Vec3 SpawnPoint( PlayerSlot slot ) const;
	b3Vec3 SpawnPlace( PlayerSlot slot ) const;
	b3Vec3 OutOfTheGround( b3Vec3 place ) const;
	// How far under a point the level is, `far` at most.
	float LevelBelow( b3Vec3 from, float far ) const;

	// The item `holder` (a player's NetId) holds in `socket`, or 0.
	// The item `holder` has in use in `socket` (stowed items are in nobody's hand), or 0.
	uint32_t HeldItemOf( uint32_t holder, uint32_t socket ) const;

	// The characters a body may be (ModSchema::characters, in its order): each its state machine
	// (sim/anim_graph.h, compiled against the server's schema) and its capsule. Like the map they
	// must be the same everywhere, so they travel in the schema; set them before the first Step.
	// [0] is the server's own, every player's unless a SetCharacter says another. A character with
	// no state machine: its bodies' animation states carry how they move and nothing plays.
	struct CharacterBody
	{
		std::shared_ptr<const AnimGraph> graph;
		float radius = kDefaultCapsuleRadius;
		float halfHeight = kDefaultCapsuleHalfHeight;
		// Its movement values, laid over the server's (SimConfig::move) for its bodies.
		std::vector<std::pair<uint8_t, float>> move;
		// Whether its bodies may look out of their eyes (CharacterInfo::firstPerson): without, a
		// first-person view in the input is the third-person one (the body does not turn to face
		// the camera for it).
		bool firstPerson = true;
		// Whether its bodies fall as the ragdoll (CharacterInfo::ragdoll).
		bool ragdoll = true;
		// Which animation packs fit it (CharacterInfo::packs; empty: all).
		std::vector<uint8_t> packs;
	};
	void SetCharacters( std::vector<CharacterBody> characters );
	// Every character of a schema as the simulation runs it (its state machine compiled against the
	// schema, its capsule, its movement): what a client, a replay and a test hand SetCharacters.
	// False, with `error`, when a state machine does not compile.
	static bool CharactersOf( const ModSchema& schema, std::vector<CharacterBody>& out, std::string& error );
	// Character 0's state machine alone (its capsule the default): a server or a test with one.
	void SetAnimGraph( std::shared_ptr<const AnimGraph> graph )
	{
		m_characters.front().graph = std::move( graph );
	}
	// Character 0's state machine.
	const AnimGraph* Graph() const
	{
		return m_characters.front().graph.get();
	}
	// Which character a body is (0 for one with no CharacterKind, or an index past the list), and
	// that character.
	uint16_t CharacterOf( flecs::entity e ) const;
	const CharacterBody& Body( uint16_t character ) const
	{
		return m_characters[character < m_characters.size() ? character : 0];
	}
	size_t CharacterCount() const
	{
		return m_characters.size();
	}
	// The mods' animation packs (compiled from the schema), whose layers players can swap to.
	// The bodies of items lying in the world, by kind (ModSchema::itemShapes); set before the first
	// Step, like the graph.
	void SetItemShapes( std::vector<ItemShape> shapes )
	{
		m_itemShapes = std::move( shapes );
		m_anyBreaks = std::any_of( m_itemShapes.begin(), m_itemShapes.end(), []( const ItemShape& s ) { return s.breakSpeed > 0.0f; } );
	}
	// Slots: which one a player has selected (kNoSlot: none, or no slots), what is in one.
	uint8_t SelectedSlot( uint32_t player ) const;
	uint32_t SlotItem( uint32_t player, uint8_t slot ) const
	{
		return SlotItemOf( player, slot );
	}
	ItemShape ItemShapeOf( uint16_t kind ) const
	{
		return kind < m_itemShapes.size() ? m_itemShapes[kind] : ItemShape{};
	}
	// What a player uses this tick by its input, as its slots are before the tick changes them:
	// the item in its hand by the use button, and one used by its kind's own key wherever it is
	// carried (ItemShape::use, useAction). `used`: on this tick's press; `inUse`: in use this tick.
	// The simulation's slots and the mods (Context::Used) both read it, so they agree.
	struct ItemUse
	{
		uint32_t item = 0;
		bool used = false;
		bool inUse = false;
	};
	void ItemUses( uint32_t player, const PlayerInput& in, uint8_t prevButtons, ActionBits prevActions, std::vector<ItemUse>& out ) const;
	// Whether this copy was in use on the last tick (a look's "using.<kind>", from the view frame).
	bool ItemInUse( uint32_t item ) const
	{
		return std::find( m_usingItems.begin(), m_usingItems.end(), item ) != m_usingItems.end();
	}
	void SetAnimPacks( std::vector<std::shared_ptr<const AnimGraph>> packs )
	{
		m_animPacks = std::move( packs );
	}
	// The motions the server's mods provide (sim/motions.h), compiled from the schema: run for every
	// player, every tick, before the mover. Null: none.
	// (More of them than the config has slots for are not run at all: the config was not made for
	// this schema.)
	void SetMotions( std::shared_ptr<const Motions> motions );
	const std::vector<std::shared_ptr<const AnimGraph>>& Packs() const
	{
		return m_animPacks;
	}

	// 0 if not found. Lookup only; never iterate this for simulation order.
	flecs::entity FindEntity( uint32_t netId ) const;
	// A ragdoll's part by its id (RagdollPartId): the ragdoll and which part; false for any other id.
	bool PartOf( uint32_t id, flecs::entity& ragdoll, int& part ) const;
	// The entity a body is of (a ragdoll's for one of its parts; the body's own entity otherwise).
	flecs::entity EntityOfBody( uint32_t id ) const;
	// A body by its id: an entity's (its PhysicsBody) or a ragdoll's part; invalid for neither.
	b3BodyId BodyById( uint32_t id ) const;

	// Entities in canonical (NetId) order.
	struct EntityRef
	{
		uint32_t netId;
		flecs::entity_t entity;
	};
	const std::vector<EntityRef>& Entities() const
	{
		return m_entities;
	}
	// As CarriedItemsOf, with entity handles for reading components. Valid until the world changes.
	const std::vector<EntityRef>& CarriedItemRefs( uint32_t holder ) const;
	// Every item lying in the world (held by no one), in NetId order: an index, not a scan.
	const std::vector<EntityRef>& WorldItems() const
	{
		return ItemsOf( 0 );
	}

	size_t PhysicsBytesInUse() const
	{
		return m_arena->UsedBytes();
	}

	// The physics step's tasks go to the process's physics threads (PhysicsThreads::Start), or run
	// on the stepping thread (the default). What is simulated is the same either way.
	void SetPhysicsThreaded( bool threaded )
	{
		m_tasks->threaded = threaded;
	}
	// For tests: the number of workers simulations made from now on have (kPhysicsWorkers; what is
	// simulated must not depend on it).
	static void SetWorkersForNewSimulations( uint32_t workers );

private:
	struct SnapComponent
	{
		flecs::entity_t id;
		uint32_t size;
	};

	void RegisterComponents();
	template <typename T>
	void RegisterSnapComponent();
	// A component's id in this world, registered at construction (M270). world.component<T>()
	// registers again on every call, writing flecs' statics for the type: two simulations doing it
	// on two threads at once raced (ThreadSanitizer, the network tests' clients).
	template <typename T>
	flecs::entity_t IdOf() const
	{
		return flecs::_::type<T>::id( m_world.c_ptr() );
	}

	void BuildLevel();
	// A new entity with the next NetId of its side (SimGlobals::nextNetId): the characters' for a
	// player and what characters make (an item launched, given, split), the physics world's for the rest.
	flecs::entity CreateEntity( bool character = false );
	void DestroyEntity( flecs::entity e );

	// The physics world's inputs (physics_inputs.cpp).
	bool m_followsPhysics = false;
	InputFrame m_physicsMade;
	void PlacePushers( const InputFrame& frame );
	void MakePusherPlaces( std::vector<PusherPlace>& out );
	// Physics events: queued while characters act, applied at one point (after the characters move,
	// before the physics step); a follower applies its frame's instead of its own.
	std::vector<PhysicsEvent> m_physicsQueue;
	void ApplyPhysicsEvents( const InputFrame& frame, uint8_t phase, uint16_t after = 0 );
	void ApplyPhysicsEvent( PhysicsEvent& event );
	// A body leaving the physics world for a character (M247): its handle, kept until the TakeOver
	// event that destroys it is applied (this step), and the event queued. What reads it meanwhile
	// reads the character's own.
	std::vector<std::pair<uint32_t, b3BodyId>> m_leaving;
	void LeavePhysics( flecs::entity e, b3BodyId physicsBody );
	// An item a character lets go of: out of its hand now, into the world when the events are applied.
	// (`rest`: the face it is put on, its normal: it rests on it, not in it; none: where it is said.)
	void QueueIntoWorld( flecs::entity item, b3Vec3 grip, b3Quat rotation, b3Vec3 velocity, uint32_t owner = 0, uint32_t lifetimeTicks = 0,
						 b3Vec3 rest = {} );
	// The entity with this NetId, made when there is none (what a follower's events name).
	flecs::entity EntityWithId( uint32_t netId );
	PhysicsEvent RagdollEvent( flecs::entity player, uint32_t lifetimeTicks ) const;

	// The characters' states (stand_ins.cpp).
	bool m_followsServer = false;
	uint32_t m_localCharacterId = kLocalCharacterIdBase; // (not the server's: CreateEntity)
	bool m_predicting = false; // (StepCharacters)
	std::vector<PredictedLaunch> m_predictedLaunches;
	std::vector<ModEventRecord> m_predictedEvents;
	// On the characters' side (SaveState), or in the physics world (a body there, a ragdoll, a pusher).
	bool CharacterSide( flecs::entity e ) const;
	bool PhysicsSide( flecs::entity e ) const;
	// (Only on the characters' side: what went into the physics world since its state is this
	// world's own, whatever it was.)
	bool StandsIn( flecs::entity e ) const
	{
		return m_followsServer && e.has<StandIn>() && PhysicsSide( e ) == false;
	}
	// An entity's bodies described (the PhysicsBody's, or the ragdoll's parts), and built again.
	void DescribeBodies( flecs::entity e, std::vector<uint8_t>& out ) const;
	void DescribeBody( b3BodyId body, std::vector<uint8_t>& out ) const;
	// How a body is built from its description: as described; placed (kinematic, a static one static:
	// a stand-in, a driven prop); dynamic, weighing what its shapes do (a driven prop let go of).
	enum class BuildAs
	{
		Described,
		Placed,
		Dynamic,
	};
	b3BodyId BuildBody( ByteReader& r, b3WorldId world, BuildAs as, Transform at, b3Vec3 linear, b3Vec3 angular, b3ShapeId& first );
	// A body moved to the other world (M247: a prop driven, and let go of): the same body, built
	// there from its description, where it is and as fast; the old one is gone. Its new handles.
	PhysicsBody MoveBodyToWorld( b3BodyId body, b3WorldId to );
	void DestroyBodies( flecs::entity e );
	// Gone from the server's world: its bodies and the entity, nothing else.
	void RemoveForState( flecs::entity e );
	int SnapIndex( flecs::entity_t id ) const;

	flecs::entity CreateProp( ShapeKind kind, b3Vec3 position, b3Quat rotation, b3Vec3 halfExtents, b3Vec3 velocity,
							  uint32_t owner, uint32_t lifetimeTicks, const ShapeMaterial& material = {} );
	// Builds an entity from a map template: shape, body, material and initial velocity all come
	// from the authored values, with the engine's defaults for anything the author left alone.
	// `standing`: a static body whatever the template says (a breakable's piece left standing).
	// `loose`: a loose body even when the kind's is static (frozen: nothing moves it, a spawn takes it
	// away), not a piece of the level.
	flecs::entity CreateFromTemplate( uint32_t templateIndex, b3Vec3 position, b3Quat rotation, b3Vec3 extraVelocity,
									  uint32_t owner, bool standing = false, bool loose = false );
	// A breakable's pieces within `radius` of `blast` (all of them when `radius` is 0) fly away from
	// `from` (the blast itself unless given: a body that struck it flings them from behind where it
	// struck, M280) at `speed / (1 + distance)`; then any standing piece no chain of touching pieces
	// joins to a held one falls. `target` is the whole wall or any piece of it left standing.
	// `rubbleTicks` > 0: the pieces that go are removed after that long.
	void BreakWall( flecs::entity target, b3Vec3 blast, float radius, float speed, uint32_t rubbleTicks, const b3Vec3* from = nullptr );
	// A glued breakable (EntityTemplate::glue) where the map places it: its pieces made at once, the
	// held ones static, welded where they touch.
	void CreateGluedWall( uint32_t templateIndex, b3Vec3 position, b3Quat rotation );
	// After a step: the welds pulled harder than their glue, broken; then any glued piece left with
	// no weld is loose (rubble).
	void BreakGlue();
	void LoosenPieces();
	flecs::entity CreatePlayer( PlayerSlot slot );
	// Bodies nobody drives, and taking them over (M220).
	flecs::entity CreateIdleBody( uint16_t character, b3Vec3 feet, float yaw, b3Vec3 velocity );
	b3BodyId CreateIdlePhysics( const Shape& shape, const Transform& t, b3Vec3 velocity, float mass, b3ShapeId& shapeId );
	void MakeIdle( flecs::entity e );
	void MakeDriven( flecs::entity e, PlayerSlot slot );
	// A prop taken over (M221) and given back; its bounds holding its move back.
	void DriveProp( flecs::entity e, PlayerSlot slot );
	void ReleaseProp( flecs::entity e );
	// Everyone who moves this tick: the players, by slot, then the bodies mods drive, by NetId.
	struct DriverRef
	{
		uint32_t netId;
		PlayerInput input;
		int slot; // -1: a mod's
	};
	std::vector<DriverRef> m_drivers;
	void HoldBackProp( flecs::entity e, const DrivenProp& prop, b3Vec3 start, float startYaw, Transform& t, Character& c );
	void Possess( PlayerSlot slot, flecs::entity body );

public:
	// Whether a body may be seen through its eyes: its character's first-person camera, and not a prop.
	bool SeenInFirstPerson( flecs::entity e ) const;
	// The point a body's third-person camera orbits, given where the body is (its Transform): the
	// view pivot above its centre (a driven prop's own centre, below the mover's), where its line of
	// sight passes and its lines start.
	b3Vec3 ViewPivot( flecs::entity e, b3Vec3 position ) const;
	// Whether a slot may drive it (Possess): a character's body nobody drives, or a loose prop.
	bool Possessable( flecs::entity e ) const;

private:
	void PlaceCharacter( flecs::entity e, b3Vec3 position, float yaw );
	b3ShapeId CreateShape( b3BodyId body, const Shape& shape, uint64_t category, const ShapeMaterial& material = {} );
	// A convex hull of `points` (in the body's frame); null if they make none (all in a plane).
	b3ShapeId CreateHullShape( b3BodyId body, const std::vector<b3Vec3>& points, uint64_t category, const ShapeMaterial& material = {} );
	// A body's shapes as a set says (each piece where it is in the body's frame); the first one's
	// id, and in `bounds` the half size of a box about the body's origin that holds them all.
	b3ShapeId CreateShapeSet( b3BodyId body, const std::vector<LevelBox>& set, uint64_t category, const ShapeMaterial& material,
							  b3Vec3& bounds );
	// A level piece of a triangle mesh or a height field (static only), at the body's origin.
	b3ShapeId CreateSurfaceShape( b3BodyId body, const LevelBox& piece );
	// One shape of a body, `at` in its frame (a hull's `points` in its own); `bounds` grows to hold it.
	b3ShapeId CreatePiece( b3BodyId body, uint64_t category, const ShapeMaterial& material, ShapeKind kind, b3Vec3 half, b3Transform at,
						   const std::vector<b3Vec3>* points, b3Vec3& bounds );
	// The body's shapes' densities scaled so it weighs `mass` (nothing for 0).
	void WeighBody( b3BodyId body, float mass );
	// A body's handles as a component keeps them: which world it is in, not the world's id.
	PhysicsBody MakePhysicsBody( b3BodyId body, b3ShapeId shape ) const;

	void ApplyEvents( const InputFrame& frame );
	void ApplyCommands( const InputFrame& frame );
	void ApplyCommand( const SimCommand& command );
	bool FollowerSkips( const SimCommand& command ) const;
	bool FollowerDrops( const SimCommand& command ) const;
	std::vector<uint8_t> m_sharedFields;
	std::vector<uint8_t> m_viewKinds; // by snapshot component: PuppetView's (ViewKind)
	std::vector<uint8_t> m_followerSkipped;
	bool m_keepStepEvents = false;
	bool m_eventsWithCharacters = false;
	std::vector<uint8_t> m_eventsForEveryone;
	bool ForEveryone( uint32_t type ) const
	{
		return type < m_eventsForEveryone.size() && m_eventsForEveryone[type] != 0;
	}
	bool m_recordingCommand = false;
	std::vector<StepEvent> m_stepEvents;
	void DropController( flecs::entity e ); // (a body nobody drives, or a prop, again)
	// A Spawn physics event's entity: a mod's (SpawnShape, SpawnKind: as its command says), or a sheet's
	// (SpawnByMotion: one of a kind, a copy), its owner a NetId.
	void SpawnFromCommand( const SimCommand& command );
	void SpawnFromEvent( const PhysicsEvent& event );
	// A motion's spawn line, on the server: the Spawn event (or the item launched) where the aim meets.
	void SpawnByMotion( flecs::entity e, const Character& c, const Transform& t, const PlayerInput& in, const Motion& m,
						const MotionEffect& effect, const AnimGraphInputs& values, const Blackboard& board );
	// A body a spawn may copy: a loose one of a kind or a plain shape (not an item, a ragdoll, a chest,
	// a wall's piece, a body a player drives or left).
	bool CopyableBody( flecs::entity source ) const;
	// The map's kind of that name (Fnv32), kNoTemplate for none.
	uint32_t KindNamed( uint32_t nameHash ) const;
	// An entity just made put on the face of `normal` through `point`, not in it: moved out along the
	// normal until its bounds touch the point. A zero normal: left where it is.
	void RestOn( flecs::entity e, b3BodyId body, b3Vec3 point, b3Vec3 normal, const std::vector<flecs::entity>& parts = {} );
	uint32_t ResolveTarget( uint32_t target ) const;
	void ApplyImpulse( flecs::entity e, const SimCommand& command );
	void KillPlayer( flecs::entity e, const SimCommand& command );
	void RespawnPlayer( flecs::entity e, const SimCommand& command );
	// M249: a living character tossed (CommandType::Toss); those down get up (in the step).
	void TossPlayer( flecs::entity e, const SimCommand& command );
	// The last hit a Kill or a Toss says (a: where, b: the change of velocity), on the ragdoll its
	// event makes or keeps (M275: one way for both).
	static void SetRagdollHit( PhysicsEvent& event, const SimCommand& command );
	// A character dead or down: still, and out of the physics world's queries.
	void LeaveBody( flecs::entity e, Character c );
	void RunGetUps();
	// A ragdoll as a Ragdoll physics event says (RagdollEvent makes one from a player).
	flecs::entity CreateRagdoll( const PhysicsEvent& event );
	void EnforceRagdollCap( uint32_t cap );
	void MoveCharacters( const InputFrame& frame );
	// Slots (types.h): each player's intent of this tick, before anything asks what it holds.
	void StepSlots( const InputFrame& );
	// The item a player has in a slot (0: none).
	uint32_t SlotItemOf( uint32_t holder, uint8_t slot ) const;
	// A new arrival finds its slot (its kind's own, pushing out what is there; else the first free
	// one). False when there is none: the player cannot carry it.
	bool GiveSlot( flecs::entity player, flecs::entity item, bool select );
	// Up to `count` of `from`'s stack onto `onto`, a stack of the same kind with room (the rest of
	// `from` stays; all of it: `from` is gone). False, and nothing done, when they do not stack.
	bool MergeStacks( flecs::entity from, flecs::entity onto, uint32_t count );
	// Into a container's slots: onto a stack of its kind with room, else the first free slot. False
	// (and the item as it was) when it is full.
	bool PutInContainer( flecs::entity box, flecs::entity item );
	// The selected slot's item is in the hand; every other slotted item is stowed in its holster.
	void SettleSlots( uint32_t holder, uint8_t selected );
	// Out of the bag: thrown a little, from the chest, the way the player looks.
	void ThrowOut( flecs::entity item, const Transform& from, uint16_t cameraYaw );
	// The parameters the mover uses for this player: the server's, with what mods set for it.
	MoveParams MoveOf( flecs::entity e ) const;
	// Throws `motion`'s probe for the player `e` along its look: false when it finds nothing.
	bool AttachHold( flecs::entity e, const Transform& t, const PlayerInput& in, const Motion& motion, size_t index, uint32_t& holdTick );
	// Where a hold is, in the world; false when what it held on to is gone.
	bool HoldPoint( const MotionHold& hold, b3Vec3& point ) const;
	// A line in flight goes on one tick: what it meets on the way it takes hold of (its motion takes
	// effect from now, and says its hold event), or at the end of its range it has found nothing.
	void FlyHold( flecs::entity e, MotionState& motion );
	// `hold` takes hold of what `hit` found: a player or a loose body it follows, else the world.
	void HoldOn( MotionHold& hold, const RayHit& hit ) const;
	// What a probe's hit is: kProbeHoldsLevel, kProbeHoldsBodies, or kProbeHoldsCharacters with kProbeHoldsPlayers for a person's (motions.h).
	uint8_t HoldKind( const RayHit& hit ) const;
	// The effects of the motions that are on for the player `e` this tick: impulses, forces and
	// links, on the player (`c`, not yet stored) and on their targets.
	struct MotionEnd;
	// Fields that keep entities (Motions::entitySlots): one naming an entity that is gone is emptied.
	// True when one was.
	bool ForgetGone( Blackboard& board ) const;
	// Whether a body the player threw is still out of its hands (its mark lasts).
	bool Threw( flecs::entity e, uint32_t body ) const;
	MotionEnd ResolveEnd( flecs::entity self, const Transform& t, const MotionTarget& target, const MotionHold* hold,
						  const Blackboard& board ) const;
	b3Vec3 EndVelocity( const MotionEnd& end, const Character& c ) const;
	void PushEnd( const MotionEnd& end, Character& c, b3Vec3 change );
	// The end an entity is (a live player, a dynamic body that is not a ragdoll); None otherwise.
	MotionEnd EndOf( flecs::entity self, const Transform& t, flecs::entity who ) const;
	// The end a body is by its id (a field's, a set's): a ragdoll's part too.
	MotionEnd EndOfBody( flecs::entity self, const Transform& t, uint32_t id ) const;
	// The body a freeze acts on: a prop's or an item's lying about (not a player's, a ragdoll's,
	// the level's); false when `who` is none. A frozen one is static, its shapes still a body's.
	bool FreezableBody( flecs::entity who, b3BodyId& body ) const;
	// The same by a body's id: a ragdoll's part's too (RagdollPartId).
	bool FreezableBody( uint32_t id, b3BodyId& body ) const;
	// What a player made and still has, newest first: the bodies it spawned (Spawned::owner, in the
	// physics world, items aside: a game's, picked up and thrown) and the joints it made (its NetId
	// and the tick, kept as the joint's user data). Undone: the newest, or all of it.
	void UndoMade( uint32_t owner, bool all );
	// Entities' own sheets (M325, a sheet's "entity KIND"), on every machine in the physics world:
	// every tick, each of its `runs while` abilities whose condition its fields meet; on its owner's
	// key (`key` its bit, -1: none), its `starts when KEY pressed|released` ones, once.
	void RunEntityMotions( int key = -1, bool down = false, uint32_t owner = 0 );
	void RunEntityMotion( flecs::entity e, const Motion& m );
	// Its `starts on used` abilities (a player used its prompt: M325.1).
	void RunEntityUsed( uint32_t netId, uint32_t user );
	// The seats someone sits in, and what is joined to each (M325.3): made each tick before the
	// entities' sheets run, for a wheel's driven, drive_forward, ... (body, its seat's NetId).
	void FindDriven();
	// Its seat's reads for an entity's sheet (AnimExpr::Driven ... WheelSide), from FindDriven's.
	void DrivenValues( b3BodyId body, AnimGraphInputs& values ) const;
	// A seat's driver stands up, or sits (M325.3): the server's events, on every machine.
	void SeatEvent( uint32_t seat, uint32_t driver, int forward, int right );
	// The motions of each kind of the map (its index) run by its entities (M325); and the actions
	// they start on, their owners' keys (sent as EntityKey events).
	std::vector<std::vector<uint16_t>> m_entityMotions;
	ActionBits m_entityKeys = 0;
	uint32_t m_entityUser = 0; // (who used the entity whose `starts on used` runs: a seat's `seat user`)
	std::vector<std::pair<b3BodyId, uint32_t>> m_driven; // (FindDriven's: a body joined to a seat someone sits in)
	// A loose body made `scale` times as big as it was made (PhysicsEventType::Scale; Shape::scale).
	void ScaleBody( flecs::entity e, b3BodyId body, float scale );
	// A body's welds made again, after its type changed, with a static body first (Box3D's rule).
	void TurnWelds( b3BodyId body );
	// What a joint may hold: a loose body, or a piece of the level (static).
	bool JoinableBody( flecs::entity who, b3BodyId& body ) const;
	bool JoinableBody( uint32_t id, b3BodyId& body ) const;
	// Two bodies joined as a Join event says (PhysicsEventType::Join).
	void MakeJoint( const PhysicsEvent& event, b3BodyId a, b3BodyId b, const TemplateJoint* wheel = nullptr );
	// Each tick, before the physics step (M326.1): every wheel (WheelRole) driven by whoever sits in a
	// seat joined to it (its throttle, its steering, its brake), else turning free.
	void DriveWheels();
	// A player sits in a seat (`seat user`, or a kind's CbSeat), if it is free: on every machine, its seat's
	// side; the server sits the player down, if it can sit.
	void SitIn( flecs::entity seat, uint32_t user, bool passenger );
	// A line's change to the loose body `id` (a freeze, an unfreeze, a place, an orient, a scale): a
	// physics event, so every machine makes it on the same tick.
	void ChangeBody( flecs::entity e, const Character& c, const Transform& t, const PlayerInput& in, const Motion& m, const MotionEffect& effect,
					 const AnimGraphInputs& values, uint32_t id, const Blackboard& board );
	// What an expression reads of a body (AnimExpr::VarKind::BodyScale, BodyStatic): `user` the simulation.
	static float BodyValue( const void* user, uint8_t kind, uint32_t netId );
	// Where a point of a loose body is now: `local` in its own frame, null its centre (AnimGraphInputs::bodyPoint).
	static bool BodyPoint( const void* user, uint32_t netId, const float* local, float out[3] );
	// Where a field's line met its body, now (its FIELD.at slots), else its centre; false for none.
	bool FieldPoint( const MotionTarget& target, const Blackboard& board, b3Vec3& out ) const;
	bool IsFrozen( b3BodyId body ) const;
	// What is first along a line from the player (its look, or level along its facing), out to
	// `range`, if it is of the kinds `holds` names (kProbeHolds bits): its NetId, or 0.
	uint32_t PickAlong( flecs::entity e, const Transform& t, const PlayerInput& in, float range, bool facing, uint8_t holds, b3Vec3* met = nullptr );
	// What the player's aim meets first, within `range` (PickAlong's line): false for nothing.
	bool AimHit( flecs::entity e, const Transform& t, const PlayerInput& in, float range, bool facing, RayHit& hit );
	// An impulse on `target` along `direction`, after taking away what it replaces.
	void ImpulseEnd( const MotionEffect& effect, float strength, const MotionEnd& target, Character& c, b3Vec3 direction );
	// A find of a motion step that starts now: what its shape overlaps, and what happens to each.
	flecs::entity MotionItemOf( uint32_t holder, const Motion& m );
	// (A find of a set, or with no shape, goes through the set's entities: as `board` has them, or the
	// player's own.)
	void RunFind( flecs::entity e, Character& c, const Transform& t, const PlayerInput& in, const Motion& m, const MotionFind& find,
				  const MotionEnd& self, const MotionEnd& hit, const AnimGraphInputs& values, uint32_t sayer, const Blackboard* board = nullptr );
	// (M290) Where a line's point is now (a find's, a break's, a toward's): false when it has none
	// (a cast that holds nothing). Owner: the feet.
	bool MotionPointAt( flecs::entity e, const Transform& t, const PlayerInput& in, const Motion& m, const MotionPoint& point,
						const AnimGraphInputs& values, b3Vec3& out ) const;
	// What a find's shape overlaps, in the order its lines take them (players first if it says,
	// then the nearest), at most as many as it may: around `place`, pivoting about `pivot`.
	struct Found;
	struct FindPlace
	{
		b3Vec3 place = {};
		b3Vec3 pivot = {};
		b3Quat turn = b3Quat_identity;
	};
	bool PlaceOfFind( flecs::entity e, const Character& c, const Transform& t, const PlayerInput& in, const Motion& m, const MotionFind& find,
					  const AnimGraphInputs& values, FindPlace& out ) const;
	void FindAll( flecs::entity e, const Transform& t, const MotionFind& find, const FindPlace& where, std::vector<Found>& out );
	// What a find's lines read about one thing it found (its distance, whether it is a player, its
	// fields and statuses), and which of the lines' conditions hold for it.
	struct TargetValues;
	uint16_t ReadTarget( const Motion& m, const MotionFind& find, const Found& target, b3Vec3 place, AnimGraphInputs& values, TargetValues& kept ) const;
	// A find's once lines on one thing it found.
	void ActOnFound( flecs::entity e, Character& c, const Transform& t, const PlayerInput& in, const Motion& m, const MotionFind& find,
					 const MotionEnd& self, const MotionEnd& hit, const AnimGraphInputs& values, uint32_t sayer, const Found& target, b3Vec3 place );
	// A grab of the player's current step (M290): what it holds kept, let go or taken in, its once
	// lines on what it takes when the step starts, its forces on everything it holds.
	void RunGrab( flecs::entity e, Character& c, const Transform& t, const PlayerInput& in, const Motion& m, uint16_t motion, const MotionSlot& slot,
				  size_t index, const MotionFind& find, const MotionEnd& self, const MotionEnd& hit, const AnimGraphInputs& values, bool starts );
	// A force on `target` along `direction` this tick (its strength ramped by `ramp`); `other` is the
	// end that takes its reaction. `toward` >= 0: the distance left to the point it goes to (a
	// velocity force then steers the whole velocity, arriving there).
	void ApplyForce( const Motion& m, const MotionEffect& effect, const AnimGraphInputs& values, const MotionEnd& target, const MotionEnd& other,
					 Character& c, b3Vec3 direction, float ramp, float toward );
	// From where an effect on `target` goes toward its point (MotionFrame::Toward): false: none.
	bool TowardOf( flecs::entity e, const Transform& t, const PlayerInput& in, const Motion& m, const MotionEffect& effect, const AnimGraphInputs& values,
				   const MotionEnd& self, const MotionEnd& target, b3Vec3& direction, float& distance ) const;
	// A body the player `e` threw with a mark (M290), and the marked bodies that strike someone.
	void MarkThrown( flecs::entity e, uint32_t body, const MotionEffect& effect );
	void StrikeThrown();
	// A movement parameter given to a player for some seconds (MoveEffects).
	void GiveMove( flecs::entity who, uint8_t param, float value, float seconds );
	// An item's motions (owner item) for an event said at it: each that answers it, once.
	void RunItemMotions( flecs::entity item, int event, bool expiring );
	// The motions an event said at a live item this tick starts (its own expiry runs before it goes).
	void RunItemEvents();
	// A step's walls: those near the owner broken, as its breaks say.
	// (`e` and `in`: the player's, for a break at a point; none: around `at`.)
	void RunBreaks( const Motion& m, const MotionStep& step, const MotionSlot& slot, b3Vec3 at, const AnimGraphInputs& values,
					flecs::entity e = flecs::entity(), const PlayerInput* in = nullptr );
	void ApplyMotionEffects( flecs::entity e, Character& c, const Transform& t, const PlayerInput& in, const MotionState& state,
							 const Blackboard& board, const std::vector<MotionActive>& active, const AnimGraphInputs& values );
	void ExpireSpawned();
	void EnforceSpawnCaps();
	void SyncFromPhysics();
	// Reads Box3D's contact hit events into the impact ring, strongest first.
	void CollectImpacts();
	// Items that break walls (ItemShape::breakSpeed): how they move before the step, and the walls
	// they met in it broken, there and then (so every simulation breaks them on the same tick).
	void RememberBreakers();
	// What a breaker breaks walls with: an item's kind's, a tossed ragdoll's (M249).
	ItemShape BreakerShape( flecs::entity e ) const;
	void BreakByItems();
	// Advances each character's stride and counts a step whenever it completes one.
	void UpdateFootsteps();
	void HandleOutOfBounds();

	void SerializeEcs( std::vector<uint8_t>& out, HybridBoardFilter filter = {} ) const;
	void FilterBoard( HybridBoardFilter filter, const EntityRef& ref, uint8_t* bytes ) const;
	// The ECS's part of a snapshot or an image: false, and nothing changed, when it does not fit
	// (EcsImageFits: its magic, every entity's components whole and of known kinds, NetIds in order,
	// nothing after them). The values in it are taken as they are.
	bool DeserializeEcs( const std::vector<uint8_t>& in );
	bool EcsImageFits( const uint8_t* data, size_t size ) const;

	SimConfig m_config;
	LevelLayout m_map;
	SimGlobals m_globals;
	StepProfile m_profile;
	bool m_profileHolderIndex = false;
	flecs::world m_world;
	std::unique_ptr<PhysicsArena> m_arena;
	std::unique_ptr<PhysicsTasks> m_tasks;
	b3WorldId m_physicsWorld = {};
	b3WorldId m_characterWorld = {};

	std::vector<SnapComponent> m_snapComponents;
	// State whose size the server's mods decide is kept in components that get their size when
	// the world is made (a block of bytes each; 0 bytes: no entity ever has it).
	flecs::entity_t RegisterSizedComponent( const char* name, uint32_t size );
	void SetBoard( flecs::entity e, const Blackboard& board );
	flecs::entity_t m_boardId = 0;
	void SetMotionState( flecs::entity e, const MotionState& state );
	flecs::entity_t m_motionId = 0;
	void SetAnimState( flecs::entity e, const AnimState& state );
	flecs::entity_t m_animId = 0;
	BoardValues m_globalBoard;
	// (M287: what each player carries, by holder, as (holder, item NetId), and one player's items'
	// boards while its motions run, with each one's NetId.)
	std::vector<std::pair<uint32_t, uint32_t>> m_carriedItemsScratch;
	std::vector<MotionInputs::ItemBoard> m_itemBoardsScratch;
	std::vector<uint32_t> m_itemBoardsOf;
	std::vector<EntityRef> m_entities; // sorted by netId

	// Rebuilds m_shapeLookup (shape index -> NetId) for every shape in the world.
	void BuildShapeLookup();
	uint32_t NetIdOfShape( b3ShapeId shape ) const;
	// The body a shape is of: a ragdoll's part's id for one of its shapes, else NetIdOfShape.
	uint32_t BodyIdOfShape( b3ShapeId shape ) const;
	static float RayCallback( b3ShapeId shapeId, b3Pos point, b3Vec3 normal, float fraction, uint64_t material, int triangle,
							  int child, void* context );

	// Lag compensation (M250, SimConfig::compensation): the characters as each of the last ticks
	// began, kept by a simulation that moves its characters itself (a hybrid server's, a replay's of
	// it). While a player's motions run (MoveCharacters), `m_seen` is the tick its input says it saw
	// the others at: its finds and probes meet their capsules there, everything else as it is (the
	// world, a character not kept then, itself). Null: as they are.
	std::deque<PastCapsules> m_past;
	const PastCapsules* m_seen = nullptr;
	uint32_t m_seenBy = 0; // whose motions (as it is itself)
	void RecordPast();
	const PastCapsules* SeenAt( const PlayerInput& input ) const;
	// The capsule `netId` was seen as, when it can be hit now (a character alive, not the one
	// looking); null: it is met as it is.
	const PastCapsule* SeenCapsule( uint32_t netId ) const;
	// A query's character shapes left out, for those met where they were seen instead.
	bool SeenElsewhere( uint32_t netId ) const
	{
		return m_seen != nullptr && netId != m_seenBy && m_seen->Find( netId ) != nullptr;
	}
	// The capsules seen that a ray (or a probe's shape, `proxy`) from `origin` along `translation`
	// meets before `hit` (found: there was one), as the world query does: hit is the nearest.
	void CastSeen( b3Vec3 origin, b3Vec3 translation, const b3ShapeProxy* proxy, uint32_t ignore, RayHit& hit, bool& found ) const;

	// Per-step scratch, never part of the state.
	std::vector<EntityRef> m_scratch;
	std::vector<uint8_t> m_hashScratch;
	std::vector<uint8_t> m_sizedScratch;
	// Shape index -> NetId, rebuilt only when a shape has to be named (impacts, ray casts) and
	// something changed since: a body made or gone, an entity added or removed, a snapshot loaded
	// (the observers in RegisterIndexes). Derived data: never hashed, never in a snapshot.
	std::vector<std::pair<uint32_t, uint32_t>> m_shapeLookup;
	bool m_shapeLookupStale = true;
	// Each holder's items in NetId order (holder 0 means in the world). HeldItem
	// observers maintain both directions. Snapshot and state loads replace whole
	// sets of entities, so rebuild once on the next read. Never hashed or saved.
	struct IndexedItem
	{
		uint32_t holder;
		uint32_t netId;
	};
	mutable std::unordered_map<uint32_t, std::vector<EntityRef>> m_itemsByHolder;
	mutable std::unordered_map<flecs::entity_t, IndexedItem> m_indexedItems;
	mutable bool m_itemsByHolderStale = true;
	void UpdateIndexedItem( flecs::entity e, const HeldItem* item );
	const std::vector<EntityRef>& ItemsOf( uint32_t holder ) const;
	void RegisterIndexes();

public:
	// Tests: every answer of the indexes above is compared with a scan of every entity, and a
	// difference stops the process (a stale index the observers missed). Off in the game.
	static inline bool s_checkIndexes = false;

private:
	std::vector<ImpactRecord> m_impactScratch;
	std::vector<int> m_markerScratch;
	// The characters' second pass (M258): each driver's results, written after all have run.
	struct MovedCharacter
	{
		Character c;
		Transform t;
		AnimState anim;
		b3Transform target{};
		std::vector<int> markers;
	};
	std::vector<MovedCharacter> m_moved;
	std::vector<uint32_t> m_movingApart; // (drivers moved on the host's threads)
	ParallelFor m_parallelFor;
	std::vector<std::pair<uint32_t, uint16_t>> m_heldScratch; // holder NetId, item kind
	std::vector<std::pair<uint32_t, uint16_t>> m_carriedScratch; // the same, with what is put away
	std::vector<std::pair<uint32_t, uint16_t>> m_usingScratch;	 // what each is using this tick ("using.<kind>")
	std::vector<uint32_t> m_usingItems;							 // the same, by the copy

	std::vector<CharacterBody> m_characters = std::vector<CharacterBody>( 1 );
	bool m_someSeenFromBehind = false; // a character without first person (Step narrows the views)
	bool AnyGraph() const;
	std::vector<std::shared_ptr<const AnimGraph>> m_animPacks;
	std::vector<ItemShape> m_itemShapes;
	// Some kind breaks walls (ItemShape::breakSpeed); and those of its copies lying in the world, as
	// they moved before this step (what they had before they hit something).
	bool m_anyBreaks = false;
	std::vector<std::pair<uint32_t, b3Vec3>> m_breakersBefore;
	std::vector<ItemUse> m_useScratch;
	std::shared_ptr<const Motions> m_motions;
	std::vector<ModEventRecord> m_motionEvents;
	std::vector<MotionActive> m_motionActive;
	std::vector<uint32_t> m_findScratch; // what a find's shape overlaps
	// The item motions of each item kind (schema index): places in m_motions' list.
	std::vector<std::vector<uint16_t>> m_itemMotions;
	// What this tick's motions throw (a Launch effect), made once every player has moved: an item
	// of a kind, where, how fast, whose, and for how long.
	struct Launched
	{
		uint16_t kind;
		b3Vec3 position;
		b3Quat rotation;
		b3Vec3 velocity;
		uint32_t owner;
		uint32_t lifetimeTicks;
		uint32_t item = 0; // the carried copy thrown; 0: a new one of `kind`
		b3Vec3 rest = {};  // a spawned one's: the face it rests on (QueueIntoWorld)
	};
	std::vector<Launched> m_launched;
	void CreateLaunched();
	// What players' motions do to other players this tick, kept until every player's motions have
	// run, then applied in the order they were made (MoveCharacters). So whoever has the lower slot,
	// a push is felt on the tick it is given, after the target's own motions, and every motion reads
	// the others' velocities as the tick found them. Scratch: empty between steps.
	struct PlayerPush
	{
		uint32_t netId;
		MotionEffect::Replace replace;
		b3Vec3 change;
	};
	std::vector<PlayerPush> m_playerPushes;
	// The last start of a motion refused for each player, and when (DescribeMotions). Not state:
	// only the debug HUD reads it.
	struct MotionNote
	{
		uint16_t motion = 0;
		MotionRefusal::Why why = MotionRefusal::Why::None;
		uint32_t tick = 0;
	};
	std::array<MotionNote, kMaxPlayers> m_motionNotes{};
	std::vector<MotionRefusal> m_refusalScratch;
	bool m_deferPlayerPushes = false;
	// Each player's character between its motions and its move (MoveCharacters), by slot.
	std::vector<Character> m_turnCharacters;
	void ApplyPlayerPushes();
	// The values of the moves of `motion`'s step that are expressions, read as it starts (MoveValues).
	void KeepMoveValues( flecs::entity e, uint16_t motion, const MotionStep& step, const MotionSlot& slot, const AnimGraphInputs& values );
	// The copy of `kind` the player `holder` carries that a launch throws (in a hand first, then the
	// lowest slot's), not one already thrown this tick; 0: none.
	uint32_t CarriedCopyOf( uint32_t holder, uint16_t kind ) const;
	// An item leaves the hand and lies in the world at its grip (a body of its kind's shape), or
	// the other way round.
	void PutItemInWorld( flecs::entity item, b3Vec3 grip, b3Quat rotation, b3Vec3 velocity );
	void TakeItemFromWorld( flecs::entity item, uint32_t holder, uint8_t socket );
	void RecordModEvent( const ModEventRecord& record );
	// A probe that takes hold says its hold_emits (Motion::holdEvent), with what it holds.
	void SayHold( flecs::entity e, const Motion& m, uint32_t anchor, b3Vec3 point );
	void FollowHolders();
};

} // namespace cb
