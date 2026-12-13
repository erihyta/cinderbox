#pragma once

// The nodes a mod may use, in one list: what the game draws of a look (cooked_looks.cpp), of a HUD
// (package_format.cpp's controls), of a character's scene and an animation pack's, and the Cb* nodes.
// In the editor they have orange icons, so one whose icon is still Godot's own colour is seen to be left
// out of the mod before publishing says it. (check_supported_nodes.gd holds the list to what cooks.)

#include <godot_cpp/variant/packed_string_array.hpp>

namespace cb::gd
{

godot::PackedStringArray SupportedNodes();
// Godot's editor theme's icons of them, painted orange: again whenever the editor makes its theme anew.
void PaintSupportedIcons();

} // namespace cb::gd
