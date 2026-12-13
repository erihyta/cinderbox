#pragma once

// A mod's project as the extension finds it (the layout: src/project/project_layout.h): its scenes, by
// what their root is, so a modder keeps them in folders of their own under res://scenes; and where what
// is baked of them goes, a folder the editor hides.

#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>

namespace cb::gd
{

// res://.cinderbox/<path>: a baked file or folder ("items/gun.pistol.cfg").
godot::String BakedFile( const godot::String& path );
// Writes it when its bytes change, its folder made: true when it was written. (A bake that changes
// nothing touches nothing: it runs on every save and every publish.)
bool WriteBaked( const godot::String& path, const godot::PackedByteArray& bytes );

// Whether a scene is one of the mod's: under res://scenes or res://restyles.
bool IsModScene( const godot::String& path );
// The mod's scenes, in the order of their paths; with `type`, those whose root is of that class
// ("CbItem"). A scene is not loaded to learn it: its file is read (an inherited one's base too).
godot::PackedStringArray ProjectScenes( const godot::String& type = godot::String() );
godot::String SceneRootType( const godot::String& path );

} // namespace cb::gd
