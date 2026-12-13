#pragma once

// The kinds of nodes and resources the game builds from a package, and where (docs/step6e-plan.md §2).
// Every other kind in a package is skipped: a node leaves an empty one in its place, a resource is
// none. The editor's orange icons come from the same list (src/godot/supported_nodes.h).
//
// Adding one is a line. Before it, look: does it act by itself (a web request, a window, the
// microphone, a process)? Does a property of it name a file Godot would load (RichTextLabel's [img])?
// Does it hold raw arrays, and what does Godot do with wrong ones? check_damaged_packages.gd then
// builds it with values nobody sane would give it.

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
};
uint8_t UseBit( SceneUse use );

struct ApprovedKind
{
	const char* name;
	uint8_t where;
	// Properties whose raw arrays, lists or tables were looked at ("offsets colors"): others' are not built.
	const char* arrays = "";
	// Our own limits, where Godot gives a number none or one too high ("layer 49"); a name alone is also
	// the last part of one ("size": stacked_outline_0/size).
	const char* most = "";
	// Whole numbers whose product is how many pixels Godot makes of it ("width height"): a scene's
	// together are at most kMostMadePixels.
	const char* pixels = "";
};
inline constexpr int64_t kMostMadePixels = 4 * 2048 * 2048;
const std::vector<ApprovedKind>& ApprovedKinds();
// Null: not approved anywhere.
const ApprovedKind* ApprovedKindNamed( const std::string& name );
bool Approved( const std::string& name, SceneUse use );
// Whether `property` is one of `words` (a kind's arrays), and its limit of ours (0: none), the kind's or
// every kind's (a letter's size: the larger, the more the game draws of each).
bool Lists( const char* words, const std::string& property );
double MostOf( const ApprovedKind& kind, const std::string& property );

} // namespace cb::package
