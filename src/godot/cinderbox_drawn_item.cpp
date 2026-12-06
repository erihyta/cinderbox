#include "cinderbox_drawn_item.h"
#include "cinderbox_person.h"

#include "cue_rules.h"
#include "package_cook.h"
#include "look_cook.h"

#include <godot_cpp/variant/utility_functions.hpp>

#include <functional>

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

Node* CbDrawnItem::HeldBy( Transform3D& frame )
{
	frame = m_heldFrame;
	if ( is_inside_tree() )
	{
		return nullptr;
	}
	auto* by = Object::cast_to<Node>( ObjectDB::get_instance( m_heldBy ) );
	if ( PartHost* holder = by != nullptr && m_heldPart.is_empty() == false ? PartHostOf( by ) : nullptr )
	{
		// (A person's socket, M305.3: its node, made now.)
		Transform3D in;
		Node* anchor = holder->AnchorOf( m_heldPart, in );
		frame = in * m_heldFrame;
		return anchor;
	}
	return by;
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
	set_process( m_drawn->Playing() ); // (what its players play when it is shown)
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
	if ( auto* drawn = Object::cast_to<CbDrawnItem>( node ) )
	{
		return drawn;
	}
	return Object::cast_to<CbPerson>( node );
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

CbDrawnItem* MakeDrawnItem( std::shared_ptr<const ItemLook> look )
{
	if ( look == nullptr || look->Complete() == false )
	{
		return nullptr;
	}
	auto* drawn = memnew( CbDrawnItem );
	drawn->Setup( look );
	drawn->set_meta( "cb_carried", look->InCarriedFrame() ); // (its root is no CbItem)
	if ( look->Plain() == false )
	{
		AddRulesNodes( drawn, *look );
	}
	return drawn;
}

void AddRulesNodes( Node* under, const ItemLook& look )
{
	std::vector<Transform3D> places( look.Tree().size() );
	for ( size_t i = 0; i < look.Tree().size(); ++i )
	{
		const ItemLook::TreePart& part = look.Tree()[i];
		places[i] = part.parent >= 0 ? places[size_t( part.parent )] * part.local : Transform3D();
		if ( part.kind == int( cb::package::PartKind::Rules ) )
		{
			auto* rules = memnew( CbRules );
			rules->set_name( part.path.get_file() );
			rules->set_sheet( part.sheet );
			rules->set_transform( places[i] );
			under->add_child( rules );
		}
	}
}

std::shared_ptr<ItemLook> LookOfScene( Node* root, const String& path, String& why )
{
	auto utf8 = []( const String& text ) { return std::string( text.utf8().get_data() ); };
	cb::package::Package cooked;
	cooked.mod = "preview";
	LookCooker cooker( cooked );
	PackedStringArray leftOut;
	cooker.Cook( root, utf8( path ), leftOut );
	if ( leftOut.is_empty() == false )
	{
		why = String( "; " ).join( leftOut );
		return nullptr;
	}
	// (Its sheets too: a rules part names one the item has.)
	std::function<void( Node* )> sheets = [&]( Node* n ) {
		if ( auto* rules = Object::cast_to<CbRules>( n ) )
		{
			cb::package::Chunk chunk;
			chunk.kind = cb::package::ChunkKind::Sheet;
			chunk.name = utf8( rules->get_sheet() );
			const std::string text = utf8( rules->SheetText() );
			chunk.bytes.assign( text.begin(), text.end() );
			cooked.chunks.push_back( std::move( chunk ) ); // (after the look: its chunks' places stay)
		}
		for ( int i = 0; i < n->get_child_count(); ++i )
		{
			sheets( n->get_child( i ) );
		}
	};
	sheets( root );
	std::vector<uint8_t> bytes;
	auto read = std::make_shared<cb::package::Package>();
	std::string problem;
	if ( cb::package::Cook( cooked, bytes, problem, read.get() ) == false )
	{
		why = String::utf8( problem.c_str() );
		return nullptr;
	}
	size_t lookChunk = read->chunks.size();
	for ( size_t i = 0; i < read->chunks.size(); ++i )
	{
		lookChunk = read->chunks[i].kind == cb::package::ChunkKind::Look ? i : lookChunk;
	}
	std::shared_ptr<ItemLook> look = lookChunk < read->chunks.size() ? ItemLook::FromCooked( read, lookChunk, std::make_shared<CookedResources>() ) : nullptr;
	if ( look == nullptr )
	{
		why = "it has no look";
		return nullptr;
	}
	if ( look->Complete() == false )
	{
		why = look->Why();
		return nullptr;
	}
	return look;
}

namespace cooked_looks
{

Node* DrawnFromScene( Node* root, String& why )
{
	const String path = root != nullptr && root->get_scene_file_path().is_empty() == false ? root->get_scene_file_path() : String( "res://preview.tscn" );
	std::shared_ptr<ItemLook> look = root != nullptr ? LookOfScene( root, path, why ) : nullptr;
	return look != nullptr ? MakeDrawnItem( look ) : nullptr;
}

} // namespace cooked_looks

} // namespace cb::gd
