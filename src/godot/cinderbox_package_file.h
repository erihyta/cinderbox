#pragma once

// A package (step 6b, M299, M300; src/package), for the game's scripts and for publishing.
//
// The game opens each package a server names with it (workshop.gd), and each of the player's own
// mods (boot.gd, M305.1): the package reader checks everything before anything of it is used, and what it
// holds is used from it (add_looks: looks, HUDs, sounds, sheets, files); nothing of it goes through a
// Godot loader (M305: a package carries no pack). Cooking makes one (cook: cook_package.gd, run by
// tools/cook_mod.ps1): the project's simulation files and sheets (package_cook.h), its looks (cooked_looks.h),
// HUDs (scene_bake.h) and sounds, each compared with its scene.

#include "package_format.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>

namespace cb::gd
{

class CbPackageFile : public godot::RefCounted
{
	GDCLASS( CbPackageFile, godot::RefCounted )

public:
	// Reads a package: "" when it is one, else why it is refused (then nothing of it is kept).
	godot::String open( const godot::String& path );
	// The mod it was cooked as.
	godot::String get_mod() const;
	int get_chunk_count() const;
	// simcfg, ozz, sheet, mesh, material, look, sound, scene or texture.
	godot::String get_chunk_kind( int index ) const;
	godot::String get_chunk_name( int index ) const;
	godot::PackedByteArray get_chunk_bytes( int index ) const;
	// Its SHA-256 (hex), as the manifest names it.
	godot::String get_chunk_sha256( int index ) const;
	// A chunk by its kind and name; -1 when the package has none.
	int find_chunk( const godot::String& kind, const godot::String& name ) const;
	// What it holds, in words (cb_package dump's).
	godot::String describe() const;

	// Keeps what it holds for the game to use (cooked_looks.h's cooked_looks): its files under
	// res://mods/<its mod>/, what is in its restyles/ in the place of what the game had there.
	void add_looks() const;
	// What a package's file, where the game has it, means by a res:// path (an item's cfg: its HUD).
	static godot::String path_from( const godot::String& from, const godot::String& path );
	// The running project's scenes whose root is of a class ("": all): what the bakes go over.
	static godot::PackedStringArray project_scenes( const godot::String& type = godot::String() );
	// The nodes a mod may use (supported_nodes.h).
	static godot::PackedStringArray supported_nodes();

	// Cooks the project at `project` (a client project's folder: a path, or "res://" for the running
	// project, whose item kinds' looks are cooked too: their scenes are loaded) as `mod`'s package, with
	// the Godot pack at `pack` inside ("": none), and writes it to `out` after reading it back with the
	// reader and comparing each look with its scene. {"error": why not ("" when written), "left_out":
	// what of the scenes is not cooked (their looks are not complete), "not_shown": what the package
	// holds and this game does not show (a HUD's), "looks": how many}.
	static godot::Dictionary cook( const godot::String& project, const godot::String& mod, const godot::String& out );
	// The nodes of a scene the packages cooked whole (M302: the world's reactions, presentation.gd);
	// null: none, the scene is loaded as before.
	static godot::Node* build_scene( const godot::String& path );
	// For the checks (M303): `root` (a scene's instance, in the tree) cooked in memory, then drawn
	// (a DrawnItem: its effects too) and built as nodes beside it, each given the same steps
	// ([{ "play": [player, animation] } | { "advance": seconds } | { "set": [path, property, value] }
	// | { "call": [path, method] }]); after each step, what the drawn look's parts are against the
	// built nodes'. Empty: the same throughout.
	static godot::PackedStringArray check_drawn_look( godot::Node* root, const godot::Array& steps );
	// For the checks (M303.1): `root` cooked in memory and made into what the game makes of an item
	// whose look is complete: one node drawing it, its rules' nodes under it. And what a part of it
	// is now (DrawnItem::Probe's).
	static godot::Node* drawn_item( godot::Node* root );
	// The same out of the tree, as another player's item is (M303.2): a stand-in drawn in `in`'s
	// world, with no rules' nodes (its kind's host has them); moved on by `advance`. Held by `in`, or
	// by its socket of that name (a person's, M305.3).
	static godot::Node* stand_in( godot::Node* root, godot::Node* in, const godot::String& socket = godot::String() );
	// For the checks (M305.3): a person, as another player's entity is (cinderbox_person.h): out of the
	// tree, going under `home` while something rides along with it; its sockets given with
	// add_socket(name, placed), moved with place_socket, let go of with release().
	static godot::Node* person( godot::Node* home );
	// What a drawn item draws (for checks): { meshes, parts, rules }; empty when it is none.
	static godot::Dictionary describe_drawn( godot::Node* drawn );
	// A scene baked in memory as publish bakes it (scene_bake.h) for a "hud", a "look" or a "character", read
	// back and built as the game builds it: { built: its nodes (the caller's to free), nodes, resources,
	// pictures, meshes: how many, differences: where the built one is not the scene, not_shown: what the
	// game leaves out, and why, error: why it is no scene a package can hold }.
	static godot::Dictionary baked_scene( godot::Node* root, const godot::String& use );
	// What a picture is once it is in a package (for checks): { format, width, height, mipmaps, bytes },
	// and the picture the game makes of it. Empty when a package takes none of it, with why.
	static godot::Dictionary baked_picture( const godot::Ref<godot::Texture2D>& picture );
	// For check_damaged_packages.gd: `root` baked for a use, then damaged as somebody writing packages by hand
	// could (DamageScene, with the numbers `seed` draws), read, and built: its nodes, the caller's to
	// put in the tree and free. Null when the reader refused it. (`root` null: what was baked is let go.)
	static godot::Node* damaged_scene( godot::Node* root, const godot::String& use, int64_t seed );
	// A drawn item (one node) of nodes as they are: a package's, built.
	static godot::Node* drawn_nodes( godot::Node* root );
	// A character of nodes as they are, drawn for a moment in `in`'s world in its set's rest pose (for
	// checks): whether there is one.
	static bool draws_character( godot::Node* root, godot::Node* in );
	// The kinds of nodes and resources the game builds (approved_kinds.h) in a "hud", a "look" or a
	// "character".
	static godot::PackedStringArray approved_kinds( const godot::String& use );
	// What the opened packages hold (M305: what the game listed in the mounted packs): the cooked scenes
	// (looks and HUDs) whose paths in the game start with `prefix`; the simulation files likewise
	// (res://items/: the item kinds' cfgs) and one's text.
	static godot::PackedStringArray cooked_scenes( const godot::String& prefix );
	static godot::PackedStringArray cooked_files( const godot::String& prefix );
	static godot::String cooked_text( const godot::String& path );
	// A cooked sound, as the game plays it (null: none of that path).
	static godot::Ref<godot::AudioStream> cooked_sound( const godot::String& path );
	// A WAV file's bytes as the game plays them (M305, for checks): read by the package reader, its samples
	// handed to Godot as an AudioStreamWAV (no WAV file reaches Godot's parser). Null when refused.
	static godot::Ref<godot::AudioStreamWAV> sound_of_wav( const godot::PackedByteArray& wav );
	static bool play_part( godot::Node* drawn, const godot::String& player, const godot::String& animation );
	static void advance( godot::Node* drawn, double seconds );
	static godot::Dictionary probe_part( godot::Node* drawn, const godot::String& path );

protected:
	static void _bind_methods();

private:
	const cb::package::Chunk* Chunk( int index ) const;

	cb::package::Package m_item;
};

} // namespace cb::gd
