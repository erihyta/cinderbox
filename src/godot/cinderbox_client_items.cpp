#include "cinderbox_client_parts.h"
#include "cue_rules.h"

namespace cb::gd
{

// --- Sockets and held items ------------------------------------------------------------------------

void CinderboxClient::PlaceSockets( uint64_t visual )
{
	auto it = m_sockets.find( visual );
	DrawnBody* body = BodyOf( visual );
	if ( it == m_sockets.end() || body == nullptr )
	{
		return;
	}
	if ( auto effects = m_effects.find( visual ); effects != m_effects.end() )
	{
		const Transform3D skeleton = body->Look().SkeletonInRoot();
		for ( const EffectPlace& effect : effects->second )
		{
			if ( auto* node = Object::cast_to<Node3D>( ObjectDB::get_instance( effect.node ) ) )
			{
				node->set_transform( effect.bone >= 0 ? skeleton * body->BoneGlobal( effect.bone ) * effect.local : effect.local );
			}
		}
	}
	// From the pose itself, so what a socket holds is where the server's pose has the bone; in the
	// entity's frame (the sockets are its children: they move with it). The viewer's own hands in
	// first person are where the view draws them (the view's pose), and where the body's pose has
	// them is kept for the shadow of what they hold.
	const bool view = m_firstPersonVisual == visual;
	const Transform3D pose = body->Look().PoseInRoot();
	for ( const SocketPlace& place : it->second )
	{
		auto* socket = Object::cast_to<Node3D>( ObjectDB::get_instance( place.node ) );
		Transform3D joint;
		if ( socket == nullptr || body->JointTransform( place.bone, joint, place.itemFrame ) == false )
		{
			continue;
		}
		const bool hand = place.name == String( "RightHand" ) || place.name == String( "LeftHand" );
		if ( view && hand )
		{
			m_trueSockets[socket->get_instance_id()] = body->PoseGlobal() * joint * place.local;
			if ( body->JointTransform( place.bone, joint, place.itemFrame, true ) )
			{
				socket->set_transform( pose * joint * place.local );
			}
			continue;
		}
		m_trueSockets.erase( socket->get_instance_id() );
		socket->set_transform( pose * joint * place.local );
	}
}

std::shared_ptr<const ItemLook> CinderboxClient::PlainItemLook( const present::Visual& v )
{
	if ( v.itemKind >= m_frame.schema.itemKinds.size() )
	{
		return nullptr;
	}
	const std::string& kind = m_frame.schema.itemKinds[v.itemKind];
	if ( auto found = m_plainItemLooks.find( kind ); found != m_plainItemLooks.end() )
	{
		return found->second;
	}
	// Its cooked look (M300: nothing of its scene is loaded); an item without one (cooked before M300)
	// from its scene, cooked in memory the same way.
	std::shared_ptr<const ItemLook> look;
	auto scene = m_itemLooks.find( kind );
	std::shared_ptr<const ItemLook> made = scene != m_itemLooks.end() ? cooked_looks::Find( scene->second ) : nullptr;
	Ref<PackedScene> prefab = made == nullptr ? Prefab( v ) : Ref<PackedScene>();
	if ( Node* instance = prefab.is_valid() ? cue::Instantiate( prefab ) : nullptr )
	{
		made = ItemLook::FromScene( instance );
		memdelete( instance );
	}
	if ( made != nullptr && made->Plain() && made->Parts().empty() == false )
	{
		look = std::move( made );
	}
	m_plainItemLooks[kind] = look;
	return look;
}

Node3D* CinderboxClient::CookedItemNodes( const present::Visual& v )
{
	if ( v.kind != present::VisualKind::Item || v.itemKind >= m_frame.schema.itemKinds.size() )
	{
		return nullptr;
	}
	auto scene = m_itemLooks.find( m_frame.schema.itemKinds[v.itemKind] );
	std::shared_ptr<const ItemLook> look = scene != m_itemLooks.end() ? cooked_looks::Find( scene->second ) : nullptr;
	if ( look == nullptr || look->Complete() == false )
	{
		return nullptr;
	}
	// One node, its look drawn (its emitters, lights and animations too, M303.1), and a node for each
	// of its rules (their reactions act on its parts by path).
	auto* drawn = memnew( CbDrawnItem );
	drawn->Setup( look );
	drawn->set_meta( "cb_carried", look->InCarriedFrame() ); // (its root is no CbItem)
	std::vector<Transform3D> places( look->Tree().size() );
	for ( size_t i = 0; i < look->Tree().size(); ++i )
	{
		const ItemLook::TreePart& part = look->Tree()[i];
		places[i] = part.parent >= 0 ? places[size_t( part.parent )] * part.local : Transform3D();
		if ( part.kind == int( cb::item::PartKind::Rules ) && look->Plain() == false )
		{
			auto* rules = memnew( CbRules );
			rules->set_name( part.path.get_file() );
			rules->set_sheet( part.sheet );
			rules->set_transform( places[i] );
			drawn->add_child( rules );
		}
	}
	return drawn;
}

std::shared_ptr<const ItemLook> CinderboxClient::NodelessLook( const present::Visual& v )
{
	if ( std::shared_ptr<const ItemLook> plain = PlainItemLook( v ) )
	{
		return plain;
	}
	if ( v.itemKind >= m_frame.schema.itemKinds.size() )
	{
		return nullptr;
	}
	auto scene = m_itemLooks.find( m_frame.schema.itemKinds[v.itemKind] );
	std::shared_ptr<const ItemLook> look = scene != m_itemLooks.end() ? cooked_looks::Find( scene->second ) : nullptr;
	return look != nullptr && look->Complete() ? look : nullptr;
}

CinderboxClient::NodelessItem::~NodelessItem()
{
	if ( CbDrawnItem* standIn = StandIn() )
	{
		if ( auto* director = Object::cast_to<CbDirector>( ObjectDB::get_instance( this->director ) ) )
		{
			director->remove_stand_in( standIn );
		}
		memdelete( standIn );
	}
}

CbDrawnItem* CinderboxClient::NodelessItem::StandIn() const
{
	return Object::cast_to<CbDrawnItem>( ObjectDB::get_instance( standIn ) );
}

DrawnItem* CinderboxClient::NodelessItem::Drawing() const
{
	if ( plain != nullptr )
	{
		return plain.get();
	}
	CbDrawnItem* standIn = StandIn();
	return standIn != nullptr ? standIn->Drawing() : nullptr;
}

Node* CinderboxClient::KindHost( const std::string& kind, const ItemLook& look )
{
	if ( auto found = m_kindHosts.find( kind ); found != m_kindHosts.end() )
	{
		if ( auto* host = Object::cast_to<Node>( ObjectDB::get_instance( found->second ) ) )
		{
			return host;
		}
	}
	// Its rules' nodes, once a kind (not an entity: its reactions act for its stand-ins alone).
	auto* host = memnew( Node3D );
	host->set_name( String( "kind_" ) + String::utf8( kind.c_str() ).replace( ".", "_" ) );
	host->set_meta( "cue_host", true );
	std::vector<Transform3D> places( look.Tree().size() );
	for ( size_t i = 0; i < look.Tree().size(); ++i )
	{
		const ItemLook::TreePart& part = look.Tree()[i];
		places[i] = part.parent >= 0 ? places[size_t( part.parent )] * part.local : Transform3D();
		if ( part.kind == int( cb::item::PartKind::Rules ) )
		{
			auto* rules = memnew( CbRules );
			rules->set_name( part.path.get_file() );
			rules->set_sheet( part.sheet );
			rules->set_transform( places[i] );
			host->add_child( rules );
		}
	}
	Director()->add_child( host );
	m_kindHosts[kind] = ObjectID( host->get_instance_id() );
	return host;
}

std::unique_ptr<CinderboxClient::NodelessItem> CinderboxClient::MakeNodeless( uint64_t visual, const present::Visual& v )
{
	auto made = std::make_unique<NodelessItem>();
	made->holder = v.holder;
	made->socket = v.socket;
	made->kind = v.itemKind;
	std::shared_ptr<const ItemLook> look = NodelessLook( v );
	if ( look == nullptr )
	{
		return made;
	}
	if ( look->Plain() )
	{
		made->plain = std::make_unique<DrawnItem>( look, get_world_3d()->get_scenario() );
		return made;
	}
	// One that does more than look: a stand-in its kind's reactions act for.
	const std::string& kind = m_frame.schema.itemKinds[v.itemKind];
	auto* standIn = memnew( CbDrawnItem );
	standIn->set_name( EntityName( v ) );
	standIn->SetupDetached( look, get_world_3d()->get_scenario() );
	CbDirector* director = Director();
	director->add_entity( standIn, "item", String::utf8( kind.c_str() ), int64_t( v.netId ) );
	Node* holder = get_entity_node( int64_t( v.holder ) );
	director->add_stand_in( standIn, KindHost( kind, *look ), holder );
	made->holderNode = holder != nullptr ? ObjectID( holder->get_instance_id() ) : ObjectID();
	made->standIn = ObjectID( standIn->get_instance_id() );
	made->director = ObjectID( director->get_instance_id() );
	m_stateHashes.erase( visual );
	return made;
}

bool CinderboxClient::DrawsWithoutNode( const present::Visual& v )
{
	// In another player's socket (not the viewer's own: its view model and predictions are nodes'),
	// and its look only looks, or is cooked whole (M303.2: its reactions act for a stand-in).
	return v.kind == present::VisualKind::Item && v.holder != 0 && v.holder != m_frame.frame.localNetId &&
		   SocketNode( v.holder, v.socket ) != nullptr && NodelessLook( v ) != nullptr;
}

void CinderboxClient::UpdateDrawnItem( uint64_t visual, const present::Visual& v, NodelessItem& nodeless )
{
	DrawnItem* drawing = nodeless.Drawing();
	if ( drawing == nullptr )
	{
		m_drawnItems.erase( visual );
		return;
	}
	DrawnItem& item = *drawing;
	if ( v.holder != nodeless.holder || v.socket != nodeless.socket || v.itemKind != nodeless.kind || v.holder == m_frame.frame.localNetId )
	{
		// Another holder, socket or kind (or the viewer's now): made anew next frame, as what it is.
		m_drawnItems.erase( visual );
		return;
	}
	Node3D* socket = SocketNode( v.holder, v.socket );
	flecs::entity holder = socket != nullptr ? m_mirror->VisualOf( v.holder ) : flecs::entity();
	const DrawnBody* body = holder.is_valid() ? BodyOf( holder.id() ) : nullptr;
	if ( body == nullptr )
	{
		// Out of sight now, or a node's to draw (its holder's own, lying in the world): the next
		// frame makes that.
		m_drawnItems.erase( visual );
		return;
	}
	// Where its socket is on the body (the socket's place, as the pose put it), and the scene in
	// it as a node of it would be (SceneInSocket).
	const Transform3D inSocket = v.socket <= kSocketLeftHand ? item.Look().InCarriedFrame() : Transform3D();
	item.Place( body->Global() * socket->get_transform() * inSocket );
	if ( CbDrawnItem* standIn = nodeless.StandIn() )
	{
		// Where what its reactions make "attached" goes, who holds it (its node, made again with
		// its character), and its animations moved on.
		standIn->SetHeldBy( socket, inSocket );
		Node* holderNode = get_entity_node( int64_t( v.holder ) );
		if ( ObjectID( holderNode != nullptr ? holderNode->get_instance_id() : 0 ) != nodeless.holderNode )
		{
			nodeless.holderNode = holderNode != nullptr ? ObjectID( holderNode->get_instance_id() ) : ObjectID();
			Director()->set_stand_in_holder( standIn, holderNode );
		}
		if ( item.Playing() )
		{
			item.Advance( get_process_delta_time() );
		}
	}
	const bool dead = holder.get<present::Visual>().dead;
	item.SetVisible( dead == false );
	item.SetShadows( m_eyeKnown == false || m_eye.distance_squared_to( body->Global().origin ) < kShadowDistance * kShadowDistance );
}

Node3D* CinderboxClient::SocketNode( uint32_t holderNetId, uint8_t socket ) const
{
	if ( socket >= m_frame.schema.sockets.size() )
	{
		return nullptr;
	}
	flecs::entity holder = m_mirror ? m_mirror->VisualOf( holderNetId ) : flecs::entity();
	if ( holder.is_valid() == false )
	{
		return nullptr;
	}
	auto it = m_sockets.find( holder.id() );
	if ( it == m_sockets.end() )
	{
		return nullptr;
	}
	String name = String::utf8( m_frame.schema.sockets[socket].c_str() );
	for ( const SocketPlace& place : it->second )
	{
		if ( place.name == name )
		{
			return Object::cast_to<Node3D>( ObjectDB::get_instance( place.node ) );
		}
	}
	return nullptr; // this character has no such socket
}

void CinderboxClient::PlaceItem( uint32_t holderNetId, Node3D* socket, Node3D* item )
{
	// One "Item" per socket: whatever still carries the name is on its way out.
	if ( Node* old = socket->get_node_or_null( "Item" ); old != nullptr && old != item )
	{
		old->set_name( "Leaving" );
	}
	if ( item->get_parent() == nullptr )
	{
		socket->add_child( item );
	}
	else if ( item->get_parent() != socket )
	{
		item->reparent( socket, false );
	}
	item->set_name( "Item" );
	ItemsChanged( holderNetId );
}

void CinderboxClient::ItemsChanged( uint32_t holderNetId )
{
	// The holder's animations reach its items by path; Godot's players cache what a path found.
	flecs::entity holder = m_mirror ? m_mirror->VisualOf( holderNetId ) : flecs::entity();
	if ( holder.is_valid() == false )
	{
		return;
	}
	auto it = m_trackPlayers.find( holder.id() );
	if ( auto* tracks = it != m_trackPlayers.end() ? Object::cast_to<CbTrackPlayer>( ObjectDB::get_instance( it->second ) ) : nullptr )
	{
		tracks->clear_caches();
	}
}

// (Shared with the world's part: cinderbox_client_parts.h.)

// Where an item's scene goes in the frame it is carried in (a hand's socket, or its body's frame
// in the world): moved so that its carrying grip (CbItem::carry_grip) is at the origin. Looked up once per node.
Transform3D SceneInCarriedFrame( Node3D* node )
{
	static const StringName kKey( "cb_carried" );
	if ( node->has_meta( kKey ) == false )
	{
		node->set_meta( kKey, CbItem::CarryFrameUnder( node ).affine_inverse() );
	}
	return node->get_meta( kKey );
}

// Where an item's scene goes in a socket: in a hand, by its carrying grip; in any other socket (a
// holster on the back, on the hip), as the scene is, since a holster does not hold it by the grip.
Transform3D SceneInSocket( Node3D* node, uint8_t socket )
{
	return socket <= kSocketLeftHand ? SceneInCarriedFrame( node ) : Transform3D();
}

namespace
{
// (A function, not a global: a StringName cannot be made before Godot is up.)
const StringName& Lean()
{
	static const StringName name( "cb_lean" );
	return name;
}

// What only a holder makes sense of: a reaction about the one who holds it, a prediction (the
// holder's press).
bool AboutHolder( Node* node )
{
	if ( node->is_class( "CbPrediction" ) )
	{
		return true;
	}
	return node->is_class( "CbReaction" ) && String( NodePath( node->get( "subject" ) ) ).begins_with( "^^" );
}

// The topmost such nodes under `root` (not the ones inside them), in tree order.
void CollectAboutHolder( Node* node, std::vector<Node*>& out )
{
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		Node* child = node->get_child( i );
		if ( AboutHolder( child ) )
		{
			out.push_back( child );
		}
		else
		{
			CollectAboutHolder( child, out );
		}
	}
}
} // namespace

