#include "mirror.h"

#include "scripts/scripts.h"
#include "world_lifetime.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace cb::present
{

namespace
{

constexpr float kCorrectionTime = 0.08f; // seconds for a rollback correction to fade
constexpr float kMaxCorrection = 2.0f;	 // larger corrections snap

b3Quat Nlerp( b3Quat a, b3Quat b, float t )
{
	// Shortest path.
	if ( b3DotQuat( a, b ) < 0.0f )
	{
		b = b3NegateQuat( b );
	}
	return b3NLerp( a, b, t );
}

} // namespace

void Mirror::SetItemShapes( std::vector<ItemShape> shapes )
{
	m_world.get_mut<HandGrips>().shapes = std::move( shapes );
}

bool Mirror::GripOf( uint32_t netId, anim::HandGrip& out ) const
{
	const HandGrips& grips = m_world.get<HandGrips>();
	auto it = grips.byHolder.find( netId );
	if ( it == grips.byHolder.end() )
	{
		return false;
	}
	out = it->second;
	return true;
}

void Mirror::SetCharacters( std::vector<CharacterAnim> characters, AnimGraphPacks packs )
{
	for ( CharacterAnim& c : characters )
	{
		if ( c.set && c.ragdoll == nullptr )
		{
			c.ragdoll = std::make_shared<RagdollRig>( BuildRagdollRig( *c.set ) );
		}
	}
	if ( characters.empty() || characters.front().set == nullptr )
	{
		CharacterAnim first;
		first.set = m_animSet;
		first.ragdoll = std::make_shared<RagdollRig>( BuildRagdollRig( *m_animSet ) );
		characters.insert( characters.begin(), first );
	}
	// (A character whose skeleton is missing is drawn as the first.)
	for ( CharacterAnim& c : characters )
	{
		if ( c.set == nullptr )
		{
			float feet = c.feet; // (its body is its own capsule's still)
			c = characters.front();
			c.feet = feet;
		}
	}
	m_animSet = characters.front().set;
	m_world.set<AnimLibrary>( { std::move( characters ), std::move( packs ) } );
	// Every player's evaluator is made again, of its own character's (EvaluatePlayerPose).
	m_world.each( [&]( PlayerAnim& a ) { a.evaluator.reset(); } );
}

void Mirror::SetAnimSet( std::shared_ptr<const anim::AnimSet> animSet, std::shared_ptr<const AnimGraph> graph, AnimGraphPacks packs,
						 std::vector<std::shared_ptr<const anim::PackClips>> packClips )
{
	CharacterAnim one;
	one.set = std::move( animSet );
	one.graph = std::move( graph );
	one.packClips = std::move( packClips );
	SetCharacters( { std::move( one ) }, std::move( packs ) );
}

void Mirror::SetAnimLead( const AnimLead& lead )
{
	m_world.set<AnimLead>( lead );
}

Mirror::Mirror( std::shared_ptr<const anim::AnimSet> animSet )
	: m_animSet( std::move( animSet ) )
	, m_world( CreateFlecsWorld() ) // the simulation may be creating worlds on another thread
{
	m_world.component<SimLink>();
	m_world.component<Visual>();
	m_world.component<TickPoses>();
	m_world.component<RenderPose>();
	m_world.component<PlayerAnim>();
	m_world.component<SpawnEffect>();
	m_world.component<DestroyEffect>();
	m_world.component<RagdollAnim>();
	{
		CharacterAnim first;
		first.set = m_animSet;
		first.ragdoll = std::make_shared<RagdollRig>( BuildRagdollRig( *m_animSet ) );
		m_world.set<AnimLibrary>( { { first }, {} } );
	}
	m_world.set<FrameTiming>( {} );
	m_world.set<PoseStats>( {} );
	m_world.set<PoseView>( {} );
	m_world.set<AnimLead>( {} );
	m_world.set<HandGrips>( {} );
	m_world.set_ctx( this );
	scripts::RegisterAll( m_world );

	m_world.observer<const Visual, const RenderPose>( "VisualRemoved" )
		.event( flecs::OnRemove )
		.each( []( flecs::iter& it, size_t i, const Visual& v, const RenderPose& p ) {
			auto* self = static_cast<Mirror*>( it.world().get_ctx() );
			if ( self != nullptr )
			{
				self->PushEvent( { EventType::Removed, it.entity( i ).id(), v.netId, v.kind, false, p.position } );
			}
		} );

	m_query = m_world.query<const Visual, const RenderPose>();
}

Mirror::~Mirror()
{
	m_world.set_ctx( nullptr );
	m_query = {};
	ReleaseFlecsWorld( m_world );
}

flecs::entity Mirror::CreateVisual( const FrameEntity& f, bool withEffect )
{
	Visual v;
	v.netId = f.netId;
	v.kind = f.kind;
	v.shape = f.shape;
	v.halfExtents = f.halfExtents;
	v.scale = f.scale;
	v.slot = f.slot;
	v.templateIndex = f.templateIndex;
	v.holder = f.holder;
	v.itemKind = f.itemKind;
	v.socket = f.socket;
	v.stowed = f.stowed;
	v.inUse = f.inUse;
	v.slotIndex = f.slotIndex;
	v.slotCount = f.slotCount;
	v.container = f.container;
	if ( f.kind == VisualKind::Ragdoll && f.ragdoll < m_pendingRagdolls.size() )
	{
		v.owner = m_pendingRagdolls[f.ragdoll].owner;
	}
	if ( f.kind == VisualKind::Static )
	{
		withEffect = false;
	}

	flecs::entity e = m_world.entity();
	e.set<SimLink>( { f.netId } );
	e.set<Visual>( v );
	e.set<TickPoses>( {} );
	e.set<RenderPose>( { f.transform.position, f.transform.rotation, {}, withEffect ? 0.0f : 1.0f } );
	if ( f.kind == VisualKind::Player )
	{
		// (A body nobody drives has no animation state: it stands in its rest pose.)
		e.set<PlayerAnim>( { f.anim, f.anim, f.anim, nullptr } );
	}
	if ( f.kind == VisualKind::Ragdoll )
	{
		// Starts from whatever its player was last drawn doing.
		RagdollAnim ra;
		flecs::entity owner = VisualOf( v.owner );
		if ( owner.is_valid() )
		{
			const PlayerAnim* pa = owner.try_get<PlayerAnim>();
			if ( pa != nullptr && pa->evaluator )
			{
				ra.start = pa->evaluator->Models();
				ra.hasStart = true;
			}
		}
		e.set<RagdollAnim>( std::move( ra ) );
	}
	if ( withEffect )
	{
		e.set<SpawnEffect>( {} );
	}
	m_events.push_back( { EventType::Spawned, e.id(), f.netId, f.kind, withEffect, f.transform.position } );
	return e;
}

bool Mirror::SameThing( const Visual& v, const FrameEntity& f ) const
{
	// What an entity is does not change while it lives (a held item and the same item lying about
	// are both an Item; a prop a player drives is still a Prop; a body is a Player, driven or not).
	if ( v.kind != f.kind || v.shape != f.shape || v.templateIndex != f.templateIndex )
	{
		return false;
	}
	if ( f.kind == VisualKind::Item && v.itemKind != f.itemKind )
	{
		return false;
	}
	if ( f.kind == VisualKind::Ragdoll && f.ragdoll < m_pendingRagdolls.size() && v.owner != m_pendingRagdolls[f.ragdoll].owner )
	{
		return false;
	}
	return true;
}

void Mirror::Update( const PresentationFrame& frame, float tickAlpha, float frameSeconds )
{
	m_events.clear();
	Sync( frame, tickAlpha, frameSeconds );
	m_world.set<FrameTiming>( { tickAlpha, frame.tickSeconds, frame.localNetId } );
	m_world.progress( frameSeconds );
}

void Mirror::Sync( const PresentationFrame& frame, float alpha, float frameSeconds )
{
	m_pendingRagdolls = frame.ragdolls;
	m_board = frame.board;
	bool reset = frame.resetGeneration != m_resetGeneration;
	m_resetGeneration = frame.resetGeneration;
	bool advanced = frame.tick != m_lastTick;
	m_lastTick = frame.tick;
	float decay = std::exp( -frameSeconds / kCorrectionTime );
	++m_syncStamp;
	m_localPlayer = flecs::entity();

	for ( const FrameEntity& f : frame.entities )
	{
		auto found = m_byNetId.find( f.netId );
		// A NetId comes from a counter in the simulation's state, so after a rollback the number of
		// something this client predicted (a wall's piece, a prop) can be another thing's (a ragdoll,
		// a body). The one drawn never was: it goes at once (its node is freed), and the new thing
		// gets a visual of its own. (Reusing the visual wrote a ragdoll's pose into a prop's.)
		if ( found != m_byNetId.end() )
		{
			flecs::entity old( m_world, found->second.entity );
			if ( old.is_alive() == false || SameThing( old.get<Visual>(), f ) == false )
			{
				if ( old.is_alive() )
				{
					old.destruct();
				}
				m_byNetId.erase( found );
				found = m_byNetId.end();
			}
		}
		bool created = found == m_byNetId.end();
		flecs::entity ve;
		if ( created )
		{
			ve = CreateVisual( f, reset == false );
			found = m_byNetId.emplace( f.netId, Entry{ ve.id(), 0 } ).first;
		}
		else
		{
			ve = flecs::entity( m_world, found->second.entity );
		}
		found->second.stamp = m_syncStamp;

		Visual& visual = ve.get_mut<Visual>();
		visual.isLocalPlayer = f.netId == frame.localNetId && frame.localNetId != 0;
		visual.dead = f.dead;
		visual.hasBoard = f.hasBoard;
		visual.board = f.board;
		visual.scale = f.scale;
		visual.holder = f.holder;
		visual.itemKind = f.itemKind;
		visual.socket = f.socket;
		visual.stowed = f.stowed;
		visual.inUse = f.inUse;
		visual.slotIndex = f.slotIndex;
		visual.slotCount = f.slotCount;
		visual.container = f.container;
		visual.linked = f.linked;
		visual.linkHolds = f.linkHolds;
		visual.linkMissed = f.linkMissed;
		visual.motionsOn = f.motionsOn;
		std::copy( std::begin( f.kinds ), std::end( f.kinds ), visual.kinds );
		visual.kindsInUse = f.kindsInUse;
		visual.kindCount = f.kindCount;
		visual.linkMotion = f.linkMotion;
		visual.linkEnd = f.linkEnd;
		visual.character = f.character;
		if ( visual.isLocalPlayer )
		{
			m_localPlayer = ve;
		}
		if ( visual.kind == VisualKind::Static && !created && !reset )
		{
			continue; // never moves
		}

		TickPoses& tp = ve.get_mut<TickPoses>();
		RenderPose& rp = ve.get_mut<RenderPose>();
		b3Vec3 before = rp.position;

		if ( created || reset )
		{
			tp.prevPosition = f.transform.position;
			tp.prevRotation = f.transform.rotation;
			rp.correction = {};
		}
		else if ( advanced )
		{
			tp.prevPosition = tp.position;
			tp.prevRotation = tp.rotation;
		}
		tp.position = f.transform.position;
		tp.rotation = f.transform.rotation;
		tp.velocity = f.velocity;

		b3Vec3 interpolated = b3Lerp( tp.prevPosition, tp.position, alpha );
		rp.rotation = Nlerp( tp.prevRotation, tp.rotation, alpha );

		if ( frame.rolledBack && !created && !reset )
		{
			// Whatever moved beyond normal motion this frame is a correction: fade it out.
			b3Vec3 expected = b3MulAdd( before, frameSeconds, tp.velocity );
			rp.correction = b3Sub( expected, interpolated );
			if ( b3Length( rp.correction ) > kMaxCorrection )
			{
				rp.correction = {};
			}
		}
		rp.correction = b3MulSV( decay, rp.correction );
		rp.position = b3Add( interpolated, rp.correction );

		// Footsteps are a counter in the simulation, so a renderer that skipped ticks still gets
		// one step per stride instead of one per frame. A count that went backwards means a
		// rollback or a reset, and is resynced without playing anything.
		if ( created || reset || f.stepCount < visual.stepCount )
		{
			visual.stepCount = f.stepCount;
		}
		else if ( f.stepCount > visual.stepCount )
		{
			visual.stepCount = f.stepCount;
			m_events.push_back( { EventType::Footstep, ve.id(), f.netId, visual.kind, false, rp.position } );
		}

		if ( f.kind == VisualKind::Ragdoll && f.ragdoll < frame.ragdolls.size() )
		{
			RagdollAnim& ra = ve.get_mut<RagdollAnim>();
			const FrameRagdoll& fr = frame.ragdolls[f.ragdoll];
			ra.yaw = fr.yaw;
			if ( created || reset )
			{
				std::copy( fr.parts, fr.parts + kRagdollParts, ra.previous );
			}
			else if ( advanced )
			{
				std::copy( ra.current, ra.current + kRagdollParts, ra.previous );
			}
			std::copy( fr.parts, fr.parts + kRagdollParts, ra.current );
		}

		if ( visual.kind == VisualKind::Player && ve.has<PlayerAnim>() == false )
		{
			ve.set<PlayerAnim>( { f.anim, f.anim, f.anim, nullptr } );
		}
		if ( visual.kind == VisualKind::Player && f.hasAnim == false )
		{
			// A body nobody drives (just left, or never driven): its rest pose, not its last stride.
			PlayerAnim& pa = ve.get_mut<PlayerAnim>();
			pa.previous = pa.current = pa.shown = AnimState{};
		}
		else if ( f.hasAnim && ve.has<PlayerAnim>() )
		{
			PlayerAnim& pa = ve.get_mut<PlayerAnim>();
			AnimMode oldMode = pa.current.mode;
			if ( created || reset )
			{
				pa.previous = f.anim;
			}
			else if ( advanced )
			{
				pa.previous = pa.current;
			}
			pa.current = f.anim;

			if ( !created && !reset && f.anim.mode != oldMode )
			{
				if ( f.anim.mode == AnimMode::JumpStart )
				{
					m_events.push_back( { EventType::Jumped, ve.id(), f.netId, visual.kind, false, rp.position } );
				}
				else if ( f.anim.mode == AnimMode::Land )
				{
					m_events.push_back( { EventType::Landed, ve.id(), f.netId, visual.kind, false, rp.position } );
				}
			}
		}
	}

	// Anything the frame no longer has plays its destroy effect (or vanishes on a reset).
	for ( auto it = m_byNetId.begin(); it != m_byNetId.end(); )
	{
		if ( it->second.stamp == m_syncStamp )
		{
			++it;
			continue;
		}
		flecs::entity ve( m_world, it->second.entity );
		if ( ve.is_alive() )
		{
			const Visual& v = ve.get<Visual>();
			if ( reset || v.kind == VisualKind::Static )
			{
				ve.destruct();
			}
			else
			{
				m_events.push_back( { EventType::Destroying, ve.id(), v.netId, v.kind, true, ve.get<RenderPose>().position } );
				ve.add<DestroyEffect>();
			}
		}
		it = m_byNetId.erase( it );
	}

	SyncImpacts( frame, reset );
	SyncModEvents( frame, reset );
}

// What is news is told by what an event is, not by its place in the ring (event_news.h).
void Mirror::SyncModEvents( const PresentationFrame& frame, bool reset )
{
	if ( frame.modEvents.size() < kModEventHistory )
	{
		return;
	}
	std::vector<const ModEventRecord*> said;
	for ( uint32_t at : m_modEventNews.Sync( frame.modEvents.data(), frame.modEventCount, frame.tick, reset ) )
	{
		said.push_back( &frame.modEvents[at] );
	}
	// And the server's at characters a hybrid client heard (M257), in a ring of their own.
	if ( frame.heard.empty() == false )
	{
		for ( uint32_t at : m_heardNews.Sync( frame.heard.data(), frame.heardCount, frame.tick, reset, uint32_t( frame.heard.size() ) ) )
		{
			said.push_back( &frame.heard[at] );
		}
	}
	for ( const ModEventRecord* heard : said )
	{
		const ModEventRecord& record = *heard;
		Event event;
		event.type = EventType::Mod;
		event.netId = record.netIdA;
		event.otherNetId = record.netIdB;
		event.modType = record.type;
		event.value = record.value;
		event.position = record.point;
		event.vector = record.vector;
		flecs::entity ve = VisualOf( record.netIdA );
		if ( ve.is_valid() )
		{
			event.visual = ve.id();
			event.kind = ve.get<Visual>().kind;
		}
		m_events.push_back( event );
	}
}

flecs::entity Mirror::VisualOf( uint32_t netId ) const
{
	auto found = m_byNetId.find( netId );
	if ( netId == 0 || found == m_byNetId.end() )
	{
		return flecs::entity();
	}
	flecs::entity ve( m_world, found->second.entity );
	return ve.is_alive() ? ve : flecs::entity();
}

flecs::entity Mirror::RagdollOf( uint32_t playerNetId ) const
{
	flecs::entity newest;
	uint32_t newestId = 0;
	for ( const auto& entry : m_byNetId )
	{
		flecs::entity ve( m_world, entry.second.entity );
		if ( ve.is_alive() == false )
		{
			continue;
		}
		const Visual& v = ve.get<Visual>();
		if ( v.kind == VisualKind::Ragdoll && v.owner == playerNetId && entry.first > newestId )
		{
			newest = ve;
			newestId = entry.first;
		}
	}
	return newest;
}

// Impacts are a ring in the simulation with a count that only grows, so presentation replays
// exactly what it has not seen yet. A count that went backwards is a rollback or a reset: the
// impacts behind it were already played, or belong to a world that no longer exists.
void Mirror::SyncImpacts( const PresentationFrame& frame, bool reset )
{
	if ( reset || frame.impactCount < m_impactCount )
	{
		m_impactCount = frame.impactCount;
		return;
	}
	if ( frame.impacts.size() < kImpactHistory )
	{
		return;
	}

	uint32_t missed = frame.impactCount - m_impactCount;
	uint32_t replay = std::min( missed, kImpactHistory );
	for ( uint32_t i = 0; i < replay; ++i )
	{
		// Oldest of the ones still worth playing, first.
		uint32_t index = ( frame.impactCount - replay + i ) % kImpactHistory;
		const ImpactRecord& record = frame.impacts[index];

		Event event;
		event.type = EventType::Impact;
		event.netId = record.netIdA;
		event.otherNetId = record.netIdB;
		event.strength = record.speed;
		event.position = record.point;
		auto found = m_byNetId.find( record.netIdA );
		if ( found != m_byNetId.end() )
		{
			flecs::entity ve( m_world, found->second.entity );
			if ( ve.is_alive() )
			{
				event.visual = ve.id();
				event.kind = ve.get<Visual>().kind;
			}
		}
		m_events.push_back( event );
	}
	m_impactCount = frame.impactCount;
}

bool Mirror::LocalPlayer( RenderPose& out ) const
{
	if ( m_localPlayer.is_valid() == false || m_localPlayer.is_alive() == false )
	{
		return false;
	}
	out = m_localPlayer.get<RenderPose>();
	return true;
}

uint8_t Mirror::LocalCharacter() const
{
	if ( m_localPlayer.is_valid() == false || m_localPlayer.is_alive() == false )
	{
		return 0;
	}
	return m_localPlayer.get<Visual>().character;
}

} // namespace cb::present
