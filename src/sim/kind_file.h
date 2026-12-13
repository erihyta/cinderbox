#pragma once

// A mod's kind: an entity kind a mod's look makes, not a map. A scene of the mod's client project
// whose root is a CbEntity is baked to kinds/<kind>.cfg: its body (its shapes, what it is made of) as
// the map's kinds have it. The server adds it to the map's kinds when the mod runs, so it reaches every
// player with the map; the game draws it as its scene (the file's scene line), cooked in the mod's
// package. A kind's name is its mod's, and its visual is its name: MOD.NAME (props.crate).

#include "level.h"

#include <string>
#include <vector>

namespace cb
{

struct LevelKind
{
	EntityTemplate kind; // its name, its visual, its components; its shapes are below (kind.shapes unset)
	std::vector<LevelBox> shapes; // in its own frame; a hull's `hull` indexes `hulls`
	std::vector<std::vector<b3Vec3>> hulls;
	// Its scene has a sheet with abilities (`entity KIND`, M325): its motions (motions/<kind>.cfg,
	// their parts) are a set the server compiles, named by the kind.
	bool motions = false;
};

// The file (text): what the godot side bakes from the scene, `scene` its path (what the game draws it as).
std::string KindText( const LevelKind& kind, const std::string& scene );
// False, and why, for a file that is not one (or one that says more than a map's kind may: its
// shapes a map's set's, its hulls ones Box3D makes).
bool ReadKind( const std::string& text, LevelKind& out, std::string& error );
// It added to the map's kinds (its shapes and hulls with it): its index; kNoTemplate when the map
// has one of that name already (the map's stays).
uint32_t AddKind( LevelLayout& map, const LevelKind& kind );

} // namespace cb