void CinderboxClient::LeanItem( Node3D* node )
{
	if ( node == nullptr || node->has_meta( Lean() ) || Object::cast_to<CbDrawnItem>( node ) != nullptr )
	{
		return; // (a drawn look has nothing about a holder: it only looks)
	}
	std::vector<Node*> found;
	CollectAboutHolder( node, found );
	for ( Node* n : found )
	{
		n->get_parent()->remove_child( n );
		n->queue_free();
	}
	node->set_meta( Lean(), int64_t( found.size() ) );
}

namespace
{
// The nodes under `node` (and it) that `owner` owns: a node moved from one scene into another keeps
// its owner, the scene it came from, and Godot warns on every one (M274: "will make owner 'Rifle'
// inconsistent", on picking an item up).
void Owned( Node* node, const Node* owner, std::vector<Node*>& out )
{
	if ( node->get_owner() == owner )
	{
		out.push_back( node );
	}
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		Owned( node->get_child( i ), owner, out );
	}
}
} // namespace

void CinderboxClient::FullItem( Node3D* node, const present::Visual& v )
{
	if ( node == nullptr || node->has_meta( Lean() ) == false )
	{
		return;
	}
	node->remove_meta( Lean() );
	Node* fresh = CookedItemNodes( v );
	if ( fresh == nullptr )
	{
		Ref<PackedScene> prefab = Prefab( v );
		fresh = prefab.is_valid() ? cue::Instantiate( prefab ) : nullptr;
	}
	if ( fresh == nullptr )
	{
		return;
	}
	// Each one back under the same parent, at the same place among its siblings.
	std::vector<Node*> found;
	CollectAboutHolder( fresh, found );
	for ( Node* n : found )
	{
		Node* from = n->get_parent();
		NodePath where = fresh->get_path_to( from );
		int index = n->get_index();
		Node* into = String( where ) == String( "." ) ? static_cast<Node*>( node ) : node->get_node_or_null( where );
		// (Owned by the item it goes into, as its own nodes are, not by the copy it came from.)
		std::vector<Node*> owned;
		Owned( n, fresh, owned );
		for ( Node* o : owned )
		{
			o->set_owner( nullptr );
		}
		from->remove_child( n );
		if ( into == nullptr )
		{
			memdelete( n );
			continue;
		}
		into->add_child( n );
		into->move_child( n, std::min( index, into->get_child_count() - 1 ) );
		for ( Node* o : owned )
		{
			o->set_owner( node );
		}
	}
	memdelete( fresh );
}

