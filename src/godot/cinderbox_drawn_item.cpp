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

void CbDrawnItem::SetupDetached( std::shared_ptr<const ItemLook> look, const RID& scenario )
{
	m_look = std::move( look );
	m_drawn = std::make_unique<DrawnItem>( m_look, scenario );
	m_drawn->SetMode( m_mode );
}

Node* CbDrawnItem::HeldBy( Transform3D& frame ) const
{
	frame = m_heldFrame;
	return is_inside_tree() ? nullptr : Object::cast_to<Node>( ObjectDB::get_instance( m_heldBy ) );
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

bool CbDrawnItem::HasPart( const String& path ) const
{
	return m_drawn != nullptr && m_drawn->HasPart( path );
}

bool CbDrawnItem::SetPart( const String& path, const String& property, const Variant& value )
{
	return m_drawn != nullptr && m_drawn->SetPart( path, property, value );
}

Variant CbDrawnItem::GetPart( const String& path, const String& property ) const
{
	return m_drawn != nullptr ? m_drawn->GetPart( path, property ) : Variant();
}

bool CbDrawnItem::CallPart( const String& path, const String& method, const Array& args )
{
	if ( m_drawn == nullptr )
	{
		return false;
	}
	if ( method == String( "set_visible" ) && args.size() == 1 )
	{
		return m_drawn->SetPart( path, "visible", args[0] );
	}
	return args.is_empty() && m_drawn->CallPart( path, method );
}

bool CbDrawnItem::PlayPart( const String& player, const String& animation )
{
	const bool played = m_drawn != nullptr && m_drawn->Play( player, animation );
	if ( is_inside_tree() )
	{
		set_process( played || ( m_drawn != nullptr && m_drawn->Playing() ) );
	}
	return played;
}

void CbDrawnItem::StopPart( const String& player )
{
	if ( m_drawn != nullptr )
	{
		m_drawn->Stop( player );
	}
}

bool CbDrawnItem::PartTransform( const String& path, Transform3D& global, Transform3D& inHost ) const
{
	if ( m_drawn == nullptr || m_drawn->PartInLook( path, inHost ) == false )
	{
		return false;
	}
	if ( is_inside_tree() == false )
	{
		return m_drawn->PartPlace( path, global ); // (a stand-in: where it is drawn)
	}
	global = get_global_transform() * inHost;
	return true;
}

PartHost* PartHostOf( Node* node )
{
	return Object::cast_to<CbDrawnItem>( node );
}

void CbDrawnItem::_notification( int what )
{
	switch ( what )
	{
		case NOTIFICATION_PROCESS:
			// (Its animations, while one plays.)
			if ( m_drawn != nullptr )
			{
				m_drawn->Advance( get_process_delta_time() );
			}
			if ( m_drawn == nullptr || m_drawn->Playing() == false )
			{
				set_process( false );
			}
			break;
		case NOTIFICATION_ENTER_WORLD:
			Make();
			break;
		case NOTIFICATION_EXIT_WORLD:
			m_drawn.reset();
			break;
		case NOTIFICATION_PREDELETE:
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
