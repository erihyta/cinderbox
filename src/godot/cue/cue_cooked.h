#pragma once

// What the cue nodes take from the items' cooked data (step 6b, M302): a reaction's sound and its
// created effect, a CbRules node's sheet. Defined with the cooked looks (src/godot/cooked_looks.cpp),
// which the extension links with this library.

#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <cstdint>
#include <memory>

namespace cb::gd::cooked_looks
{

// A sound of the items (a WAV the reader checked, read by Godot), by its path; null: none.
godot::Ref<godot::AudioStream> Sound( const godot::String& path );
// A sheet's text from the items, by its path. False: none.
bool SheetText( const godot::String& path, godot::String& text );
// The items' sheets' paths: what a version 2 sheet finds what it extends and its mod's common file
// among.
godot::PackedStringArray SheetPaths();
// What the file the game has at `from` (a package's: res://mods/<mod>/...) means by a res:// path
// (cooked_looks.h, PathIn); one of the game's own means the game's.
godot::String PathFrom( const godot::String& from, const godot::String& path );
// A package's scene, built (null: no package has one).
godot::Node* Build( const godot::String& scene );
// An item's scene (a copy: the editor's, unsaved edits and all) baked in memory and drawn as the game draws
// it: one node and its rules' nodes. `why` gets what of it the game does not show. Null when it is no scene a
// package can hold.
godot::Node* DrawnFromScene( godot::Node* root, godot::String& why );

} // namespace cb::gd::cooked_looks

namespace cb::gd
{

// Makes `value` what a package may set a property of an object to (its type, its limits); false: nothing
// may be set there (scene_bake.h).
bool Within( godot::Object* object, const godot::String& property, godot::Variant& value );

// A node that draws a look and is no tree of nodes (CbDrawnItem, M303.1) answers for its parts by
// path from it ("Model/Sparks"): what a reaction sets, calls, plays and places things at.
class PartHost
{
public:
	virtual ~PartHost() = default;
	virtual bool HasPart( const godot::String& path ) const = 0;
	virtual bool SetPart( const godot::String& path, const godot::String& property, const godot::Variant& value ) = 0;
	virtual godot::Variant GetPart( const godot::String& path, const godot::String& property ) const = 0;
	virtual bool CallPart( const godot::String& path, const godot::String& method, const godot::Array& args ) = 0;
	virtual bool PlayPart( const godot::String& player, const godot::String& animation ) = 0;
	virtual void StopPart( const godot::String& player ) = 0;
	// Where a part is: in the world, and in the host's own frame.
	virtual bool PartTransform( const godot::String& path, godot::Transform3D& global, godot::Transform3D& inHost ) const = 0;
	// Out of the tree (a stand-in, M303.2; a person, M305.3): the node in the tree what rides along
	// with it goes under, and where it is in that node's frame; null when it is a node of its own.
	virtual godot::Node* HeldBy( godot::Transform3D& frame )
	{
		(void)frame;
		return nullptr;
	}
	// The node in the tree what rides along with a part goes under, made for it if it takes one (a
	// person's socket, M305.3), and where the part is in that node's frame; null when the part has
	// none of its own (HeldBy, and the part's place, then).
	virtual godot::Node* AnchorOf( const godot::String& part, godot::Transform3D& frame )
	{
		(void)part;
		(void)frame;
		return nullptr;
	}
};
// The node's parts, when it is such a node (CbDrawnItem, CbPerson; null otherwise).
PartHost* PartHostOf( godot::Node* node );

// The effects a director's reactions make (`create`). A scene whose look is drawn whole (an item's
// cooked look, or a scene of the game's own cooked in memory the first time) is drawn through the
// RenderingServer, with no node: in the world where it happened, or following what it rides along
// with (a node of the tree, or a part of a drawn look, a person or a stand-in, where the part is
// drawn, without putting it in the tree). Any other scene is built as nodes, as before (a HUD's
// prompt). Defined with the drawn looks (drawn_effects.cpp).
class Effects
{
public:
	virtual ~Effects() = default;
	// Whether the scene is drawn so (its look made the first time it is asked for).
	virtual bool Drawn( const godot::String& scene ) = 0;
	// Draws the scene: at `where` in the world (`anchor` null), or following `anchor` (its `part`,
	// when it is a part host; "" its root) at `where` in its frame. It goes when its `lifetime` is
	// over (0: when it is taken away), or when what it follows does. 0: it is not drawn.
	virtual uint64_t Make( const godot::String& scene, const godot::Transform3D& where, godot::Node* anchor, const godot::String& part,
						   double lifetime ) = 0;
	virtual void Remove( uint64_t effect ) = 0;
	// What it follows (none: it stays where it was made, or it is gone).
	virtual godot::ObjectID AnchorOf( uint64_t effect ) const = 0;
	// Each frame: animations moved on, those that follow placed, those whose time is up gone.
	virtual void Advance( double seconds ) = 0;
	virtual int64_t Count() const = 0;
	// Every one taken away.
	virtual void Clear() = 0;
	// For checks: [{ scene, transform, visible, anchor, part }] of each, in the order they were made.
	virtual godot::Array Describe() const = 0;
};
// The effects of a world (drawn in its scenario).
std::unique_ptr<Effects> NewEffects( godot::Node3D* world );

} // namespace cb::gd
