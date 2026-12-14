#pragma once

// The kinds of nodes and resources the game builds from a package, and where (docs/step6e-plan.md §2).
// Every other kind in a package is skipped: a node leaves an empty one in its place, a resource is
// none. The editor's orange icons come from the same list (src/godot/supported_nodes.h).
//
// Adding one is a line. Before it, look: does it act by itself (a web request, a window, the
// microphone, a process)? Does a property of it name a file Godot would load (RichTextLabel's [img])?
// Does it hold raw arrays, and what does Godot do with wrong ones? How much can Godot be made to make
// of it? On an item or a character, does the drawing know it (look.h: what Godot's renderer draws by
// an instance of its own)? check_damaged_packages.gd then builds it with values nobody sane would give
// it.

#include "scene_format.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cb::package
{

// Where a kind may be: the SceneUses, as bits.
enum : uint8_t
{
	kInHud = 1 << 0,
	kInLook = 1 << 1,
	kInCharacter = 1 << 2,
	kInMap = 1 << 3,
	// An item's, an effect's, a character's: what the drawing knows.
	kDrawn = kInLook | kInCharacter,
	// And a map's, whose nodes are in the game's tree.
	kInWorld = kDrawn | kInMap,
};
uint8_t UseBit( SceneUse use );

// What the game does with a kind.
enum class Treat : uint8_t
{
	Build, // builds it, with its properties
	Place, // a place in the look: what is under it stands there (an item's root, its body). What else it
		   // says is the simulation's, baked into its own files
	Leave, // the simulation's alone (a body's shapes, its joints): not in the scene, nor what is under it
};

struct ApprovedKind
{
	const char* name;
	uint8_t where;
	// Properties whose raw arrays, lists or tables were looked at ("offsets colors"): others' are not
	// built. (A name alone is also the last part of one: "keys" is tracks/0/keys.)
	const char* arrays = "";
	// Our own limits, where Godot gives a number none or one too high ("layer 49"); a raw array's, how many
	// numbers it may have. A name as above.
	const char* most = "";
	// What Godot makes of it, counted: "pixels width height" (their product), "vertices ...", "particles
	// ...". A scene's together are at most kMostPixels, kMostVertices and kMostParticles.
	const char* makes = "";
	// Properties it has only once they are set, by which it grows: "bones/#/name" (# the next number, ? any),
	// and "libraries/*".
	const char* grows = "";
	Treat treat = Treat::Build;
	// Properties that are not its look: in no package, and nothing said (a mesh library's collisions).
	const char* drops = "";
};
inline constexpr int64_t kMostPixels = 4 * 2048 * 2048;
inline constexpr int64_t kMostVertices = 2'000'000;
inline constexpr int64_t kMostParticles = 1'000'000;
inline constexpr int64_t kMostEntries = 1024; // of what grows by numbers, and the highest of them

// (One treated otherwise in one place than in another is there twice.)
const std::vector<ApprovedKind>& ApprovedKinds();
// The kind as it is approved for `use`; null: it is not.
const ApprovedKind* ApprovedFor( const std::string& name, SceneUse use );
// Whether `property` is one of `words` (a kind's arrays), by its name or its last part.
bool Lists( const char* words, const std::string& property );
// Its limit of ours (0: none), the kind's or every kind's (a letter's size: the larger, the more the game
// draws of each).
double MostOf( const ApprovedKind& kind, const std::string& property );
// Whether `property` of a kind is none of its look (ApprovedKind::drops), wherever it is approved.
bool Dropped( const std::string& kind, const std::string& property );
// Whether `property` is one the kind grows by, `entries` the next number.
bool Grows( const ApprovedKind& kind, const std::string& property, int64_t entries );

} // namespace cb::package
