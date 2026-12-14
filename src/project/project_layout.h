#pragma once

// A mod's Godot project (docs/server-mods.md, "A mod's project"):
//
//   rules/               its rules sheets and their tests (.cbsheet, .cbtest)
//   scenes/              what is made in Godot: items and kinds, maps, HUDs, effects, animations, motion sets
//   assets/              what is brought in: sounds, clips, models
//   restyles/            what it draws in place of the game's or another mod's (a player's own mod)
//   addons/cinderbox/    the SDK's: the extension, the placeholder skeleton
//   .cinderbox/          everything baked from the scenes and sheets, and the names the server's mods
//                        declare. Godot hides a folder whose name starts with a dot
//
// In the game a mod's files are under res://mods/<mod>/ (cooked_looks, src/godot/cooked_looks.h), so two
// mods' files never take each other's place; what is in restyles/ is where the game has it.

#include <string>

namespace cb::project
{

inline constexpr char kBakedFolder[] = ".cinderbox";	  // items/, kinds/, maps/, motions/, anim/, characters/
inline constexpr char kNamesFile[] = ".cinderbox/names.cfg"; // what the server's mods declare
inline constexpr char kScenesFolder[] = "scenes";
inline constexpr char kRestylesFolder[] = "restyles";

// A folder with nothing of the mod in it: the SDK's and other addons, Godot's own (a dot), the SDK
// project's starters.
inline bool HoldsNothing( const std::string& folder )
{
	return folder.empty() || folder[0] == '.' || folder == "addons" || folder == "starters";
}

} // namespace cb::project