void CinderboxClient::UpdateItem( uint64_t visual, const present::Visual& v, const present::RenderPose& pose, Node3D* node )
{
	// Nobody has it: only its look, body and own reactions. Somebody does: all of it; but what is
	// the viewer's alone (its predictions) and the simulation's (its motions) only in the viewer's
	// own hands (M260: every other player's bat predicted the viewer's swing).
	static const StringName kForOthers( "cb_for_others" );
	const bool others = v.holder != 0 && v.holder != m_frame.frame.localNetId;
	if ( v.holder == 0 )
	{
		LeanItem( node );
		node->remove_meta( kForOthers );
	}
	else if ( others == false && node->has_meta( kForOthers ) )
	{
		// It came to the viewer from another: made again, with what is the viewer's.
		ItemShadow( node, nullptr );
		node->set_name( "Removed" );
		node->queue_free();
		m_nodes.erase( visual );
		m_stateHashes.erase( visual );
		m_itemHolders.erase( visual );
		ItemsChanged( v.holder );
		return;
	}
	else
	{
		FullItem( node, v );
		if ( others && node->has_meta( kForOthers ) == false )
		{
			node->set_meta( kForOthers, true );
			TypedArray<Node> found = node->find_children( "*", "CbPrediction", true, false );
			for ( int64_t i = 0; i < found.size(); ++i )
			{
				if ( Node* n = Object::cast_to<Node>( found[i] ); n != nullptr && n->is_queued_for_deletion() == false )
				{
					n->get_parent()->remove_child( n );
					n->queue_free();
				}
			}
		}
	}
	// Floating in the viewer's own first-person view (CbItem.view_camera): out of its socket's
	// frame while it does, and back in it the moment it does not (dropped, put away, another view).
	static const StringName kFloating( "cb_floating" );
	Transform3D eye;
	// In the viewer's own hand in first person: drawn in the view (the view model's layer), and its
	// shadow cast from where the body's pose has the hand.
	static const StringName kInView( "cb_in_view" );
	bool inView = m_firstPerson && v.holder != 0 && v.holder == m_frame.frame.localNetId && v.stowed == false && v.socket <= kSocketLeftHand;
	if ( node->has_meta( kInView ) && inView == false )
	{
		node->remove_meta( kInView );
		ViewLayers( node, false );
		ItemShadow( node, nullptr );
	}
	// What the viewer has put away hangs on its body, and is as its body is: in the world, casting
	// its shadow, and not drawn.
	static const StringName kOnBody( "cb_on_body" );
	bool onBody = m_firstPerson && v.holder != 0 && v.holder == m_frame.frame.localNetId && inView == false;
	if ( onBody != node->has_meta( kOnBody ) )
	{
		ShadowsOnly( node, onBody );
		if ( onBody )
		{
			node->set_meta( kOnBody, true );
		}
		else
		{
			node->remove_meta( kOnBody );
		}
	}
	bool floats = inView && ViewFrameOf( v.itemKind, eye );
	bool floated = node->has_meta( kFloating );
	if ( floated && floats == false )
	{
		node->remove_meta( kFloating );
		node->set_as_top_level( false );
	}
	uint32_t& drawnWith = m_itemHolders[visual];
	if ( v.holder == 0 )
	{
		// Lying in the world, where its body is (the frame gives its grip).
		CbDirector* world = Director();
		if ( node->get_parent() != world )
		{
			node->set_name( "Leaving" ); // the socket's "Item" is free for the next one
			node->reparent( world, false );
			node->set_name( "item_" + String::num_int64( int64_t( v.netId ) ) );
		}
		if ( drawnWith != 0 )
		{
			ItemsChanged( drawnWith );
			drawnWith = 0;
		}
		node->set_visible( true );
		node->set_transform( Transform3D( Basis( ToGodot( pose.rotation ) ), ToGodot( pose.position ) ) * SceneInCarriedFrame( node ) );
		return;
	}
	drawnWith = v.holder;
	// In its holder's socket (the holder's node may have been rebuilt since).
	Node3D* socket = SocketNode( v.holder, v.socket );
	if ( ( socket == nullptr && ItemOutOfSight( v ) ) || ( socket != nullptr && DrawsWithoutNode( v ) ) )
	{
		// Another's, put away out of sight: no node until it is in sight again (M260).
		if ( String( node->get_name() ) == String( "Item" ) )
		{
			ItemsChanged( v.holder );
		}
		ItemShadow( node, nullptr );
		node->set_name( "Removed" );
		node->queue_free();
		m_nodes.erase( visual );
		m_stateHashes.erase( visual );
		m_itemHolders.erase( visual );
		return;
	}
	if ( socket == nullptr )
	{
		// Stowed out of sight (or this character has no such socket): the hand's "Item" is free for
		// what is taken out next, and the item stays under its holder, so "^^" is still the holder.
		if ( String( node->get_name() ) == String( "Item" ) )
		{
			node->set_name( "Stowed_" + String::num_int64( int64_t( v.netId ) ) );
			ItemsChanged( v.holder );
		}
		node->set_visible( false );
		return;
	}
	if ( node->get_parent() != socket )
	{
		PlaceItem( v.holder, socket, node );
		node->set_transform( SceneInSocket( node, v.socket ) );
	}
	else if ( floated && floats == false )
	{
		node->set_transform( SceneInSocket( node, v.socket ) );
	}
	if ( floats )
	{
		if ( floated == false )
		{
			node->set_as_top_level( true );
		}
		node->set_meta( kFloating, eye );
		node->set_global_transform( ViewItemTransform( eye ) );
		m_viewItems.push_back( ObjectID( node->get_instance_id() ) );
	}
	node->set_visible( true );
	if ( inView )
	{
		node->set_meta( kInView, true );
		ViewLayers( node, true ); // what a reaction added under it since, too
		auto body = m_trueSockets.find( socket->get_instance_id() );
		if ( body != m_trueSockets.end() )
		{
			Transform3D at = body->second * SceneInSocket( node, v.socket );
			ItemShadow( node, &at );
		}
	}
}

