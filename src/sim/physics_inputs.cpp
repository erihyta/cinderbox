// The physics world's inputs (M246; ROADMAP step 3). Characters read the physics world and never
// write it themselves: what they do to it goes in by these, so a simulation that follows another's
// physics (the hybrid network model's client, or a test) gets the same physics world whatever its
// own characters do.
//
// Pushers: a kinematic capsule per character, placed every tick where the character is, rounded,
// while it is near something pushed by characters (a ball, an item lying about, a ragdoll). They
// shove those and touch nothing else (components.h, CollisionMask). The server makes the places
// from its characters (MakePusherPlaces); a follower takes them from its frame.
//
// Physics events (types.h, PhysicsEvent): every write to a physics body that reads a character,
// queued while the characters act and applied after they move, before the physics step. A follower
// drops its own and applies its frame's.

#include "simulation.h"

#include "util.h"

#include "box3d/box3d.h"
#include "box3d/collision.h"

#include <algorithm>
#include <cmath>

namespace cb
{

namespace
{

// How far beyond a character's capsule something pushable makes its pusher stand in the world.
constexpr float kPusherReach = 0.25f;

int32_t OnGrid( float v )
{
	return int32_t( std::lround( v * kPusherGrid ) );
}

uint16_t Millimetres( float v )
{
	return uint16_t( std::clamp( std::lround( v * 1000.0f ), 1l, 65535l ) );
}

bool FoundOne( b3ShapeId, void* context )
{
	*static_cast<bool*>( context ) = true;
	return false; // (one is enough)
}

} // namespace

void Simulation::MakePusherPlaces( std::vector<PusherPlace>& out )
{
	out.clear();
	const float dt = m_config.TimeStep();
	for ( const EntityRef& r : m_entities )
	{
		flecs::entity e( m_world, r.entity );
		const Character* c = e.try_get<Character>();
		if ( c == nullptr || c->dead || c->seat != 0 || e.has<Downed>() || e.has<PhysicsBody>() == false || StandsIn( e ) )
		{
			continue; // (one in a seat is carried: it pushes nothing, not its seat)
		}
		float radius = 0.0f, halfHeight = 0.0f;
		if ( const DrivenProp* driven = e.try_get<DrivenProp>() )
		{
			radius = driven->radius;
			halfHeight = driven->halfHeight;
		}
		else if ( const Shape* shape = e.try_get<Shape>(); shape != nullptr && shape->kind == ShapeKind::Capsule )
		{
			radius = shape->halfExtents.x;
			halfHeight = shape->halfExtents.y;
		}
		if ( radius <= 0.0f )
		{
			continue;
		}
		const b3Vec3 at = e.get<Transform>().position;
		// Near anything pushable (it may get there this tick)?
		const float reach = radius + kPusherReach + b3Length( c->velocity ) * dt * 2.0f;
		const b3AABB box = { { at.x - reach, at.y - halfHeight - reach, at.z - reach }, { at.x + reach, at.y + halfHeight + reach, at.z + reach } };
		const b3QueryFilter filter = { CatPusher, CatPushable | CatRagdoll, 0, nullptr };
		bool found = false;
		b3World_OverlapAABB( m_physicsWorld, box, filter, FoundOne, &found );
		if ( found == false )
		{
			continue;
		}
		out.push_back( { r.netId, OnGrid( at.x ), OnGrid( at.y ), OnGrid( at.z ), Millimetres( radius ), Millimetres( halfHeight ) } );
	}
}

void Simulation::PlacePushers( const InputFrame& frame )
{
	m_physicsMade.tick = frame.tick;
	if ( m_followsPhysics )
	{
		m_physicsMade.pushers = frame.pushers;
	}
	else
	{
		MakePusherPlaces( m_physicsMade.pushers );
	}

	const float dt = m_config.TimeStep();
	const uint16_t world0 = uint16_t( m_physicsWorld.index1 - 1 );
	auto inWorld = [world0]( b3BodyId id ) {
		id.world0 = world0;
		return id;
	};
	// The pushers there are, by their characters (entities of the physics world's: M247).
	std::vector<std::pair<uint32_t, flecs::entity_t>> pushers;
	for ( const EntityRef& r : m_entities )
	{
		if ( const Pusher* p = flecs::entity( m_world, r.entity ).try_get<Pusher>() )
		{
			pushers.push_back( { p->character, r.entity } );
		}
	}
	std::sort( pushers.begin(), pushers.end() );
	std::vector<bool> placed( pushers.size(), false );
	auto capsuleOf = [&]( const PusherPlace& place, b3Vec3 at ) {
		b3BodyDef def = b3DefaultBodyDef();
		def.type = b3_kinematicBody;
		def.position = at;
		b3BodyId body = b3CreateBody( m_physicsWorld, &def );
		const float radius = float( place.radius ) / 1000.0f;
		const float halfHeight = float( place.halfHeight ) / 1000.0f;
		b3Capsule capsule = { { 0.0f, -halfHeight, 0.0f }, { 0.0f, halfHeight, 0.0f }, radius };
		b3ShapeDef shapeDef = b3DefaultShapeDef();
		shapeDef.filter.categoryBits = CatPusher;
		shapeDef.filter.maskBits = CollisionMask( CatPusher );
		b3ShapeId shape = b3CreateCapsuleShape( body, &shapeDef, &capsule );
		body.world0 = 0;
		shape.world0 = 0;
		return std::make_pair( body, shape );
	};
	for ( const PusherPlace& place : m_physicsMade.pushers )
	{
		const b3Vec3 at = { float( place.x ) / kPusherGrid, float( place.y ) / kPusherGrid, float( place.z ) / kPusherGrid };
		auto it = std::lower_bound( pushers.begin(), pushers.end(), std::make_pair( place.netId, flecs::entity_t( 0 ) ) );
		if ( it == pushers.end() || it->first != place.netId )
		{
			// Its first place: a new pusher.
			flecs::entity e = CreateEntity();
			const auto [body, shape] = capsuleOf( place, at );
			e.set<Pusher>( { body, shape, place.netId, place.radius, place.halfHeight, 1, 0 } );
			continue;
		}
		placed[size_t( it - pushers.begin() )] = true;
		flecs::entity e( m_world, it->second );
		Pusher pusher = e.get<Pusher>();
		pusher.idleTicks = 0;
		if ( pusher.radius != place.radius || pusher.halfHeight != place.halfHeight )
		{
			b3DestroyBody( inWorld( pusher.body ) );
			const auto [body, shape] = capsuleOf( place, at );
			pusher = { body, shape, place.netId, place.radius, place.halfHeight, 1, 0 };
		}
		else if ( pusher.active == 0 )
		{
			// Back where it is now, from wherever it was left: no sweep across the world between.
			b3BodyId body = inWorld( pusher.body );
			b3Body_Enable( body );
			b3Body_SetTransform( body, at, b3Quat{ { 0.0f, 0.0f, 0.0f }, 1.0f } );
			b3Body_SetLinearVelocity( body, { 0.0f, 0.0f, 0.0f } );
			pusher.active = 1;
		}
		else
		{
			// Moved there over the step: what it meets is shoved at its speed.
			b3Body_SetTargetTransform( inWorld( pusher.body ), { at, b3Quat{ { 0.0f, 0.0f, 0.0f }, 1.0f } }, dt, true );
		}
		e.set<Pusher>( pusher );
	}
	// Not given a place: out of the world, and after a while gone.
	for ( size_t i = 0; i < pushers.size(); ++i )
	{
		if ( placed[i] )
		{
			continue;
		}
		flecs::entity e( m_world, pushers[i].second );
		Pusher pusher = e.get<Pusher>();
		if ( pusher.active != 0 )
		{
			b3Body_Disable( inWorld( pusher.body ) );
			pusher.active = 0;
		}
		pusher.idleTicks += 1;
		if ( pusher.idleTicks >= kPusherIdleTicks )
		{
			DestroyEntity( e );
			continue;
		}
		e.set<Pusher>( pusher );
	}
	m_shapeLookupStale = true;
}

flecs::entity Simulation::EntityWithId( uint32_t netId )
{
	if ( flecs::entity e = FindEntity( netId ); e.is_valid() )
	{
		return e;
	}
	flecs::entity e = m_world.entity();
	e.set<NetId>( { netId } );
	auto it = std::lower_bound( m_entities.begin(), m_entities.end(), netId, []( const EntityRef& r, uint32_t id ) { return r.netId < id; } );
	m_entities.insert( it, { netId, e.id() } );
	uint32_t& next = netId >= kCharacterIdBase ? m_globals.nextCharacterId : m_globals.nextNetId;
	next = std::max( next, netId + 1 );
	m_shapeLookupStale = true;
	return e;
}

void Simulation::LeavePhysics( flecs::entity e, b3BodyId physicsBody )
{
	m_leaving.push_back( { e.get<NetId>().value, physicsBody } );
	PhysicsEvent event;
	event.type = PhysicsEventType::TakeOver;
	event.netId = e.get<NetId>().value;
	m_physicsQueue.push_back( std::move( event ) );
}

void Simulation::QueueIntoWorld( flecs::entity item, b3Vec3 grip, b3Quat rotation, b3Vec3 velocity, uint32_t owner, uint32_t lifetimeTicks,
								 b3Vec3 rest )
{
	if ( item.is_valid() == false || item.has<HeldItem>() == false )
	{
		return;
	}
	// Out of the hand at once (what the character does with its slots goes on without it); into
	// the world when the events are applied.
	HeldItem held = item.get<HeldItem>();
	held.holder = 0;
	held.socket = 0;
	held.stowed = 0;
	held.slot = kNoSlot;
	item.set<HeldItem>( held );
	m_shapeLookupStale = true;

	PhysicsEvent event;
	event.type = PhysicsEventType::IntoWorld;
	event.netId = item.get<NetId>().value;
	event.kind = held.kind;
	event.count = held.count;
	if ( HasBoard( item ) )
	{
		const Blackboard board = GetBoard( item );
		event.board.assign( board.values.begin(), board.values.end() );
	}
	event.at = { grip.x, grip.y, grip.z };
	event.turn[0] = rotation.v.x;
	event.turn[1] = rotation.v.y;
	event.turn[2] = rotation.v.z;
	event.turn[3] = rotation.s;
	event.vector = { velocity.x, velocity.y, velocity.z };
	event.owner = owner;
	event.ticks = lifetimeTicks;
	event.hitVector = { rest.x, rest.y, rest.z };
	m_physicsQueue.push_back( std::move( event ) );
}

void Simulation::ApplyPhysicsEvent( PhysicsEvent& event )
{
	const b3Vec3 at = { event.at.x, event.at.y, event.at.z };
	const b3Vec3 vector = { event.vector.x, event.vector.y, event.vector.z };
	switch ( event.type )
	{
		case PhysicsEventType::Push:
		{
			// A body's: an entity's, or a ragdoll's part's (RagdollPartId).
			flecs::entity e = FindEntity( event.netId );
			const b3BodyId body = e.is_valid() && e.has<Character>() ? b3BodyId{} : BodyById( event.netId );
			if ( b3Body_IsValid( body ) && b3Body_GetType( body ) == b3_dynamicBody )
			{
				b3Body_ApplyLinearImpulse( body, vector, at, true );
			}
			break;
		}
		case PhysicsEventType::Freeze:
		{
			// Still where it is, or let go again (at rest: it falls if nothing holds it up).
			b3BodyId body;
			if ( FreezableBody( event.netId, body ) == false )
			{
				break;
			}
			if ( event.mode == 1 && b3Body_GetType( body ) == b3_dynamicBody )
			{
				b3Body_SetLinearVelocity( body, { 0.0f, 0.0f, 0.0f } );
				b3Body_SetAngularVelocity( body, { 0.0f, 0.0f, 0.0f } );
				b3Body_SetType( body, b3_staticBody );
				TurnWelds( body );
			}
			else if ( event.mode == 0 && IsFrozen( body ) )
			{
				b3Body_SetType( body, b3_dynamicBody );
				TurnWelds( body );
				b3Body_SetAwake( body, true );
			}
			break;
		}
		case PhysicsEventType::Spin:
		{
			b3BodyId body;
			if ( FreezableBody( event.netId, body ) && b3Body_GetType( body ) == b3_dynamicBody )
			{
				b3Body_SetAngularVelocity( body, vector );
				b3Body_SetAwake( body, true );
			}
			break;
		}
		case PhysicsEventType::Place:
		case PhysicsEventType::Orient:
		{
			// Put elsewhere, or turned about its centre, at once: its speed kept (a static one has none).
			b3BodyId body;
			if ( FreezableBody( event.netId, body ) == false )
			{
				break;
			}
			const b3WorldTransform xf = b3Body_GetTransform( body );
			const b3Vec3 local = b3Body_GetLocalCenter( body ); // (a static one's: its origin)
			b3Vec3 centre = b3Add( xf.p, b3RotateVector( xf.q, local ) );
			b3Quat q = xf.q;
			if ( event.type == PhysicsEventType::Place )
			{
				centre = event.mode == 0 ? at : b3Add( centre, vector );
			}
			else
			{
				const b3Quat turn = { { event.turn[0], event.turn[1], event.turn[2] }, event.turn[3] };
				q = b3NormalizeQuat( event.mode == 0 ? turn : b3MulQuat( turn, xf.q ) );
			}
			b3Body_SetTransform( body, b3Sub( centre, b3RotateVector( q, local ) ), q );
			if ( b3Body_GetType( body ) == b3_dynamicBody )
			{
				b3Body_SetAwake( body, true );
			}
			break;
		}
		case PhysicsEventType::Scale:
		{
			flecs::entity e = FindEntity( event.netId );
			b3BodyId body;
			if ( FreezableBody( e, body ) && e.has<Shape>() && e.has<IdleBody>() == false )
			{
				ScaleBody( e, body, event.vector.x );
			}
			break;
		}
		case PhysicsEventType::Join:
		{
			b3BodyId a, b;
			if ( FreezableBody( event.netId, a ) && JoinableBody( event.owner, b ) && event.netId != event.owner )
			{
				MakeJoint( event, a, b );
			}
			break;
		}
		case PhysicsEventType::Unjoin:
		{
			// Every joint it has let go (a glued wall's welds too), the bodies it held awake; a ragdoll's
			// part keeps those to its other parts (what makes it one body).
			b3BodyId body;
			if ( FreezableBody( event.netId, body ) )
			{
				flecs::entity ragdoll;
				int part = 0;
				const RagdollBodies* own = PartOf( event.netId, ragdoll, part ) ? ragdoll.try_get<RagdollBodies>() : nullptr;
				auto ownPart = [&]( b3BodyId other ) {
					for ( int i = 0; own != nullptr && i < kRagdollParts; ++i )
					{
						if ( B3_ID_EQUALS( PartBody( *own, i ), other ) )
						{
							return true;
						}
					}
					return false;
				};
				std::vector<b3JointId> joints( size_t( b3Body_GetJointCount( body ) ) );
				joints.resize( size_t( b3Body_GetJoints( body, joints.data(), int( joints.size() ) ) ) );
				for ( b3JointId joint : joints )
				{
					if ( ownPart( b3Joint_GetBodyA( joint ) ) && ownPart( b3Joint_GetBodyB( joint ) ) )
					{
						continue;
					}
					b3DestroyJoint( joint, true );
				}
				if ( b3Body_GetType( body ) == b3_dynamicBody )
				{
					b3Body_SetAwake( body, true );
				}
			}
			break;
		}
		case PhysicsEventType::Break:
		{
			if ( flecs::entity wall = FindEntity( event.netId ); wall.is_valid() )
			{
				BreakWall( wall, at, event.vector.x, event.vector.y, event.ticks );
			}
			break;
		}
		case PhysicsEventType::IntoWorld:
		{
			flecs::entity item = EntityWithId( event.netId );
			if ( item.has<Character>() )
			{
				break; // (not an item: a follower names it otherwise)
			}
			if ( const PhysicsBody* pb = item.try_get<PhysicsBody>() )
			{
				b3DestroyBody( BodyOf( *pb ) ); // (already lying about: put where it is said to be)
			}
			HeldItem held = item.has<HeldItem>() ? item.get<HeldItem>() : HeldItem{};
			held.holder = 0;
			held.kind = event.kind;
			held.count = event.count;
			held.socket = 0;
			held.stowed = 0;
			held.slot = kNoSlot;
			item.set<HeldItem>( held );
			if ( event.board.empty() == false )
			{
				Blackboard board;
				board.values.assign( event.board.data(), event.board.size() );
				SetBoard( item, board );
			}
			const b3Quat turn = { { event.turn[0], event.turn[1], event.turn[2] }, event.turn[3] };
			PutItemInWorld( item, at, turn, vector );
			RestOn( item, BodyOf( item.get<PhysicsBody>() ), at, b3Vec3{ event.hitVector.x, event.hitVector.y, event.hitVector.z } ); // (a spawned one's)
			if ( event.owner != 0 )
			{
				item.set<Spawned>( { event.owner, m_globals.tick, event.ticks > 0 ? m_globals.tick + event.ticks : 0u } );
			}
			m_shapeLookupStale = true;
			break;
		}
		case PhysicsEventType::Remove:
		{
			if ( flecs::entity e = FindEntity( event.netId ); e.is_valid() )
			{
				DestroyWhole( e ); // (a part of several bodies' whole: all of it)
			}
			break;
		}
		case PhysicsEventType::TakeOver:
		{
			// Its physics body: the one kept aside for it (its character's is its own now), or the one
			// it still has (a simulation where nobody took it: without the characters).
			flecs::entity e = FindEntity( event.netId );
			b3BodyId body = {};
			for ( const auto& [id, kept] : m_leaving )
			{
				body = id == event.netId ? kept : body;
			}
			const PhysicsBody* pb = e.is_valid() ? e.try_get<PhysicsBody>() : nullptr;
			const bool stillHers = pb != nullptr && pb->body.world0 == 0;
			if ( b3Body_IsValid( body ) == false && stillHers )
			{
				body = BodyOf( *pb );
			}
			if ( b3Body_IsValid( body ) )
			{
				b3DestroyBody( body );
			}
			if ( stillHers )
			{
				e.remove<PhysicsBody>();
				e.remove<IdleBody>(); // (a body taken over: its controller is the characters', in a state)
				if ( e.has<HeldItem>() )
				{
					// (An item picked up: nothing of the world's left on it.)
					e.remove<Shape>();
					e.remove<Velocity>();
					e.remove<Spawned>();
				}
			}
			m_shapeLookupStale = true;
			break;
		}
		case PhysicsEventType::Enter:
		{
			flecs::entity e = EntityWithId( event.netId );
			const b3Quat turn = { { event.turn[0], event.turn[1], event.turn[2] }, event.turn[3] };
			ByteReader r( event.body.data(), event.body.size() );
			b3ShapeId first;
			b3BodyId body = BuildBody( r, m_physicsWorld, BuildAs::Dynamic, { at, turn }, vector, {}, first );
			if ( b3Body_IsValid( body ) == false )
			{
				break;
			}
			b3ShapeId shapes[64];
			const int count = b3Body_GetShapes( body, shapes, 64 );
			for ( int i = 0; i < count; ++i )
			{
				b3Filter filter = b3Shape_GetFilter( shapes[i] );
				filter.categoryBits = event.kind != 0 ? event.kind : uint64_t( CatProp );
				filter.maskBits = CollisionMask( filter.categoryBits );
				b3Shape_SetFilter( shapes[i], filter, true );
			}
			b3Body_EnableSleep( body, true );
			b3Body_Enable( body ); // (its driver may have died in it: a dead body is out of the world)
			if ( const PhysicsBody* pb = e.try_get<PhysicsBody>(); pb != nullptr && pb->body.world0 == 1 )
			{
				b3DestroyBody( BodyOf( *pb ) ); // (its character's, which it was)
			}
			e.set<PhysicsBody>( MakePhysicsBody( body, first ) );
			e.set<Transform>( { at, turn } );
			e.set<Velocity>( { vector, { 0.0f, 0.0f, 0.0f } } );
			DropController( e ); // (self-contained: a follower ran no command that let it go)
			if ( event.mode == 1 )
			{
				Spawned prop = e.has<Spawned>() ? e.get<Spawned>() : Spawned{ 0, m_globals.tick, 0 };
				prop.owner = event.owner;
				prop.despawnTick = event.ticks;
				e.set<Spawned>( prop );
			}
			else
			{
				e.remove<Spawned>();
			}
			m_shapeLookupStale = true;
			break;
		}
		case PhysicsEventType::Idle:
		{
			flecs::entity e = EntityWithId( event.netId );
			if ( const PhysicsBody* pb = e.try_get<PhysicsBody>() )
			{
				b3DestroyBody( BodyOf( *pb ) ); // (its character's, which it was)
			}
			const Shape shape{ ShapeKind::Capsule, {}, { event.hitAt.x, event.hitAt.y, 0.0f } };
			const Transform t{ at, { { event.turn[0], event.turn[1], event.turn[2] }, event.turn[3] } };
			b3ShapeId shapeId;
			b3BodyId body = CreateIdlePhysics( shape, t, vector, event.mass, shapeId );
			e.set<PhysicsBody>( MakePhysicsBody( body, shapeId ) );
			e.set<Transform>( t );
			e.set<Velocity>( { vector, { 0.0f, 0.0f, 0.0f } } );
			e.set<Shape>( shape );
			DropController( e ); // (self-contained: a follower ran no command that let it go)
			e.set<IdleBody>( { event.kind, 0 } );
			m_shapeLookupStale = true;
			break;
		}
		case PhysicsEventType::Undo:
			UndoMade( event.owner, event.mode == 1 );
			break;
		case PhysicsEventType::EntityKey:
			RunEntityMotions( int( event.kind ), event.mode == 1, event.owner );
			break;
		case PhysicsEventType::Used:
			RunEntityUsed( event.netId, event.owner );
			break;
		case PhysicsEventType::Seat:
		{
			// Who sits in a seat, and the keys they hold: what is joined to it reads them.
			const flecs::entity seat = FindEntity( event.netId );
			if ( seat.is_valid() && event.owner != 0 )
			{
				seat.set<SeatState>( { event.owner, int8_t( int( event.mode & 3 ) - 1 ), int8_t( int( ( event.mode >> 2 ) & 3 ) - 1 ),
									   uint8_t( ( event.mode >> 4 ) & 1 ), 0 } );
			}
			else if ( seat.is_valid() && seat.has<SeatState>() )
			{
				seat.remove<SeatState>();
			}
			break;
		}
		case PhysicsEventType::Spawn:
			if ( event.mode == 0 )
			{
				SpawnFromCommand( event.command );
			}
			else
			{
				SpawnFromEvent( event );
			}
			break;
		case PhysicsEventType::Ragdoll:
		{
			flecs::entity body;
			if ( event.kind == 2 )
			{
				// A toss's ragdoll, the dead player's now (M249).
				body = FindEntity( event.made );
				if ( body.is_valid() == false || body.has<Ragdoll>() == false )
				{
					break;
				}
				Ragdoll r = body.get<Ragdoll>();
				r.despawnTick = event.ticks > 0 ? m_globals.tick + event.ticks : 0;
				body.set<Ragdoll>( r );
				body.remove<Tossed>();
			}
			else
			{
				body = CreateRagdoll( event );
				if ( event.kind == 1 )
				{
					// A toss (M249): its player is down, and says which is its ragdoll.
					body.set<Tossed>( { event.netId, event.breaking.x, event.breaking.y } );
					if ( flecs::entity player = FindEntity( event.netId ); player.is_valid() && player.has<Downed>() )
					{
						Downed down = player.get<Downed>();
						down.ragdoll = body.get<NetId>().value;
						player.set<Downed>( down );
					}
				}
				event.made = body.get<NetId>().value;
			}
			// The last hit, whichever made it fall (a kill's, a toss's, a kill while down: M275): the
			// part nearest it takes it, and the joints pass it on.
			SimCommand hit;
			hit.type = CommandType::Impulse;
			hit.mode = event.mode;
			hit.a = event.hitAt;
			hit.b = event.hitVector;
			ApplyImpulse( body, hit );
			EnforceRagdollCap( event.count );
			break;
		}
	}
}

bool Simulation::JoinableBody( uint32_t id, b3BodyId& body ) const
{
	return FreezableBody( id, body ) || JoinableBody( FindEntity( id ), body );
}

bool Simulation::JoinableBody( flecs::entity who, b3BodyId& body ) const
{
	// A loose body, or a piece of the level (static: what a rope hangs from).
	if ( FreezableBody( who, body ) )
	{
		return true;
	}
	const PhysicsBody* pb = who.is_valid() && who.has<StaticGeometry>() ? who.try_get<PhysicsBody>() : nullptr;
	body = pb != nullptr ? BodyOf( *pb ) : b3BodyId{};
	return pb != nullptr && b3Body_IsValid( body ) && b3Body_GetType( body ) == b3_staticBody;
}

namespace
{
// The turn that takes +Z to `axis` (a unit vector): a hinge's frame turns about its own z.
b3Quat TurnFromZ( b3Vec3 axis )
{
	const float d = axis.z;
	if ( d < -0.9999f )
	{
		return { { 1.0f, 0.0f, 0.0f }, 0.0f }; // (half a turn about x)
	}
	return b3NormalizeQuat( { { -axis.y, axis.x, 0.0f }, 1.0f + d } );
}
} // namespace

void Simulation::MakeJoint( const PhysicsEvent& event, b3BodyId a, b3BodyId b, const TemplateJoint* wheel )
{
	// Held where its event says: a point in each body's frame (from its origin, as Box3D's frames are).
	const b3WorldTransform xa = b3Body_GetTransform( a );
	const b3WorldTransform xb = b3Body_GetTransform( b );
	const b3Vec3 la = { event.at.x, event.at.y, event.at.z };
	const b3Vec3 lb = { event.hitAt.x, event.hitAt.y, event.hitAt.z };
	const b3Vec3 wa = b3Add( xa.p, b3RotateVector( xa.q, la ) );
	const b3Vec3 wb = b3Add( xb.p, b3RotateVector( xb.q, lb ) );
	const float apart = b3Distance( wa, wb );
	const float length = event.yaw > 0.0f ? event.yaw : apart;
	b3JointId made = {};
	switch ( BodyJoint( event.mode ) )
	{
		case BodyJoint::Weld:
		{
			// As they are now: B's frame where A's is, in the world. (A static body first: Box3D's rule.)
			const bool turn = b3Body_GetType( b ) == b3_staticBody && b3Body_GetType( a ) != b3_staticBody;
			const b3BodyId first = turn ? b : a;
			const b3BodyId second = turn ? a : b;
			const b3WorldTransform xf = turn ? xb : xa;
			const b3WorldTransform xs = turn ? xa : xb;
			const b3Vec3 anchor = turn ? lb : la;
			const b3Vec3 world = b3Add( xf.p, b3RotateVector( xf.q, anchor ) );
			b3WeldJointDef def = b3DefaultWeldJointDef();
			def.base.bodyIdA = first;
			def.base.bodyIdB = second;
			def.base.localFrameA = { anchor, b3Quat_identity };
			def.base.localFrameB = { b3InvRotateVector( xs.q, b3Sub( world, xs.p ) ), b3InvMulQuat( xs.q, xf.q ) };
			made = b3CreateWeldJoint( m_physicsWorld, &def );
			break;
		}
		case BodyJoint::Rope:
		case BodyJoint::Spring:
		{
			const bool rope = BodyJoint( event.mode ) == BodyJoint::Rope;
			b3DistanceJointDef def = b3DefaultDistanceJointDef();
			def.base.bodyIdA = a;
			def.base.bodyIdB = b;
			def.base.localFrameA = { la, b3Quat_identity };
			def.base.localFrameB = { lb, b3Quat_identity };
			def.base.collideConnected = true;
			def.length = length;
			def.enableSpring = true;
			def.hertz = rope ? 0.0f : ( event.mass > 0.0f ? event.mass : 2.0f );
			def.dampingRatio = rope ? 0.0f : 0.3f;
			def.enableLimit = rope;
			def.minLength = 0.0f;
			def.maxLength = length;
			made = b3CreateDistanceJoint( m_physicsWorld, &def );
			break;
		}
		case BodyJoint::Hinge:
		case BodyJoint::Pivot:
		{
			// Their points brought together (B's to A's), turning about the axis in the world, or every way.
			const b3Vec3 axis = { event.vector.x, event.vector.y, event.vector.z };
			float size = 0.0f;
			const b3Vec3 unit = b3GetLengthAndNormalize( &size, axis );
			const b3Quat world = BodyJoint( event.mode ) == BodyJoint::Hinge && size > 0.001f ? TurnFromZ( unit ) : b3Quat_identity;
			if ( BodyJoint( event.mode ) == BodyJoint::Hinge )
			{
				b3RevoluteJointDef def = b3DefaultRevoluteJointDef();
				def.base.bodyIdA = a;
				def.base.bodyIdB = b;
				def.base.localFrameA = { la, b3InvMulQuat( xa.q, world ) };
				def.base.localFrameB = { lb, b3InvMulQuat( xb.q, world ) };
				made = b3CreateRevoluteJoint( m_physicsWorld, &def );
			}
			else
			{
				b3SphericalJointDef def = b3DefaultSphericalJointDef();
				def.base.bodyIdA = a;
				def.base.bodyIdB = b;
				def.base.localFrameA = { la, b3InvMulQuat( xa.q, world ) };
				def.base.localFrameB = { lb, b3InvMulQuat( xb.q, world ) };
				made = b3CreateSphericalJoint( m_physicsWorld, &def );
			}
			break;
		}
		case BodyJoint::Wheel:
		{
			// A the chassis, B the wheel, at B's centre: it turns about the axle (`vector`), rides along up
			// (`hitVector`, else the world's) on a spring, and steers about up (Box3D's frame: x up, z the axle).
			const TemplateJoint w = wheel != nullptr ? *wheel : TemplateJoint{};
			float size = 0.0f;
			const b3Vec3 axle = b3GetLengthAndNormalize( &size, b3Vec3{ event.vector.x, event.vector.y, event.vector.z } );
			b3Vec3 up = b3LengthSquared( b3Vec3{ event.hitVector.x, event.hitVector.y, event.hitVector.z } ) > 0.25f
							? b3Vec3{ event.hitVector.x, event.hitVector.y, event.hitVector.z }
							: b3Vec3{ 0.0f, 1.0f, 0.0f };
			up = b3Sub( up, b3MulSV( b3Dot( up, axle ), axle ) );
			float upSize = 0.0f;
			up = b3GetLengthAndNormalize( &upSize, up );
			if ( size < 0.001f || upSize < 0.001f )
			{
				break; // (an axle along up: no wheel)
			}
			const b3Matrix3 axes = { up, b3Cross( axle, up ), axle };
			const b3Quat world = b3MakeQuatFromMatrix( &axes );
			b3WheelJointDef def = b3DefaultWheelJointDef();
			def.base.bodyIdA = a;
			def.base.bodyIdB = b;
			def.base.localFrameA = { la, b3InvMulQuat( xa.q, world ) };
			def.base.localFrameB = { lb, b3InvMulQuat( xb.q, world ) };
			def.enableSuspensionSpring = w.hertz > 0.0f;
			def.suspensionHertz = w.hertz;
			def.suspensionDampingRatio = w.damping;
			def.enableSuspensionLimit = true;
			def.lowerSuspensionLimit = -w.travel;
			def.upperSuspensionLimit = w.travel;
			def.enableSteering = ( w.roles & kWheelSteers ) != 0 && w.steer > 0.0f;
			def.steeringHertz = 8.0f;
			def.steeringDampingRatio = 1.0f;
			def.maxSteeringTorque = 1.0e5f;
			def.enableSteeringLimit = def.enableSteering;
			def.lowerSteeringLimit = -w.steer;
			def.upperSteeringLimit = w.steer;
			def.targetSteeringAngle = 0.0f;
			def.enableSpinMotor = false;
			made = b3CreateWheelJoint( m_physicsWorld, &def );
			break;
		}
		case BodyJoint::NoCollide:
		{
			b3FilterJointDef def = b3DefaultFilterJointDef();
			def.base.bodyIdA = a;
			def.base.bodyIdB = b;
			made = b3CreateFilterJoint( m_physicsWorld, &def );
			break;
		}
		default:
			break;
	}
	// Who made it and when (a player's joint: its undo).
	if ( event.made != 0 && b3Joint_IsValid( made ) )
	{
		b3Joint_SetUserData( made, reinterpret_cast<void*>( uintptr_t( uint64_t( event.made ) << 32 | m_globals.tick ) ) );
	}
	for ( b3BodyId one : { a, b } )
	{
		if ( b3Body_GetType( one ) == b3_dynamicBody )
		{
			b3Body_SetAwake( one, true );
		}
	}
}

bool Simulation::AxleOf( b3BodyId body, b3JointId& out ) const
{
	// (The first hinge it has: the one it was put on.)
	const int count = b3Body_IsValid( body ) ? b3Body_GetJointCount( body ) : 0;
	std::vector<b3JointId> joints( size_t( std::max( count, 0 ) ) );
	const int got = count > 0 ? b3Body_GetJoints( body, joints.data(), count ) : 0;
	for ( int i = 0; i < got; ++i )
	{
		if ( b3Joint_GetType( joints[size_t( i )] ) == b3_revoluteJoint )
		{
			out = joints[size_t( i )];
			return true;
		}
	}
	return false;
}

void Simulation::RunEntityMotions( int key, bool down, uint32_t owner )
{
	if ( !m_motions || m_entityMotions.empty() )
	{
		return;
	}
	// (A list of its own: an ability that presses its owner's key runs this again, inside.)
	std::vector<EntityRef> run;
	for ( const EntityRef& r : m_entities )
	{
		const flecs::entity e( m_world, r.entity );
		const TemplateRef* kind = e.try_get<TemplateRef>();
		if ( kind != nullptr && kind->index < m_entityMotions.size() && m_entityMotions[kind->index].empty() == false && PhysicsSide( e ) )
		{
			run.push_back( r );
		}
	}
	// (What is joined to a seat someone sits in: DriveWheels found it, this tick.)
	// Each tick (its while abilities'): an axle's motor turns only the ticks a line drives it, so it
	// is let go of first, and turns free unless one does.
	for ( const EntityRef& r : key < 0 ? run : std::vector<EntityRef>{} )
	{
		const flecs::entity e( m_world, r.entity );
		const PhysicsBody* pb = e.try_get<PhysicsBody>();
		b3JointId axle;
		if ( pb != nullptr && AxleOf( BodyOf( *pb ), axle ) && b3RevoluteJoint_IsMotorEnabled( axle ) )
		{
			b3RevoluteJoint_EnableMotor( axle, false );
		}
	}
	for ( const EntityRef& r : run )
	{
		const flecs::entity e = FindEntity( r.netId );
		if ( e.is_valid() == false )
		{
			continue; // (one before it took it away)
		}
		const Spawned* made = e.try_get<Spawned>();
		if ( key >= 0 && ( made == nullptr || made->owner != owner ) )
		{
			continue;
		}
		for ( uint16_t index : m_entityMotions[e.get<TemplateRef>().index] )
		{
			const Motion& m = m_motions->list[index];
			const bool runs = key < 0 ? m.when == Motion::When::While
									  : ( m.when == ( down ? Motion::When::Press : Motion::When::Release ) && m.action == key );
			if ( runs && FindEntity( r.netId ).is_valid() )
			{
				RunEntityMotion( FindEntity( r.netId ), m );
			}
		}
	}
}

void Simulation::SeatEvent( uint32_t seat, uint32_t driver, int forward, int right )
{
	PhysicsEvent event;
	event.type = PhysicsEventType::Seat;
	event.netId = seat;
	event.owner = driver;
	const flecs::entity e = FindEntity( seat );
	const SeatState* state = e.is_valid() ? e.try_get<SeatState>() : nullptr;
	const int passenger = state != nullptr && state->passenger != 0 ? 1 : 0;
	event.mode = uint8_t( ( std::clamp( forward, -1, 1 ) + 1 ) | ( ( std::clamp( right, -1, 1 ) + 1 ) << 2 ) | ( passenger << 4 ) );
	m_physicsQueue.push_back( std::move( event ) );
}

void Simulation::FindDriven()
{
	// Every body joined to a seat someone sits in, by joints through loose bodies (not through the
	// level: everything welded to the world would be one contraption).
	m_driven.clear();
	std::vector<b3BodyId> stack;
	std::vector<b3JointId> joints;
	for ( const EntityRef& r : m_entities )
	{
		const flecs::entity e( m_world, r.entity );
		const SeatState* seat = e.try_get<SeatState>();
		const PhysicsBody* pb = seat != nullptr && seat->driver != 0 && seat->passenger == 0 ? e.try_get<PhysicsBody>() : nullptr;
		if ( pb == nullptr || b3Body_IsValid( BodyOf( *pb ) ) == false )
		{
			continue;
		}
		const size_t first = m_driven.size();
		stack.assign( 1, BodyOf( *pb ) );
		m_driven.push_back( { BodyOf( *pb ), r.netId } );
		while ( stack.empty() == false )
		{
			const b3BodyId body = stack.back();
			stack.pop_back();
			joints.resize( size_t( std::max( b3Body_GetJointCount( body ), 0 ) ) );
			const int count = joints.empty() ? 0 : b3Body_GetJoints( body, joints.data(), int( joints.size() ) );
			for ( int j = 0; j < count; ++j )
			{
				const b3BodyId a = b3Joint_GetBodyA( joints[size_t( j )] );
				const b3BodyId other = B3_ID_EQUALS( a, body ) ? b3Joint_GetBodyB( joints[size_t( j )] ) : a;
				const bool seen = std::any_of( m_driven.begin() + std::ptrdiff_t( first ), m_driven.end(),
											   [&]( const std::pair<b3BodyId, uint32_t>& d ) { return B3_ID_EQUALS( d.first, other ); } );
				if ( seen == false && b3Body_GetType( other ) != b3_staticBody )
				{
					m_driven.push_back( { other, r.netId } );
					stack.push_back( other );
				}
			}
		}
	}
}

void Simulation::DrivenValues( b3BodyId body, AnimGraphInputs& values ) const
{
	for ( const auto& [joined, seatId] : m_driven )
	{
		if ( B3_ID_EQUALS( joined, body ) == false )
		{
			continue;
		}
		const flecs::entity seat = FindEntity( seatId );
		const SeatState* state = seat.is_valid() ? seat.try_get<SeatState>() : nullptr;
		const PhysicsBody* pb = seat.is_valid() ? seat.try_get<PhysicsBody>() : nullptr;
		if ( state == nullptr || pb == nullptr )
		{
			return;
		}
		values.builtins[AnimExpr::Driven] = 1.0f;
		values.builtins[AnimExpr::DriveForward] = float( state->forward );
		values.builtins[AnimExpr::DriveRight] = float( state->right );
		// A wheel: turning about its +Z at w moves its centre along (+Z x up) w r, rolling; which way
		// that is along the seat's forward, and which side of the seat it is.
		const b3WorldTransform seatAt = b3Body_GetTransform( BodyOf( *pb ) );
		const b3WorldTransform at = b3Body_GetTransform( body );
		const b3Vec3 forward = b3RotateVector( seatAt.q, b3Vec3{ 0.0f, 0.0f, -1.0f } );
		const b3Vec3 up = b3RotateVector( seatAt.q, b3Vec3{ 0.0f, 1.0f, 0.0f } );
		const b3Vec3 right = b3RotateVector( seatAt.q, b3Vec3{ 1.0f, 0.0f, 0.0f } );
		const b3Vec3 axle = b3RotateVector( at.q, b3Vec3{ 0.0f, 0.0f, 1.0f } );
		const float rolls = b3Dot( b3Cross( axle, up ), forward );
		values.builtins[AnimExpr::WheelAhead] = rolls > 0.3f ? 1.0f : rolls < -0.3f ? -1.0f : 0.0f;
		values.builtins[AnimExpr::WheelSide] = b3Dot( b3Sub( at.p, seatAt.p ), right ) >= 0.0f ? 1.0f : -1.0f;
		return;
	}
}

void Simulation::SitIn( flecs::entity seat, uint32_t user, bool passenger )
{
	// On every machine its seat's side (who sits, for what is joined to it); the server sits the player
	// down, if it can sit (else the seat is let go of on its next tick).
	const SeatState* taken = seat.is_valid() ? seat.try_get<SeatState>() : nullptr;
	if ( seat.is_valid() == false || user == 0 || ( taken != nullptr && taken->driver != 0 ) )
	{
		return;
	}
	seat.set<SeatState>( { user, 0, 0, uint8_t( passenger ? 1 : 0 ), 0 } );
	const flecs::entity who = m_followsPhysics ? flecs::entity{} : FindEntity( user );
	const Character* sitter = who.is_valid() ? who.try_get<Character>() : nullptr;
	if ( sitter != nullptr && sitter->dead == 0 && sitter->seat == 0 && who.has<DrivenProp>() == false && who.has<Downed>() == false )
	{
		Character c = *sitter;
		c.seat = seat.get<NetId>().value;
		c.velocity = {};
		who.set<Character>( c );
	}
}

void Simulation::DriveWheels()
{
	// Which seats someone drives from (not a passenger's), and whether any wheel joined to it steers
	// (else A and D turn it as a tank: one side drives, the other holds back).
	FindDriven();
	std::vector<uint32_t> steering;
	for ( const EntityRef& r : m_entities )
	{
		const flecs::entity e( m_world, r.entity );
		const WheelRole* role = e.try_get<WheelRole>();
		const PhysicsBody* pb = role != nullptr && ( role->roles & kWheelSteers ) != 0 && role->steer > 0.0f ? e.try_get<PhysicsBody>() : nullptr;
		for ( const auto& [joined, seatId] : pb != nullptr ? m_driven : std::vector<std::pair<b3BodyId, uint32_t>>{} )
		{
			if ( B3_ID_EQUALS( joined, BodyOf( *pb ) ) )
			{
				steering.push_back( seatId );
			}
		}
	}
	std::vector<b3JointId> joints;
	for ( const EntityRef& r : m_entities )
	{
		const flecs::entity e( m_world, r.entity );
		const WheelRole* role = e.try_get<WheelRole>();
		const PhysicsBody* pb = role != nullptr ? e.try_get<PhysicsBody>() : nullptr;
		if ( pb == nullptr || b3Body_IsValid( BodyOf( *pb ) ) == false )
		{
			continue;
		}
		const b3BodyId body = BodyOf( *pb );
		// Its joint: a wheel joint (a car's CbWheel), else the axle it was put on.
		joints.resize( size_t( std::max( b3Body_GetJointCount( body ), 0 ) ) );
		const int count = joints.empty() ? 0 : b3Body_GetJoints( body, joints.data(), int( joints.size() ) );
		b3JointId joint = {};
		bool isWheel = false;
		for ( int j = 0; j < count && isWheel == false; ++j )
		{
			const b3JointType type = b3Joint_GetType( joints[size_t( j )] );
			if ( type == b3_wheelJoint || ( type == b3_revoluteJoint && b3Joint_IsValid( joint ) == false ) )
			{
				joint = joints[size_t( j )];
				isWheel = type == b3_wheelJoint;
			}
		}
		if ( b3Joint_IsValid( joint ) == false )
		{
			continue;
		}
		const bool isA = B3_ID_EQUALS( b3Joint_GetBodyA( joint ), body );
		// The axle, the wheel's side of the joint's frame, in the world: what a speed turns it about.
		const b3Transform frame = isA ? b3Joint_GetLocalFrameA( joint ) : b3Joint_GetLocalFrameB( joint );
		const b3Vec3 axle = b3RotateVector( b3Body_GetRotation( body ), b3RotateVector( frame.q, b3Vec3{ 0.0f, 0.0f, 1.0f } ) );
		AnimGraphInputs values;
		DrivenValues( body, values );
		const bool driven = values.builtins[AnimExpr::Driven] != 0.0f;
		const float forward = values.builtins[AnimExpr::DriveForward];
		const float right = values.builtins[AnimExpr::DriveRight];
		uint32_t seatId = 0;
		for ( const auto& [joined, seat] : m_driven )
		{
			seatId = B3_ID_EQUALS( joined, body ) ? seat : seatId;
		}
		const bool steers = std::find( steering.begin(), steering.end(), seatId ) != steering.end();
		// Which way turning it moves the car toward the seat's front, and which side of the seat it is.
		float ahead = 0.0f, side = 0.0f;
		if ( const flecs::entity seat = driven ? FindEntity( seatId ) : flecs::entity{}; seat.is_valid() && seat.has<PhysicsBody>() )
		{
			const b3WorldTransform seatAt = b3Body_GetTransform( BodyOf( seat.get<PhysicsBody>() ) );
			const b3Vec3 front = b3RotateVector( seatAt.q, b3Vec3{ 0.0f, 0.0f, -1.0f } );
			const b3Vec3 up = b3RotateVector( seatAt.q, b3Vec3{ 0.0f, 1.0f, 0.0f } );
			const b3Vec3 toRight = b3RotateVector( seatAt.q, b3Vec3{ 1.0f, 0.0f, 0.0f } );
			const float rolls = b3Dot( b3Cross( axle, up ), front );
			ahead = rolls > 0.3f ? 1.0f : rolls < -0.3f ? -1.0f : 0.0f;
			side = b3Dot( b3Sub( b3Body_GetPosition( body ), seatAt.p ), toRight ) >= 0.0f ? 1.0f : -1.0f;
		}
		// Throttle (and a tank's turn when nothing steers); held still when no key is, if it brakes.
		const float throttle = std::clamp( forward - ( steers ? 0.0f : right * side ), -1.0f, 1.0f );
		const bool drives = driven && ( role->roles & kWheelDrives ) != 0 && throttle != 0.0f;
		const bool holds = driven && ( role->roles & kWheelBrakes ) != 0 && forward == 0.0f && right == 0.0f;
		const float spin = drives ? throttle * ahead * role->topSpeed / std::max( role->radius, 0.01f ) : 0.0f;
		const bool motor = drives || holds;
		if ( isWheel )
		{
			b3WheelJoint_EnableSpinMotor( joint, motor );
			b3WheelJoint_SetSpinMotorSpeed( joint, isA ? -spin : spin );
			b3WheelJoint_SetMaxSpinTorque( joint, role->torque );
			if ( b3WheelJoint_IsSteeringEnabled( joint ) )
			{
				// Right (D) turns its front toward the seat's right: about up, the other way.
				b3WheelJoint_SetTargetSteeringAngle( joint, driven ? -right * role->steer : 0.0f );
			}
		}
		else
		{
			// (An axle's motor: B's turn relative to A's, its sign from which end the wheel is.)
			b3RevoluteJoint_EnableMotor( joint, motor );
			b3RevoluteJoint_SetMotorSpeed( joint, isA ? -spin : spin );
			b3RevoluteJoint_SetMaxMotorTorque( joint, role->torque );
		}
		if ( motor || driven )
		{
			b3Body_SetAwake( body, true );
		}
	}
}

void Simulation::RunEntityUsed( uint32_t netId, uint32_t user )
{
	const flecs::entity e = FindEntity( netId );
	// A kind's seat (a CbSeat): the user sits in it, its sheet or not.
	if ( const TemplateRef* seatKind = e.is_valid() ? e.try_get<TemplateRef>() : nullptr;
		 seatKind != nullptr && seatKind->index < m_map.templates.size() && TemplateHas( m_map.templates[seatKind->index], Fnv32( "Seat" ) ) )
	{
		SitIn( e, user, TemplateBool( m_map.templates[seatKind->index], Fnv32( "Seat" ), Fnv32( "passenger" ), false ) );
	}
	const TemplateRef* kind = e.is_valid() ? e.try_get<TemplateRef>() : nullptr;
	if ( !m_motions || kind == nullptr || kind->index >= m_entityMotions.size() )
	{
		return;
	}
	for ( uint16_t index : std::vector<uint16_t>( m_entityMotions[kind->index] ) )
	{
		const Motion& m = m_motions->list[index];
		if ( m.when == Motion::When::Used && FindEntity( netId ).is_valid() )
		{
			m_entityUser = user;
			RunEntityMotion( FindEntity( netId ), m );
			m_entityUser = 0;
		}
	}
}

void Simulation::RunEntityMotion( flecs::entity e, const Motion& m )
{
	// What its expressions read: its own fields (starting as its sheet says, the first time), the
	// game's, its curves; its speed.
	Blackboard board = HasBoard( e ) ? GetBoard( e ) : Blackboard{};
	if ( HasBoard( e ) == false )
	{
		board.values.resize( m_config.fields ); // (0s)
		for ( const auto& [field, value] : m_motions->entityStarts )
		{
			if ( field < board.values.size() )
			{
				board.values[field] = value;
			}
		}
		SetBoard( e, board );
	}
	board.values.resize( m_config.fields );
	const uint32_t netId = e.get<NetId>().value;
	AnimGraphInputs values;
	values.board = &board.values;
	values.globalBoard = &m_globalBoard;
	values.events = m_globals.modEvents;
	values.eventCount = m_globals.modEventCount;
	values.tick = m_globals.tick;
	values.hearLate = true;
	values.netId = netId;
	values.curves = &m.curves;
	values.body = &Simulation::BodyValue;
	values.bodyUser = this;
	const PhysicsBody* pb = e.try_get<PhysicsBody>();
	if ( pb == nullptr )
	{
		return;
	}
	const b3BodyId body = BodyOf( *pb );
	values.builtins[AnimExpr::Speed] = b3Length( b3Body_GetLinearVelocity( body ) );
	DrivenValues( body, values ); // (a wheel's: its seat's driver)
	if ( m.when == Motion::When::While && m.condition.Empty() == false && EvaluateAnimExpr( m.condition, values, 0.0f ) == 0.0f )
	{
		return;
	}
	const MotionStep& step = m.steps.front();
	MotionSlot slot;
	slot.guards = MotionGuardBits( step, values );
	// Its fields first (read changed by its next tick's conditions), then what it says, what it does.
	const Blackboard before = board;
	for ( const MotionStep::Change& change : step.changes )
	{
		if ( MotionGuardHolds( slot, change.guard ) && change.slot < board.values.size() )
		{
			int32_t& stored = board.values[change.slot];
			float value = change.type == BoardType::Float ? BoardToFloat( stored ) : float( stored );
			const float amount = MotionAmount( m, change.value, change.expr, values, -1.0e9f, 1.0e9f );
			value = change.op == Motion::ChangeOp::Set ? amount : change.op == Motion::ChangeOp::Add ? value + amount : value - amount;
			stored = change.type == BoardType::Float ? BoardFromFloat( value ) : int32_t( value );
		}
	}
	if ( board.values != before.values )
	{
		SetBoard( e, board );
	}
	const b3WorldTransform xf = b3Body_GetTransform( body );
	for ( const MotionStep::Emit& emit : step.emits )
	{
		if ( emit.event >= 0 && MotionGuardHolds( slot, emit.guard ) )
		{
			ModEventRecord record;
			record.type = uint16_t( emit.event );
			record.netIdA = netId;
			record.tick = m_globals.tick;
			record.point = xf.p;
			record.late = 1;
			RecordModEvent( record );
		}
	}
	// On itself: its forward is its own (-Z of its scene, as Godot's); up and a world direction the
	// world's.
	const float mass = b3Body_GetMass( body );
	for ( const MotionEffect& effect : step.effects )
	{
		if ( MotionGuardHolds( slot, effect.guard ) == false || effect.target.kind != MotionTarget::Kind::Self ||
			 ( effect.kind != MotionEffect::Kind::Force && effect.kind != MotionEffect::Kind::Impulse ) || b3Body_GetType( body ) != b3_dynamicBody )
		{
			continue;
		}
		b3Vec3 direction = effect.frame == MotionFrame::Up		? b3Vec3{ 0.0f, 1.0f, 0.0f }
						   : effect.frame == MotionFrame::World ? effect.direction
																: b3RotateVector( xf.q, b3Vec3{ 0.0f, 0.0f, -1.0f } );
		direction = MotionTurn( effect, direction );
		const float amount = MotionStrength( m, effect, values, effect.kind == MotionEffect::Kind::Force ? MotionForceLimit( effect ) : kMotionImpulseLimit );
		if ( effect.kind == MotionEffect::Kind::Force )
		{
			// Every tick it runs: an acceleration of its own mass, or newtons; none past its top speed
			// along the way it pushes (`max V`, a velocity's speed).
			const float along = b3Dot( b3Body_GetLinearVelocity( body ), direction );
			const float top = MotionAmount( m, effect.speed, effect.speedExpr, values, 0.0f, kMotionImpulseLimit );
			if ( top > 0.0f && along >= top )
			{
				continue;
			}
			const float newtons = effect.push == MotionEffect::Push::Force ? amount : amount * mass;
			b3Body_ApplyForceToCenter( body, b3MulSV( newtons, direction ), true );
		}
		else
		{
			b3Body_ApplyLinearImpulseToCenter( body, b3MulSV( amount * mass, direction ), true );
		}
	}
	// A seat's: the player who used it sits in it, if nobody does.
	for ( const MotionEffect& effect : step.effects )
	{
		if ( effect.kind == MotionEffect::Kind::Sit && MotionGuardHolds( slot, effect.guard ) )
		{
			SitIn( e, m_entityUser, false );
		}
	}
	// Its axle's motor (a wheel's): about its own +Z, relative to what it is on, at the speed its line
	// says (degrees a second), with up to its torque.
	for ( const MotionEffect& effect : step.effects )
	{
		b3JointId axle;
		if ( effect.kind != MotionEffect::Kind::Motor || MotionGuardHolds( slot, effect.guard ) == false || AxleOf( body, axle ) == false )
		{
			continue;
		}
		// (Box3D drives B's turn relative to A's about the joint's axis: its sign from which end this is and
		// which way that axis points against its +Z.)
		const bool isA = B3_ID_EQUALS( b3Joint_GetBodyA( axle ), body );
		const b3Transform frame = isA ? b3Joint_GetLocalFrameA( axle ) : b3Joint_GetLocalFrameB( axle );
		const b3Vec3 jointAxis = b3RotateVector( frame.q, b3Vec3{ 0.0f, 0.0f, 1.0f } );
		const float along = jointAxis.z >= 0.0f ? 1.0f : -1.0f;
		const float degrees = MotionAmount( m, effect.speed, effect.speedExpr, values, -36000.0f, 36000.0f );
		const float torque = MotionAmount( m, effect.strength, effect.strengthExpr, values, 0.0f, 1.0e6f );
		b3RevoluteJoint_SetMotorSpeed( axle, ( isA ? -1.0f : 1.0f ) * along * degrees * ( 3.14159265f / 180.0f ) );
		b3RevoluteJoint_SetMaxMotorTorque( axle, torque );
		b3RevoluteJoint_EnableMotor( axle, true );
		b3Body_SetAwake( body, true );
	}
	// Its owner's keys, pressed or let go of (a button): its owner's entities hear them, as they hear
	// the owner's own (never deeper than a few: a key that presses a key).
	const Spawned* made = e.try_get<Spawned>();
	static thread_local int deep = 0;
	for ( const MotionEffect& effect : step.effects )
	{
		if ( effect.kind == MotionEffect::Kind::OwnerKey && effect.known && MotionGuardHolds( slot, effect.guard ) && made != nullptr && made->owner != 0 &&
			 deep < 3 )
		{
			deep += 1;
			RunEntityMotions( int( effect.itemKind ), effect.to, made->owner );
			deep -= 1;
		}
	}
	bool remove = false;
	for ( int8_t guard : step.removes )
	{
		remove = remove || MotionGuardHolds( slot, guard );
	}
	if ( remove && FindEntity( netId ).is_valid() )
	{
		DestroyEntity( FindEntity( netId ) );
	}
}

void Simulation::UndoMade( uint32_t owner, bool all )
{
	if ( owner == 0 )
	{
		return;
	}
	struct Made
	{
		uint32_t tick = 0;
		uint32_t netId = 0; // a body's entity; 0: a joint
		b3JointId joint = {};
	};
	std::vector<Made> made;
	auto joints = [&]( b3BodyId body ) {
		std::vector<b3JointId> list( size_t( b3Body_GetJointCount( body ) ) );
		list.resize( size_t( b3Body_GetJoints( body, list.data(), int( list.size() ) ) ) );
		for ( b3JointId joint : list )
		{
			const uint64_t by = uint64_t( reinterpret_cast<uintptr_t>( b3Joint_GetUserData( joint ) ) );
			const bool seen = std::any_of( made.begin(), made.end(), [&]( const Made& m ) {
				return m.netId == 0 && m.joint.index1 == joint.index1 && m.joint.generation == joint.generation;
			} );
			if ( uint32_t( by >> 32 ) == owner && seen == false )
			{
				made.push_back( { uint32_t( by ), 0, joint } );
			}
		}
	};
	for ( const EntityRef& r : m_entities )
	{
		const flecs::entity e( m_world, r.entity );
		const Spawned* spawned = e.try_get<Spawned>();
		if ( spawned != nullptr && spawned->owner == owner && e.has<HeldItem>() == false && PhysicsSide( e ) )
		{
			made.push_back( { spawned->spawnTick, r.netId, {} } );
		}
		// (Its joints: each has a loose body for its first end, a ragdoll's part among them.)
		if ( const PhysicsBody* pb = e.try_get<PhysicsBody>(); pb != nullptr && pb->body.index1 != 0 )
		{
			joints( BodyOf( *pb ) );
		}
		if ( const RagdollBodies* rb = e.try_get<RagdollBodies>() )
		{
			for ( int part = 0; part < kRagdollParts; ++part )
			{
				const b3BodyId body = PartBody( *rb, part );
				if ( b3Body_IsValid( body ) )
				{
					joints( body );
				}
			}
		}
	}
	if ( made.empty() )
	{
		return;
	}
	// The newest: the latest tick; on one tick, a joint before a body (made after what it joins), the
	// higher NetId (made later).
	auto newer = []( const Made& a, const Made& b ) {
		if ( a.tick != b.tick )
		{
			return a.tick > b.tick;
		}
		if ( ( a.netId == 0 ) != ( b.netId == 0 ) )
		{
			return a.netId == 0;
		}
		return a.netId > b.netId || ( a.netId == 0 && a.joint.index1 > b.joint.index1 );
	};
	std::sort( made.begin(), made.end(), newer );
	const size_t count = all ? made.size() : 1;
	// Joints first (a body that goes takes its joints with it).
	for ( size_t i = 0; i < count; ++i )
	{
		if ( made[i].netId == 0 && b3Joint_IsValid( made[i].joint ) )
		{
			b3DestroyJoint( made[i].joint, true );
		}
	}
	for ( size_t i = 0; i < count; ++i )
	{
		if ( made[i].netId != 0 )
		{
			DestroyWhole( FindEntity( made[i].netId ) ); // (a whole of several bodies, all of it)
		}
	}
	m_shapeLookupStale = true;
}

void Simulation::TurnWelds( b3BodyId body )
{
	// A weld (a glued wall's) has a static body first, if it has one: Box3D's solver reads its second
	// as moving (one the other way round read past its arrays: a frozen glued piece crashed the
	// server). After a body's type changes, each of its welds whose second is static and first is not
	// is made again the other way round; one of two static bodies waits, unsolved, as Box3D keeps it.
	std::vector<b3JointId> joints( size_t( b3Body_GetJointCount( body ) ) );
	joints.resize( size_t( b3Body_GetJoints( body, joints.data(), int( joints.size() ) ) ) );
	for ( b3JointId joint : joints )
	{
		const b3BodyId a = b3Joint_GetBodyA( joint );
		const b3BodyId b = b3Joint_GetBodyB( joint );
		if ( b3Joint_GetType( joint ) != b3_weldJoint || b3Body_GetType( b ) != b3_staticBody || b3Body_GetType( a ) == b3_staticBody )
		{
			continue;
		}
		b3WeldJointDef def = b3DefaultWeldJointDef();
		def.base.bodyIdA = b;
		def.base.bodyIdB = a;
		def.base.localFrameA = b3Joint_GetLocalFrameB( joint );
		def.base.localFrameB = b3Joint_GetLocalFrameA( joint );
		def.base.forceThreshold = b3Joint_GetForceThreshold( joint );
		def.base.torqueThreshold = b3Joint_GetTorqueThreshold( joint );
		def.base.collideConnected = b3Joint_GetCollideConnected( joint );
		def.linearHertz = b3WeldJoint_GetLinearHertz( joint );
		def.linearDampingRatio = b3WeldJoint_GetLinearDampingRatio( joint );
		def.angularHertz = b3WeldJoint_GetAngularHertz( joint );
		def.angularDampingRatio = b3WeldJoint_GetAngularDampingRatio( joint );
		def.base.userData = b3Joint_GetUserData( joint ); // (who made it, kept)
		b3DestroyJoint( joint, false );
		b3CreateWeldJoint( m_physicsWorld, &def );
	}
}

void Simulation::ScaleBody( flecs::entity e, b3BodyId body, float scale )
{
	// Every shape about the body's origin, by what takes it from its size now to the one asked; its
	// mass, centre and inertia with them (a static one's are its shapes' when it is let go).
	Shape shape = e.get<Shape>();
	if ( std::isnan( scale ) )
	{
		return;
	}
	const float to = std::clamp( scale, kMinBodyScale, kMaxBodyScale );
	const float f = to / shape.scale;
	if ( f == 1.0f )
	{
		return;
	}
	b3ShapeId shapes[64];
	const int count = b3Body_GetShapes( body, shapes, 64 );
	for ( int i = 0; i < count; ++i )
	{
		switch ( b3Shape_GetType( shapes[i] ) )
		{
			case b3_sphereShape:
			{
				b3Sphere sphere = b3Shape_GetSphere( shapes[i] );
				sphere.center = b3MulSV( f, sphere.center );
				sphere.radius *= f;
				b3Shape_SetSphere( shapes[i], &sphere );
				break;
			}
			case b3_capsuleShape:
			{
				b3Capsule capsule = b3Shape_GetCapsule( shapes[i] );
				capsule.center1 = b3MulSV( f, capsule.center1 );
				capsule.center2 = b3MulSV( f, capsule.center2 );
				capsule.radius *= f;
				b3Shape_SetCapsule( shapes[i], &capsule );
				break;
			}
			case b3_hullShape:
			{
				if ( b3HullData* hull = b3CloneAndTransformHull( b3Shape_GetHull( shapes[i] ), b3Transform_identity, { f, f, f } ) )
				{
					b3Shape_SetHull( shapes[i], hull ); // (the world keeps a copy)
					b3DestroyHull( hull );
				}
				break;
			}
			default:
				break; // (a mesh, a height field: the level's)
		}
	}
	if ( b3Body_GetType( body ) == b3_dynamicBody )
	{
		const float f2 = f * f;
		const float f3 = f2 * f;
		b3MassData mass = b3Body_GetMassData( body );
		mass.mass *= f3;
		mass.center = b3MulSV( f, mass.center );
		mass.inertia.cx = b3MulSV( f3 * f2, mass.inertia.cx );
		mass.inertia.cy = b3MulSV( f3 * f2, mass.inertia.cy );
		mass.inertia.cz = b3MulSV( f3 * f2, mass.inertia.cz );
		b3Body_SetMassData( body, mass );
		b3Body_SetAwake( body, true );
	}
	shape.scale = to;
	e.set<Shape>( shape );
}

void Simulation::ApplyPhysicsEvents( const InputFrame& frame, uint8_t phase, uint16_t after )
{
	// What this point of the step applies: the frame's, following another's physics (what its own
	// characters did is not the physics world's), or what was queued since the last point. Either
	// way the queue is empty after: nothing crosses into another tick (snapshots do not hold it).
	const size_t from = m_physicsMade.physics.size();
	if ( m_followsPhysics )
	{
		for ( const PhysicsEvent& event : frame.physics )
		{
			if ( event.phase == phase && ( phase != 0 || event.after == after ) )
			{
				m_physicsMade.physics.push_back( event );
			}
		}
	}
	else
	{
		for ( PhysicsEvent& event : m_physicsQueue )
		{
			event.phase = phase;
			event.after = phase == 0 ? after : 0;
			m_physicsMade.physics.push_back( std::move( event ) );
		}
	}
	m_physicsQueue.clear();
	for ( size_t i = from; i < m_physicsMade.physics.size(); ++i )
	{
		ApplyPhysicsEvent( m_physicsMade.physics[i] );
	}
	// (An event applied may queue more: a ragdoll's hit is not one; a break is the world's own.)
	m_physicsQueue.clear();
}

uint64_t Simulation::PhysicsHash() const
{
	// Where its bodies are and how they move: what the physics decides (a body left behind keeps
	// what its character had, its slots, its fields: the characters' side's, M248).
	const int kept[] = { SnapIndex( IdOf<Transform>() ), SnapIndex( IdOf<Velocity>() ),
						 SnapIndex( IdOf<RagdollPose>() ) };
	std::vector<uint8_t> bytes;
	ecs_world_t* world = m_world.c_ptr();
	for ( const EntityRef& r : m_entities )
	{
		flecs::entity e( m_world, r.entity );
		// (In the physics world: not a driven prop, which is the characters'.)
		if ( PhysicsSide( e ) == false || e.has<Pusher>() || e.has<Character>() )
		{
			continue;
		}
		const auto* id = reinterpret_cast<const uint8_t*>( &r.netId );
		bytes.insert( bytes.end(), id, id + sizeof( r.netId ) );
		for ( size_t i = 0; i < m_snapComponents.size(); ++i )
		{
			const SnapComponent& sc = m_snapComponents[i];
			if ( std::find( std::begin( kept ), std::end( kept ), int( i ) ) == std::end( kept ) || ecs_has_id( world, r.entity, sc.id ) == false )
			{
				continue;
			}
			bytes.push_back( uint8_t( i ) );
			if ( sc.size > 0 )
			{
				const auto* p = static_cast<const uint8_t*>( ecs_get_id( world, r.entity, sc.id ) );
				bytes.insert( bytes.end(), p, p + sc.size );
			}
		}
	}
	return HashBytes( kHashSeed, bytes.data(), bytes.size() );
}

} // namespace cb
