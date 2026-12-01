#include "cinderbox_person.h"
#include "cinderbox_character.h"

#include <godot_cpp/core/class_db.hpp>

using namespace godot;

namespace cb::gd
{

void CbPerson::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "add_socket", "name", "placed" ), &CbPerson::add_socket );
	ClassDB::bind_method( D_METHOD( "place_socket", "name", "placed" ), &CbPerson::place_socket );
	ClassDB::bind_method( D_METHOD( "get_socket_node", "name" ), &CbPerson::get_socket_node );
	ClassDB::bind_method( D_METHOD( "release" ), &CbPerson::release );
}

void CbPerson::Setup( Node* home, std::vector<Socket> sockets )
{
	m_home = home != nullptr ? ObjectID( home->get_instance_id() ) : ObjectID();
	m_sockets = std::move( sockets );
}

Node* CbPerson::Home() const
{
	return Object::cast_to<Node>( ObjectDB::get_instance( m_home ) );
}

const CbPerson::Socket* CbPerson::Find( const String& name ) const
{
	for ( const Socket& socket : m_sockets )
	{
		if ( socket.name == name )
		{
			return &socket;
		}
	}
	return nullptr;
}

void CbPerson::PlaceSocket( Socket& socket, const Transform3D& placed )
{
	socket.placed = placed;
	if ( Node3D* node = NodeOf( socket ) )
	{
		node->set_transform( placed );
	}
}

Node3D* CbPerson::NodeOf( const Socket& socket ) const
{
	return socket.node.is_valid() ? Object::cast_to<Node3D>( ObjectDB::get_instance( socket.node ) ) : nullptr;
}

Node3D* CbPerson::Anchor()
{
	if ( is_inside_tree() == false )
	{
		auto* home = Object::cast_to<Node>( ObjectDB::get_instance( m_home ) );
		if ( home == nullptr || home->is_inside_tree() == false )
		{
			return nullptr;
		}
		home->add_child( this );
	}
	return this;
}

Node3D* CbPerson::SocketNode( const String& name )
{
	for ( Socket& socket : m_sockets )
	{
		if ( socket.name != name )
		{
			continue;
		}
		if ( Anchor() == nullptr )
		{
			return nullptr;
		}
		Node3D* node = NodeOf( socket );
		if ( node == nullptr )
		{
			// ("^^/RightHand/Item" is the same path on every rig.)
			auto* made = memnew( CbSocket );
			made->set_name( socket.name );
			made->set_bone( socket.bone );
			add_child( made );
			made->set_transform( socket.placed );
			socket.node = ObjectID( made->get_instance_id() );
			node = made;
		}
		return node;
	}
	return nullptr;
}

bool CbPerson::Release()
{
	if ( m_stays || is_inside_tree() == false )
	{
		return false;
	}
	// Whatever rides along: anything under a socket, or under the body but a socket's own node.
	int sockets = 0;
	for ( const Socket& socket : m_sockets )
	{
		if ( Node3D* node = NodeOf( socket ) )
		{
			if ( node->get_child_count() > 0 )
			{
				return false;
			}
			++sockets;
		}
	}
	if ( get_child_count() > sockets )
	{
		return false;
	}
	for ( Socket& socket : m_sockets )
	{
		if ( Node3D* node = NodeOf( socket ) )
		{
			remove_child( node );
			memdelete( node );
		}
		socket.node = ObjectID();
	}
	get_parent()->remove_child( this );
	return true;
}

void CbPerson::SetStays( bool stays )
{
	m_stays = stays;
	if ( stays )
	{
		for ( const Socket& socket : m_sockets )
		{
			SocketNode( socket.name );
		}
	}
}

Transform3D CbPerson::Global() const
{
	if ( is_inside_tree() )
	{
		return get_global_transform();
	}
	auto* home = Object::cast_to<Node3D>( ObjectDB::get_instance( m_home ) );
	return home != nullptr && home->is_inside_tree() ? home->get_global_transform() * get_transform() : get_transform();
}

bool CbPerson::HasPart( const String& path ) const
{
	return Find( path ) != nullptr;
}

bool CbPerson::SetPart( const String&, const String&, const Variant& )
{
	return false; // (a socket is a place: what is in it is an item of its own)
}

Variant CbPerson::GetPart( const String&, const String& ) const
{
	return Variant();
}

bool CbPerson::CallPart( const String&, const String&, const Array& )
{
	return false;
}

bool CbPerson::PlayPart( const String&, const String& )
{
	return false;
}

void CbPerson::StopPart( const String& )
{
}

bool CbPerson::PartTransform( const String& path, Transform3D& global, Transform3D& inHost ) const
{
	inHost = Transform3D();
	if ( path.is_empty() == false )
	{
		const Socket* socket = Find( path );
		if ( socket == nullptr )
		{
			return false;
		}
		inHost = socket->placed;
	}
	global = Global() * inHost;
	return true;
}

Node* CbPerson::HeldBy( Transform3D& frame )
{
	// What rides along with it goes under it, in the tree now.
	frame = Transform3D();
	return is_inside_tree() ? nullptr : Anchor();
}

Node* CbPerson::AnchorOf( const String& part, Transform3D& frame )
{
	frame = Transform3D();
	return part.is_empty() ? Anchor() : SocketNode( part );
}

void CbPerson::add_socket( const String& name, const Transform3D& placed )
{
	Socket socket;
	socket.name = name;
	socket.placed = placed;
	m_sockets.push_back( socket );
}

void CbPerson::place_socket( const String& name, const Transform3D& placed )
{
	for ( Socket& socket : m_sockets )
	{
		if ( socket.name == name )
		{
			PlaceSocket( socket, placed );
		}
	}
}

Node3D* CbPerson::get_socket_node( const String& name ) const
{
	const Socket* socket = Find( name );
	return socket != nullptr ? NodeOf( *socket ) : nullptr;
}

} // namespace cb::gd
