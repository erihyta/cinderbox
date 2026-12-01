#pragma once

// A person: a character's entity (step 6b, M305.3), what names a player or a ragdoll (the director's entity:
// a reaction finds it by its id; "^^" of what it holds) and where it is, its sockets places the
// pose puts and not nodes. What is seen of it is its look's, drawn through the RenderingServer
// (look.h's DrawnBody). Like another player's item (M303.2's stand-ins) it is out of the tree:
// nothing of it costs a frame, and the crowd's nodes do not grow with its players.
//
// It goes into the tree only while something rides along with it (Anchor): an item that is a node
// in one of its sockets, a scene a reaction makes "attached" to it or to a socket of it; a socket
// gets its node then (SocketNode), and what rides along goes under that. Once nothing does, it
// leaves the tree again and its sockets' nodes go (Release). The viewer's own player, and a
// character whose scene has effects or tracks (nodes of its own), stay in it (SetStays).
//
// For reactions it is a part host (cue_cooked.h): its sockets are its parts, by name ("actor/
// RightHand" is where the pose has that hand's socket), whether they have nodes or not.

#include "cue_cooked.h"

#include <godot_cpp/classes/node3d.hpp>

#include <vector>

namespace cb::gd
{

class CbPerson : public godot::Node3D, public PartHost
{
	GDCLASS( CbPerson, godot::Node3D )

public:
	struct Socket
	{
		godot::String name;
		godot::String bone;			// a joint of the pose, by its profile name
		godot::Transform3D local;	// in the bone's frame, or in the items' hand frame
		bool itemFrame = false;		// a built-in hand: `local` is in AnimSet::AttachFrame's frame
		godot::Transform3D placed;	// in the body's own frame, where the pose put it last
		godot::ObjectID node;		// its CbSocket, while it has one
	};

	// Where it goes when it is in the tree (the director), and its sockets.
	void Setup( godot::Node* home, std::vector<Socket> sockets );
	godot::Node* Home() const;
	std::vector<Socket>& Sockets()
	{
		return m_sockets;
	}
	const std::vector<Socket>& Sockets() const
	{
		return m_sockets;
	}
	const Socket* Find( const godot::String& name ) const;
	// Where the pose has a socket now (its node too, when it has one).
	void PlaceSocket( Socket& socket, const godot::Transform3D& placed );
	// A socket's node, if it has one now.
	godot::Node3D* NodeOf( const Socket& socket ) const;
	// In the tree, under its home, where it is.
	godot::Node3D* Anchor();
	// In the tree with a node for the socket (made now if it has none): what rides along with the
	// socket goes under it. Null: no such socket.
	godot::Node3D* SocketNode( const godot::String& name );
	// Out of the tree again, its sockets' nodes gone, when nothing rides along with it and it does
	// not stay: true if it left.
	bool Release();
	// Stays in the tree, with a node for every socket (the viewer's own; a character with effects).
	void SetStays( bool stays );
	bool Stays() const
	{
		return m_stays;
	}
	// Where it is in the world, in the tree or not.
	godot::Transform3D Global() const;

	// PartHost: its sockets, by name.
	bool HasPart( const godot::String& path ) const override;
	bool SetPart( const godot::String& path, const godot::String& property, const godot::Variant& value ) override;
	godot::Variant GetPart( const godot::String& path, const godot::String& property ) const override;
	bool CallPart( const godot::String& path, const godot::String& method, const godot::Array& args ) override;
	bool PlayPart( const godot::String& player, const godot::String& animation ) override;
	void StopPart( const godot::String& player ) override;
	bool PartTransform( const godot::String& path, godot::Transform3D& global, godot::Transform3D& inHost ) const override;
	godot::Node* HeldBy( godot::Transform3D& frame ) override;
	godot::Node* AnchorOf( const godot::String& part, godot::Transform3D& frame ) override;

protected:
	static void _bind_methods();

private:
	// (For the checks: check_bodies.gd.)
	void add_socket( const godot::String& name, const godot::Transform3D& placed );
	void place_socket( const godot::String& name, const godot::Transform3D& placed );
	godot::Node3D* get_socket_node( const godot::String& name ) const;
	bool release()
	{
		return Release();
	}

	godot::ObjectID m_home;
	std::vector<Socket> m_sockets;
	bool m_stays = false;
};

} // namespace cb::gd
