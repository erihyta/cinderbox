#pragma once

// The packages the game opened (CbPackageFile.add_looks), by what they hold and where the game has it:
// their scenes (looks, HUDs, characters), sounds, sheets and simulation files. A scene is built by
// our code from its chunk (scene_bake.h); no Godot loader reads any of it.

#include "look.h"
#include "package_format.h"

#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <memory>
#include <string>

namespace cb::anim
{
class AnimSet;
}

namespace cb::gd
{

// Whether a sheet has anything the viewer runs: a reaction, a prediction, a HUD line (a motion is
// the simulation's).
bool RulesDoSomething( const godot::String& text );
// A character's animation set from a package's chunks (characters/<name>/), as the server reads it.
std::unique_ptr<anim::AnimSet> AnimSetOfItem( const cb::package::Package& item, const std::string& name, std::string& error );
// A sound's samples as Godot plays them: the reader found them in the WAV; Godot gets the samples (16 or 8
// bits; 24 bits and float made 16), never the file.
godot::Ref<godot::AudioStreamWAV> StreamOfSound( const cb::package::Package& item, size_t chunk );

namespace cooked_looks
{
// What a package holds, where the game has it (GamePath): a later package's file takes the place of an
// earlier one's at the same path (a player's restyle, after the server's packages).
void Add( std::shared_ptr<const cb::package::Package> item );
// Where the game has a file of a package (its res:// path in its project): res://mods/<mod>/ and its
// path, so two mods' files never take each other's place; what is in restyles/ where its path there
// says (restyles/prefabs/prop_box.tscn: the game's; restyles/mods/gun/...: the gun mod's).
godot::String GamePath( const godot::String& mod, const godot::String& path );
// What a file of a package means by a res:// path (a scene's sheet, a sheet's sound): its own
// project's file when the package has it; a restyle's, else the restyled mod's; else the game's own
// (res://scenes/vfx/land.tscn is its res://vfx/land.tscn).
// The file by its package and its name in it (PathIn), or by where the game has it (PathFrom,
// cue_cooked.h).
godot::String PathIn( const cb::package::Package& item, const godot::String& file, const godot::String& path );
godot::String PathOf( const godot::String& mod, const godot::String& from, const godot::String& path );
// The scene a mod's kind is drawn as, by its name (props.crate): what its kind's file says.
godot::String KindScene( const godot::String& kind );
// The look of an item's, an effect's or an entity's scene (null: no package has one), made the first time it
// is asked for.
std::shared_ptr<const ItemLook> Find( const godot::String& scene );
// The look of a character's scene, for its animation set. Null: no package has one.
std::shared_ptr<CharacterLook> Character( const godot::String& scene, const anim::AnimSet& set );
// A map's scene, built, by the map's name ("night": the mod's own; "arena.night": another of the arena
// mod's). Null: no package has it.
godot::Node* Map( const godot::String& name );
// (Sound, SheetText, Build: cue_cooked.h, for the cue nodes.)
// A simulation file or an ozz archive of the items, by its res:// path (M305: what the game read from
// a mounted pack: a character's, an animation pack's). False: none.
bool File( const godot::String& path, std::string& bytes );
// The items' files whose paths start with `prefix` (res://items/: their kinds).
godot::PackedStringArray FileNames( const godot::String& prefix );
// Whether a package has a scene, and the packages' scenes whose paths start with `prefix`.
bool Has( const godot::String& scene );
godot::PackedStringArray Scenes( const godot::String& prefix );
// (Before Godot goes: the looks hold its resources.)
void Clear();
// The looks of the effects no package has (drawn_effects.cpp): let go of with the rest.
void ClearEffectLooks();
} // namespace cooked_looks

} // namespace cb::gd
