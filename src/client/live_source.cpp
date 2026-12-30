#include "live_source.h"

#include <algorithm>

#include "capture.h"
#include "fingerprint.h"
#include "simulation.h"
#ifdef CB_SCORE_DELIVERY
#include "score_delivery_peer.h"
#endif

#include <chrono>

namespace cb
{

LiveSource::LiveSource( const ClientOptions& options )
	: m_options( options )
{
	StartThread();
}

LiveSource::~LiveSource()
{
	StopThread();
}

void LiveSource::SetInput( const PlayerInput& input )
{
	std::lock_guard<std::mutex> lock( m_inputMutex );
	m_input = input;
	m_latchedButtons |= uint8_t( input.buttons & BtnJump );
	m_latchedActions |= input.actions;
	m_pointerX += input.pointerX;
	m_pointerY += input.pointerY;
	m_wheel += input.wheel;
}

void LiveSource::SendText( const std::string& channel, const std::string& text )
{
	std::lock_guard<std::mutex> lock( m_inputMutex );
	if ( m_toSend.size() < 8 )
	{
		m_toSend.push_back( { channel, text } );
	}
}

void LiveSource::Fill( GameClient& client, uint64_t fingerprint )
{
	present::ViewFrame& f = Building();
	const GameClient::Stats& s = client.GetStats();
	f.state = ToString( client.State() );
	f.alphaAtPublish = client.TickAlpha();
	f.rate = client.State() == ClientState::Playing ? 1.0f : 0.0f;
	f.hasWorld = false;
	f.confirmedTick = 0;
	if ( f.mapHash != client.MapHash() )
	{
		f.mapHash = client.MapHash();
		f.mapName = client.Map().name;
		m_level.SetLevel( client.Map(), client.MapHash() );
		f.templateNames.clear();
		f.templateVisuals.clear();
		for ( const EntityTemplate& t : client.Map().templates )
		{
			f.templateNames.push_back( t.name );
			f.templateVisuals.push_back( TemplateLookName( t ) );
		}
	}
	if ( f.schemaGeneration != client.SchemaGeneration() )
	{
		f.schemaGeneration = client.SchemaGeneration();
		f.schema = client.Schema();
	}
	f.privates = client.Privates();
	if ( f.textCount != client.TextCount() )
	{
		f.textCount = client.TextCount();
		f.texts.clear();
		for ( const net::MsgText& t : client.Texts() )
		{
			f.texts.push_back( { t.channel, t.from, t.text } );
		}
	}
	if ( f.rowsGeneration != client.RowsGeneration() )
	{
		f.rowsGeneration = client.RowsGeneration();
		f.rows = client.PublishedRows();
	}
	if ( f.namesGeneration != client.NamesGeneration() )
	{
		f.namesGeneration = client.NamesGeneration();
		f.names = client.Names();
	}

	// Either network model's session: what the viewer is shown is the predicted world either way.
	RollbackSession::Stats rollback;
	uint32_t confirmedTick = 0;
	uint32_t rollbackWindow = 0;
	if ( Simulation* simulation = client.Sim() )
	{
		Simulation& sim = *simulation;
		present::CaptureFrame( sim, f.frame, &client.Results() );
		const InputFrame* last = client.LastSimulatedFrame();
		f.frame.hasInputs = last != nullptr;
		if ( last != nullptr )
		{
			f.frame.inputs = last->inputs;
		}
		f.frame.resetGeneration = client.ResetGeneration();
		f.frame.localNetId = sim.Globals().playerNetIds[client.Slot()];
		// (Its HUD's, and what it takes of the mouse and the wheel. A hybrid client's own character is
		// ahead of the physics, and its motions' ticks with it.)
		f.localClock = sim.EntityMotionClock( f.frame.localNetId, client.Hybrid() != nullptr ? client.Hybrid()->PredictedTick() : 0 );
		if ( RollbackSession* session = client.Session() )
		{
			rollback = session->GetStats();
			rollbackWindow = session->MaxRollback();
		}
		else if ( HybridSession* hybrid = client.Hybrid() )
		{
			// The server's events at characters it heard (M257), and its own character's as predicted
			// (M297.1: its shot, on the tick of the press).
			f.frame.heardCount = hybrid->ShownCount();
			f.frame.heard.assign( hybrid->ShownEvents(), hybrid->ShownEvents() + HybridSession::kHeardHistory );
			// The own throws, drawn at once (M249): a new one alone until the server's copy comes, then
			// that one carried forward to where the prediction is, handed over in a moment.
			hybrid->OwnLaunches( m_launches );
			for ( const HybridSession::DrawnLaunch& d : m_launches )
			{
				if ( d.server == false )
				{
					present::FrameEntity item;
					item.netId = d.netId;
					item.kind = present::VisualKind::Item;
					item.transform = d.grip;
					item.velocity = d.velocity;
					item.itemKind = d.kind;
					f.frame.entities.push_back( item );
					continue;
				}
				for ( present::FrameEntity& e : f.frame.entities )
				{
					if ( e.netId == d.netId )
					{
						const b3Vec3 forward = b3Add( e.transform.position, d.forward );
						e.transform.position = b3Lerp( d.grip.position, forward, d.handedOver );
						break;
					}
				}
			}
			// (A state taken is the hybrid's rollback: its own character the server's again, its
			// inputs run again.)
			rollback.rollbacks = hybrid->GetStats().states;
			rollback.lastRollbackDepth = hybrid->GetStats().lastDepth;
			rollback.resimulatedTicks = hybrid->GetStats().resimulatedTicks;
			rollbackWindow = client.GetStats().rollbackWindow;
		}
		confirmedTick = client.ConfirmedTick();
		f.confirmedTick = confirmedTick;
		f.hasWorld = true;
	}
	// The local player's motions, for the debug HUD (F1): what is on, and why a start was refused.
	std::string motions;
	if ( Simulation* sim = client.Sim() )
	{
		motions = sim->DescribeMotions( client.Slot() );
	}

	f.stats.clear();
	f.stats.push_back( { "reject_reason", client.RejectReason() } );
	f.stats.push_back( { "net_model", std::string( net::ToString( client.Model() ) ) } );
	f.stats.push_back( { "tick", int64_t( client.CurrentTick() ) } );
	f.stats.push_back( { "confirmed_tick", int64_t( confirmedTick ) } );
	f.stats.push_back( { "rollback_window", int64_t( rollbackWindow ) } );
	f.stats.push_back( { "rtt_ms", int64_t( s.rttMs ) } );
	// The uplink (M261): of the input packets, how many in a thousand the server counts lost, and
	// in how many packets each input goes.
	f.stats.push_back( { "input_loss_permille", int64_t( s.lossPerMille ) } );
	f.stats.push_back( { "input_repeats", int64_t( s.inputRepeats ) } );
	f.stats.push_back( { "clock_error", s.tickError } );
	f.stats.push_back( { "rate_scale", s.rateScale } );
	f.stats.push_back( { "rollbacks", int64_t( rollback.rollbacks ) } );
	f.stats.push_back( { "last_rollback_depth", int64_t( rollback.lastRollbackDepth ) } );
	f.stats.push_back( { "resimulated_ticks", int64_t( rollback.resimulatedTicks ) } );
	f.stats.push_back( { "stalled_seconds", s.stalledSeconds } );
	f.stats.push_back( { "checksums_verified", int64_t( s.checksumsVerified ) } );
	f.stats.push_back( { "desyncs", int64_t( s.desyncs ) } );
	f.stats.push_back( { "result_checks", int64_t( s.resultChecks ) } );
	f.stats.push_back( { "result_mismatches", int64_t( s.resultMismatches ) } );
	f.stats.push_back( { "result_repairs", int64_t( s.resultRepairs ) } );
	f.stats.push_back( { "result_operations", int64_t( s.resultOperations ) } );
	f.stats.push_back( { "operation_failures", int64_t( s.operationFailures ) } );
	f.stats.push_back( { "welcomes", int64_t( s.welcomes ) } );
	f.stats.push_back( { "connect_failures", int64_t( s.connectFailures ) } );
	f.stats.push_back( { "client_work_ms", s.simMsLastFrame } );
	// M259: the simulation's thread, in all: the hybrid's physics, the others placed (and their
	// animation run), the own one predicted; and this source's own work (the frames it fills).
	if ( const HybridSession* hybrid = client.Hybrid() )
	{
		const HybridSession::Stats& h = hybrid->GetStats();
		f.stats.push_back( { "hybrid_physics_ms", double( h.physicsNs ) / 1e6 } );
		f.stats.push_back( { "hybrid_apply_ms", double( h.applyNs ) / 1e6 } );
		f.stats.push_back( { "hybrid_predict_ms", double( h.predictNs ) / 1e6 } );
		f.stats.push_back( { "hybrid_states", int64_t( h.states ) } );
		f.stats.push_back( { "hybrid_physics_ticks", int64_t( h.physicsSteps ) } );
	}
	f.stats.push_back( { "source_fill_ms", m_fillMs } );
	f.stats.push_back( { "source_fills", int64_t( m_fills ) } );
	f.stats.push_back( { "kbit_down_total", double( s.bytesReceived ) * 8.0 / 1000.0 } );
	f.stats.push_back( { "fingerprint", FingerprintText( fingerprint ) } );
	f.stats.push_back( { "fp_environment_ok", FpEnvironmentOk() } );
	f.stats.push_back( { "motions", motions } );
}

void LiveSource::Run()
{
	// Computed here first, under the simulation's FP environment; the server compares it.
	uint64_t fingerprint = BuildFingerprint();

	GameClient client;
	client.Start( m_options, present::ViewClock() );

#ifdef CB_SCORE_DELIVERY
	ScoreDeliveryFault fault;
#endif
	uint32_t lastTick = UINT32_MAX;
	uint64_t lastReset = UINT64_MAX;
	uint64_t lastFailures = 0;
	ClientState lastState = ClientState::Idle;
	bool published = false;
	while ( Stopping() == false )
	{
		client.Update( present::ViewClock(), [this]( uint32_t ) {
			std::lock_guard<std::mutex> lock( m_inputMutex );
			PlayerInput in = m_input;
			in.buttons |= m_latchedButtons;
			in.actions |= m_latchedActions;
			m_latchedButtons = 0;
			m_latchedActions = 0;
			in.pointerX = int16_t( std::clamp( m_pointerX, -32767, 32767 ) );
			in.pointerY = int16_t( std::clamp( m_pointerY, -32767, 32767 ) );
			in.wheel = int8_t( std::clamp( m_wheel, -127, 127 ) );
			m_pointerX = m_pointerY = m_wheel = 0;
			return in;
		} );

		std::vector<std::pair<std::string, std::string>> toSend;
		{
			std::lock_guard<std::mutex> lock( m_inputMutex );
			toSend.swap( m_toSend );
		}
		for ( const auto& [channel, text] : toSend )
		{
			client.SendText( channel, text );
		}

		uint32_t tick = client.CurrentTick();
		bool rolledBack = client.GetStats().rolledBackLastFrame;
		bool changed = published == false || tick != lastTick || rolledBack || client.ResetGeneration() != lastReset ||
					   client.TextCount() != Building().textCount || client.RowsGeneration() != Building().rowsGeneration ||
					   client.State() != lastState || client.GetStats().connectFailures != lastFailures;
		if ( changed )
		{
			const auto fillFrom = std::chrono::steady_clock::now();
#ifdef CB_SCORE_DELIVERY
			fault.Observe( client );
#endif
			Fill( client, fingerprint );
			Publish( rolledBack );
			m_fillMs += std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - fillFrom ).count();
			m_fills += 1;
			published = true;
			lastTick = tick;
			lastReset = client.ResetGeneration();
			lastFailures = client.GetStats().connectFailures;
			lastState = client.State();
		}

		std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
	}
}

} // namespace cb
