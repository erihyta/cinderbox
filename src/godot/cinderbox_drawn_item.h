#pragma once

// An item drawn from its look (step 6b, M300): one node where the item's scene had several (a
// grenade's seven), wherever the item is a node: lying in the world, in the viewer's own hands and
// holsters. The node is what names the item (the director's entity: a reaction finds it by its id,
// a pickup's prompt sits on it) and where it is; its meshes are instances of the RenderingServer's
// (look.h's DrawnItem), placed where the node is, shown when it is. Another player's item that only
// looks has no node at all (M260): its DrawnItem follows the hand. An item whose look is not
// complete (particles, an animation, reactions: M302, M303) keeps its scene.

#include "cue_cooked.h"
#include "look.h"

#include <godot_cpp/classes/node3d.hpp>

#include <memory>

namespace cb::gd
{

class CbDrawnItem : public godot::Node3D, public PartHost
{
	GDCLASS( CbDrawnItem, godot::Node3D )

public:
	// What reactions do to its parts (M303.1: cue_cooked.h's PartHost).
	bool HasPart( const godot::String& path ) const override;
	bool SetPart( const godot::String& path, const godot::String& property, const godot::Variant& value ) override;
	godot::Variant GetPart( const godot::String& path, const godot::String& property ) const override;
	bool CallPart( const godot::String& path, const godot::String& method, const godot::Array& args ) override;
	bool PlayPart( const godot::String& player, const godot::String& animation ) override;
	void StopPart( const godot::String& player ) override;
	bool PartTransform( const godot::String& path, godot::Transform3D& global, godot::Transform3D& inHost ) const override;

	CbDrawnItem();
	void Setup( std::shared_ptr<const ItemLook> look );
	// A stand-in (M303.2): drawn now in `scenario`, out of any tree; whoever made it places it and
	// moves its animations on (Drawing()), and says where it is held (SetHeldBy: the node it is
	// under in the world, or a part of one (a person's socket, M305.3: its node made when it is
	// needed), and its scene in that frame): what a reaction makes "attached" goes there.
	void SetupDetached( std::shared_ptr<const ItemLook> look, const godot::RID& scenario );
	void SetHeldBy( godot::Node* by, const godot::String& part, const godot::Transform3D& frame )
	{
		m_heldBy = by != nullptr ? godot::ObjectID( by->get_instance_id() ) : godot::ObjectID();
		m_heldPart = part;
		m_heldFrame = frame;
	}
	godot::Node* HeldBy( godot::Transform3D& frame ) override;
	DrawnItem* Drawing()
	{
		return m_drawn.get();
	}
	const std::shared_ptr<const ItemLook>& Look() const
	{
		return m_look;
	}
	// In the viewer's own first-person view; only its shadow (put away on the viewer's body); as its
	// parts say.
	void SetMode( DrawnItem::Mode mode );
	// Its drawing (null out of a world).
	const DrawnItem* Drawing() const
	{
		return m_drawn.get();
	}

protected:
	void _notification( int what );
	static void _bind_methods()
	{
	}

private:
	void Make();

	std::shared_ptr<const ItemLook> m_look;
	std::unique_ptr<DrawnItem> m_drawn;
	DrawnItem::Mode m_mode = DrawnItem::Mode::kWorld;
	godot::ObjectID m_heldBy;
	godot::String m_heldPart;
	godot::Transform3D m_heldFrame;
};

// One node for an item whose look is complete (M303.1): its look drawn, a CbRules node for each of
// its rules parts (none for a look that only looks: it has no reactions), and where its scene goes in
// the frame it is carried in ("cb_carried": SceneInCarriedFrame). What the game, the editor's
// previews and the checks make (M303.4: the same code).
CbDrawnItem* MakeDrawnItem( std::shared_ptr<const ItemLook> look );
// The look's rules parts as CbRules nodes under `under`, each where its part is (a kind's host has
// them too, M303.2).
void AddRulesNodes( godot::Node* under, const ItemLook& look );
// A scene cooked in memory as publish cooks it (its sheets with it) and read back by the reader: its
// look, or null and why (a part it does not cook, or a look that is not complete).
std::shared_ptr<ItemLook> LookOfScene( godot::Node* root, const godot::String& path, godot::String& why );

} // namespace cb::gd
