#pragma once

// A self-contained copy of what presentation needs from one simulation state. Renderers only ever
// see frames; where one comes from (a simulation in this process: capture.h; bytes from another
// library, a file or a server: view_codec.h) is not their business.

#include "components.h"
#include "events.h"
#include "types.h"

#include <cstdint>
#include <vector>

namespace cb::present
{

enum class VisualKind : uint8_t
{
	Static,
	Prop,
	Player,
	Ragdoll,
	Item, // held by a player, drawn in its socket
};

struct FrameEntity
{
	uint32_t netId = 0;
	VisualKind kind = VisualKind::Prop;
	ShapeKind shape = ShapeKind::Box;
	PlayerSlot slot = 0;
	bool hasAnim = false;
	// Map template this came from, or kNoTemplate. Presentation uses it to pick the prefab.
	uint32_t templateIndex = kNoTemplate;
	// Steps this character has taken; presentation plays one whenever it changes.
	uint32_t stepCount = 0;
	b3Vec3 halfExtents = {};
	float scale = 1.0f; // a loose body's size, times as made (Shape::scale): what draws it multiplies
	Transform transform; // a ragdoll's is its pose frame (see RagdollFrame)
	b3Vec3 velocity = {};
	AnimState anim;
	// A dead character is not drawn (its ragdoll, if it left one, is its own entity).
	bool dead = false;
	// Values the server's mods published about this entity (names in the mod schema).
	bool hasBoard = false;
	Blackboard board;
	// Index into PresentationFrame::ragdolls, for ragdolls.
	uint32_t ragdoll = UINT32_MAX;
	// Items: who holds it, in which socket, and what it is (schema indices).
	uint32_t holder = 0;
	uint16_t itemKind = 0;
	uint8_t socket = 0;
	bool stowed = false; // carried but put away: drawn in its socket if the character has it
	bool inUse = false;	 // an item its holder uses this tick ("using.<kind>")
	// Slots (sim/types.h). An item: the slot of its holder's it is in, and how many it is (a stack).
	// A player: the slot it has selected, and how many it has. A container (a chest): how many it
	// has. kNoSlot: none.
	uint8_t slotIndex = kNoSlot;
	uint8_t slotCount = 0;
	// Players: the container open to it (a chest's NetId; 0: none).
	uint32_t container = 0;
	// Players: a link that is out (sim/motions.h). Where its end is now, in the world (flying
	// toward where it will hold, or holding), whether it holds, and the motion that threw it.
	bool linked = false;
	bool linkHolds = false;
	bool linkMissed = false; // the line found nothing: it flies out its range and is gone
	uint16_t linkMotion = 0;
	b3Vec3 linkEnd = {};
	// Players: the motions that are on ("motion.<name>"): up to kMotionsOnShown at once, by index (M295).
	MotionsOn motionsOn;
	// Players: what it carries, by item kind, and which are in use (a bit each): all of it, also
	// what another has put away out of sight, which is not sent (M260: Simulation::KindsOf).
	uint16_t kinds[16] = {};
	uint16_t kindsInUse = 0;
	uint8_t kindCount = 0;
	// Players and ragdolls: which character's body it is (ModSchema::characters): its skeleton, its
	// state machine, its scene. A ragdoll's: its player's.
	uint8_t character = 0;
};

struct FrameRagdoll
{
	uint32_t netId = 0;
	uint32_t owner = 0; // the player it came from
	PlayerSlot slot = 0;
	float yaw = 0.0f;
	Transform parts[kRagdollParts];
};

struct PresentationFrame
{
	uint32_t tick = 0;
	uint64_t resetGeneration = 0; // changes when the world was replaced (snap instead of smooth)
	bool rolledBack = false;	  // a rollback happened since the previous frame
	uint32_t localNetId = 0;	  // 0: no local player (e.g. replay free camera)
	float tickSeconds = 1.0f / 60.0f;
	std::vector<FrameEntity> entities; // sorted by netId
	// Impacts the simulation has recorded, and how many in total, so presentation can tell what it
	// missed between two frames. Copied straight out of the simulation's ring.
	uint32_t impactCount = 0;
	std::vector<ImpactRecord> impacts;
	// Same for mod events.
	uint32_t modEventCount = 0;
	std::vector<ModEventRecord> modEvents;
	// A hybrid client's: the server's events at characters it heard (M257), and its own character's
	// as it predicted them (M297.1), a ring of its own (HybridSession::ShownEvents), and how many in all.
	uint32_t heardCount = 0;
	std::vector<ModEventRecord> heard;
	std::vector<FrameRagdoll> ragdolls;
	// The global board.
	BoardValues board;
	// Inputs of the last simulated tick (predicted for other players), when the caller has them:
	// presentation aims arms from them.
	bool hasInputs = false;
	PerPlayer<PlayerInput> inputs; // (on the heap: M252)
};

} // namespace cb::present