// The shadow of an item that is drawn in the view: a copy of its meshes that only casts shadows,
// `at` where the item's scene would be in the body's own hand. Null: no more of it.
void CinderboxClient::ItemShadow( Node3D* item, const Transform3D* at )
{
	uint64_t key = item->get_instance_id();
	auto found = m_itemShadows.find( key );
	auto* shadow = found != m_itemShadows.end() ? Object::cast_to<Node3D>( ObjectDB::get_instance( found->second ) ) : nullptr;
	if ( at == nullptr )
	{
		if ( shadow != nullptr )
		{
			shadow->queue_free();
		}
		if ( found != m_itemShadows.end() )
		{
			m_itemShadows.erase( found );
		}
		return;
	}
	if ( shadow == nullptr && Object::cast_to<CbDrawnItem>( item ) != nullptr )
	{
		// A drawn look's shadow is its look again, drawn as a shadow.
		auto* copy = memnew( CbDrawnItem );
		copy->set_name( "ItemShadow" );
		copy->Setup( Object::cast_to<CbDrawnItem>( item )->Look() );
		copy->SetMode( DrawnItem::Mode::kShadowOnly );
		Director()->add_child( copy );
		copy->set_as_top_level( true );
		m_itemShadows[key] = ObjectID( copy->get_instance_id() );
		shadow = copy;
	}
	if ( shadow == nullptr )
	{
		static const StringName kCast( "cb_cast" );
		shadow = memnew( Node3D );
		shadow->set_name( "ItemShadow" );
		Transform3D toItem = item->get_global_transform().affine_inverse();
		TypedArray<Node> meshes = item->find_children( "*", "MeshInstance3D", true, false );
		for ( int i = 0; i < meshes.size(); ++i )
		{
			auto* mesh = Object::cast_to<MeshInstance3D>( meshes[i] );
			// (What cast none before it came into the view casts none now.)
			int64_t cast = mesh != nullptr && mesh->has_meta( kCast ) ? int64_t( mesh->get_meta( kCast ) ) : int64_t( GeometryInstance3D::SHADOW_CASTING_SETTING_ON );
			if ( mesh == nullptr || mesh->get_mesh().is_null() || cast == int64_t( GeometryInstance3D::SHADOW_CASTING_SETTING_OFF ) )
			{
				continue;
			}
			MeshInstance3D* copy = memnew( MeshInstance3D );
			copy->set_mesh( mesh->get_mesh() );
			copy->set_cast_shadows_setting( GeometryInstance3D::SHADOW_CASTING_SETTING_SHADOWS_ONLY );
			copy->set_transform( toItem * mesh->get_global_transform() );
			shadow->add_child( copy );
		}
		Director()->add_child( shadow );
		shadow->set_as_top_level( true );
		m_itemShadows[key] = ObjectID( shadow->get_instance_id() );
	}
	shadow->set_global_transform( *at );
}

} // namespace cb::gd
