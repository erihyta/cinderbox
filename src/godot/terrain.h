#pragma once

// A map's terrain, made with Terrain3D (MIT, put into the game and the SDK by cmake/Dependencies.cmake).
// Its node, its material and its textures are baked and built like any other's (scene_bake.h). Here is what
// the plugin keeps outside its node's properties, or wants done in an order of its own:
//
//   its regions    files in the node's data_directory, which the plugin reads with Godot's loader. The bake
//                  reads them in the modder's project and keeps them as resources of the node ("cinderbox/
//                  regions"); the game gives them to the plugin once the node is in the tree, no folder named
//   what is solid  the map's bake takes the same heights for the simulation's height fields; the plugin's own
//                  collision is off. What is drawn is kept on the simulation's grid, so it is what is walked on
//
// Nothing here includes the plugin: its classes are asked for by their names, and where it is missing a
// terrain is a kind the game does not show.

#include "cinderbox_map_nodes.h"
#include "scene_format.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <vector>

namespace cb::gd::terrain
{

inline constexpr char kRegions[] = "cinderbox/regions"; // the node's property in a package

bool Is( const godot::Object* node );

// --- The bake, in the modder's project ---------------------------------------------------------------

// The regions in a terrain's data directory, by their places. `why`: none could be read (no directory, a file
// that is no region, two sizes of them).
std::vector<godot::Ref<godot::Resource>> RegionsOf( godot::Node* terrain, godot::String& why );

// How a package keeps a picture of a region: its heights on the simulation's grid, what is painted to the bit,
// any other as it is. `drop`: not at all (a colour nobody painted, one there is a compressed picture of).
cb::package::TextureFormat FormatOf( godot::Object* region, const godot::String& property, const godot::Ref<godot::Image>& picture, bool& drop );

// A terrain's ground as the map's height fields, each where it is: as few as its size allows, cut and turned as
// the plugin draws it (which way a cell's two triangles meet). `why`: none, and why not.
std::vector<BakedShape> ShapesOf( godot::Node* terrain, godot::String& why );

// Where the regions of a terrain and of the one built from its package differ.
void Compare( godot::Node* terrain, godot::Node* built, const godot::String& path, godot::PackedStringArray& out );

// --- The game ---------------------------------------------------------------------------------------

// A terrain's textures, or its plants, each with the number of its place unless their own are those (the plugin
// looks them up by it).
void Number( godot::Array& assets );

// A terrain built from a package and the regions it names: checked, and given to the plugin when the node is
// ready. Returns what of them is not shown, and why ("": nothing).
godot::String Hold( godot::Node* terrain, const godot::Array& regions );

} // namespace cb::gd::terrain
