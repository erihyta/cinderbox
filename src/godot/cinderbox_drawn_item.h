#pragma once

// An item drawn from its look (step 6b, M300): one node where the item's scene had several (a
// grenade's seven), wherever the item is a node: lying in the world, in the viewer's own hands and
// holsters. The node is what names the item (the director's entity: a reaction finds it by its id,
// a pickup's prompt sits on it) and where it is; its meshes are instances of the RenderingServer's
// (look.h's DrawnItem), placed where the node is, shown when it is. Another player's item that only
// looks has no node at all (M260): its DrawnItem follows the hand. An item whose look is not
// complete (particles, an animation, reactions: M302, M303) keeps its scene.

#include "look.h"

#include <godot_cpp/classes/node3d.hpp>

#include <memory>

namespace cb::gd
{

class CbDrawnItem : public godot::Node3D
{
	GDCLASS( CbDrawnItem, godot::Node3D )

public:
	CbDrawnItem();
	void Setup( std::shared_ptr<const ItemLook> look );
	const std::shared_ptr<const ItemLook>& Look() const
	{
		return m_look;
	}
	// In the viewer's own first-person view; only its shadow (put away on the viewer's body); as its
	// parts say.
	void SetMode( DrawnItem::Mode mode );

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
};

} // namespace cb::gd
