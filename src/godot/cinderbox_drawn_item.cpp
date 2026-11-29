#include "cinderbox_drawn_item.h"

#include <godot_cpp/classes/world3d.hpp>

using namespace godot;

namespace cb::gd
{

CbDrawnItem::CbDrawnItem()
{
	set_notify_transform( true );
}

void CbDrawnItem::Setup( std::shared_ptr<const ItemLook> look )
{
	m_look = std::move( look );
	m_drawn.reset();
	if ( is_inside_tree() )
	{
		Make();
	}
}

void CbDrawnItem::SetMode( DrawnItem::Mode mode )
{
	m_mode = mode;
	if ( m_drawn != nullptr )
	{
		m_drawn->SetMode( mode );
	}
}

void CbDrawnItem::Make()
{
	Ref<World3D> world = get_world_3d();
	if ( m_look == nullptr || world.is_null() )
	{
		return;
	}
	m_drawn = std::make_unique<DrawnItem>( m_look, world->get_scenario() );
	m_drawn->SetMode( m_mode );
	m_drawn->Place( get_global_transform() );
	m_drawn->SetVisible( is_visible_in_tree() );
}

void CbDrawnItem::_notification( int what )
{
	switch ( what )
	{
		case NOTIFICATION_ENTER_WORLD:
			Make();
			break;
		case NOTIFICATION_EXIT_WORLD:
			m_drawn.reset();
			break;
		case NOTIFICATION_TRANSFORM_CHANGED:
			if ( m_drawn != nullptr )
			{
				m_drawn->Place( get_global_transform() );
			}
			break;
		case NOTIFICATION_VISIBILITY_CHANGED:
			if ( m_drawn != nullptr )
			{
				m_drawn->SetVisible( is_visible_in_tree() );
			}
			break;
		default:
			break;
	}
}

} // namespace cb::gd
