#pragma once

// An item's look, cooked (step 6b, M300; docs/step6b-plan.md §6, §7).
//
// Cooking, on the modder's machine (Publish, CbPackageFile.cook): an item's scene becomes chunks of the
// package: its meshes (any Mesh: a BoxMesh's arrays as a model's), its materials (Godot's
// StandardMaterial3D, the fields of package_format.h's list: E4) and its look, the scene's parts (a
// node, a mesh, a bone attachment: E7) with their names, places, shadows and layers. What a look
// cannot hold yet (particles, an animation, reactions, a light: M302, M303) is left out, said by
// path; a look with nothing left out is complete, and the game draws it from the cooked data alone.
// The cooker then builds the look as the game will and compares it with the scene: every mesh's
// arrays, every material's fields, every part's place. A difference fails the cook.
//
// Drawing, in the game: ItemLook::FromCooked makes the meshes and materials with our code (an
// ArrayMesh from the arrays, a StandardMaterial3D from the fields), once an item; nothing of the
// item's scene is loaded. The looks of the items the game opened are kept by their scenes' paths
// (cooked_looks), which is how an item kind names its scene.

#include "package_format.h"
#include "cue_cooked.h"
#include "look.h"

#include <godot_cpp/classes/animation_library.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>
#include <godot_cpp/classes/particle_process_material.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <map>
#include <memory>
#include <godot_cpp/classes/audio_stream_wav.hpp>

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

class LookCooker
{
public:
	explicit LookCooker( cb::package::Package& item )
		: m_item( item )
	{
	}
	// Adds the look of the scene at `root` as a look chunk named `name` (its res:// path), and the
	// chunks of its meshes and materials (each resource once an item). `leftOut` gets what of it is
	// not cooked ("Model/Sparks is a GPUParticles3D"); the look is complete when nothing is.
	void Cook( godot::Node* root, const std::string& name, godot::PackedStringArray& leftOut );
	// A character's scene (M301): its skeleton (CinderboxSkeleton's bones and settings), its meshes
	// (skinned to it, or on its bones), its sockets. `scene` is the look its nodes make (what is not
	// cooked yet is left out by it: its effects and its animations' tracks into them, M302).
	void CookCharacter( godot::Node* root, const std::string& name, const CharacterLook& scene, godot::PackedStringArray& leftOut );

private:
	void CookEmitter( godot::GPUParticles3D* particles, cb::package::Part& part, const std::string& base, const godot::String& path,
					  godot::PackedStringArray& left );
	uint16_t MeshChunk( const godot::Ref<godot::Mesh>& mesh, const std::string& base, const godot::String& where, godot::PackedStringArray& leftOut,
						bool skin = false );
	uint16_t MaterialChunk( const godot::Ref<godot::Material>& material, const std::string& base, const godot::String& where,
							godot::PackedStringArray& leftOut );

	cb::package::Package& m_item;
	std::map<int64_t, uint16_t> m_meshes; // by the resource's instance id
	std::map<int64_t, uint16_t> m_materials;
	int m_count = 0;
};

// The Godot resources an item's cooked meshes and materials are drawn with, made once an item.
struct CookedResources
{
	std::map<uint16_t, godot::Ref<godot::ArrayMesh>> meshes;
	std::map<uint16_t, godot::Ref<godot::StandardMaterial3D>> materials;
	// (M302) by (look chunk, part), and a draw pass's mesh by (mesh, material).
	std::map<uint32_t, godot::Ref<godot::ParticleProcessMaterial>> processes;
	std::map<uint32_t, godot::Ref<godot::AnimationLibrary>> libraries;
	std::map<uint32_t, godot::Ref<godot::ArrayMesh>> drawMeshes;
};
// The nodes a cooked look makes (M302: until reactions run on parts, M303, an item that does more
// than look is a tree of nodes our code builds from its look, as its scene was: a mesh, an emitter
// with its process material and draw pass, a light, its rules, an animation player).
godot::Node* BuildScene( const cb::package::Package& item, size_t lookChunk, CookedResources& resources );
// One part's node (its own properties: not its name, place or children): what BuildScene puts in its
// tree, and what a drawn look holds its emitters and lights with, out of any tree (M303).
godot::Node* BuildPart( const cb::package::Package& item, size_t lookChunk, size_t part, CookedResources& resources );
// What differs between a scene and the nodes built from its cooked look, part by part.
godot::PackedStringArray CompareScene( godot::Node* scene, godot::Node* built, const cb::package::Look& look );
godot::Ref<godot::ArrayMesh> BuildMesh( const cb::package::Mesh& mesh );
// A character's animation set from an item's chunks (characters/<name>/), as the server reads it.
std::unique_ptr<anim::AnimSet> AnimSetOfItem( const cb::package::Package& item, const std::string& name, std::string& error );
godot::Ref<godot::StandardMaterial3D> BuildMaterial( const cb::package::Material& material );

// A character's scene cooked in memory and drawn from that, against what its nodes make (M301): how
// the game's base characters are drawn, and what the checks ask. {"left_out": what is not cooked yet,
// "complete": nothing is, "differences": what the cooked look draws otherwise (empty: nothing)}.
godot::Dictionary CookedCharacterAgainstScene( godot::Node* root, const anim::AnimSet& set );

// What differs between a scene and the look made from its cooked chunks: each mesh's arrays, each
// material's fields, each part's place; what the scene draws and the look does not, when the look
// is complete. Empty: nothing.
godot::PackedStringArray CompareLook( godot::Node* root, const ItemLook& look, bool complete );

// The cooked looks of the packages the game opened (CbPackageFile.add_looks), by their scenes'
// paths: a later item's takes an earlier one's place, as its pack's files do.
// A cooked sound's samples as Godot plays them (M305): the reader found them in the WAV; Godot gets the
// samples (16 or 8 bits; 24 bits and float made 16), never the file.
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
// The look of a scene (null: no cooked one), made the first time it is asked for.
std::shared_ptr<const ItemLook> Find( const godot::String& scene );
// A scene's cooked look chunk, its item and the item's resources (a character's look is made for
// its animation set: CharacterLook::FromCooked). False: none.
bool FindChunk( const godot::String& scene, std::shared_ptr<const cb::package::Package>& item, size_t& chunk,
				std::shared_ptr<CookedResources>& resources );
// (Sound, SheetText, Build: cue_cooked.h, for the cue nodes.)
// A simulation file or an ozz archive of the items, by its res:// path (M305: what the game read from
// a mounted pack: a character's, an animation pack's). False: none.
bool File( const godot::String& path, std::string& bytes );
// The items' files whose paths start with `prefix` (res://items/: their kinds).
godot::PackedStringArray FileNames( const godot::String& prefix );
// Whether a scene is cooked (a look or a HUD), and the cooked scenes whose paths start with `prefix`.
bool Has( const godot::String& scene );
godot::PackedStringArray Scenes( const godot::String& prefix );
// (Before Godot goes: the looks hold its resources.)
void Clear();
// The looks of the effects no item has, cooked in memory (drawn_effects.cpp): let go of with the rest.
void ClearEffectLooks();
} // namespace cooked_looks

} // namespace cb::gd
