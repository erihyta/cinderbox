#pragma once

// What the cue nodes take from the items' cooked data (step 6b, M302): a reaction's sound and its
// created effect, a CbRules node's sheet. Defined with the cooked looks (src/godot/look_cook.cpp),
// which the extension links with this library.

#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/string.hpp>

namespace cb::gd::cooked_looks
{

// A sound of the items (a WAV the reader checked, read by Godot), by its path; null: none.
godot::Ref<godot::AudioStream> Sound( const godot::String& path );
// A sheet's text from the items, by its path. False: none.
bool SheetText( const godot::String& path, godot::String& text );
// The nodes of a scene's complete cooked look (null: none: its scene is loaded as before).
godot::Node* Build( const godot::String& scene );
// An item's scene (a copy: the editor's, unsaved edits and all) cooked in memory and drawn as the game
// draws it (M303.4: the previews): one node and its rules' nodes. Null, and why, when its look does not
// cook whole.
godot::Node* DrawnFromScene( godot::Node* root, godot::String& why );

} // namespace cb::gd::cooked_looks

namespace cb::gd
{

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

} // namespace cb::gd
