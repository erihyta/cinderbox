#pragma once

#include <chrono>
#include <iostream>
#include <cstdlib>
#include <fstream>
#include <thread>

namespace cb
{
// Only in cb_score_server. Use the normal combat and Deathmatch code, with
// ten known damage events and a 4.5 s gap in which no award can fix a score.
class ScoreDeliveryDriver final : public mods::ServerMod
{
public:
	const char* Name() const override { return "test_score_delivery"; }
	void Declare( mods::Declarations& d ) override { m_damage = d.Event( "combat.damage" ); }
	void Tick( mods::Context& ctx ) override
	{
		if ( ctx.Joining( 15 ) )
		{
			m_join = ctx.Tick();
		}
		if ( m_join == UINT32_MAX || m_awards == 10 )
		{
			return;
		}
		const uint32_t due = 120 + 30 * m_awards + ( m_awards >= 6 ? 240 : 0 );
		if ( ctx.Tick() - m_join == due )
		{
			++m_awards;
			ctx.Emit( m_damage, ctx.PlayerNetId( 0 ), ctx.PlayerNetId( PlayerSlot( m_awards ) ), 200 );
		}
	}

private:
	mods::EventHandle m_damage;
	uint32_t m_join = UINT32_MAX;
	uint32_t m_awards = 0;
};

// Reproduce a particular welcome tick without depending on how long
// Godot takes to load. Only used for startup diagnostics over loopback.
// Poll networking at a fixed tick during the map handshake. The main
// loop then resumes at 60 Hz just before the next simulation step.
inline std::chrono::steady_clock::time_point DeliveryStart( GameServer& server )
{
	using namespace std::chrono;
	const char* at = std::getenv( "CB_SCORE_JOIN_TICK" );
	if ( !at )
	{
		return steady_clock::now();
	}
	const int tick = std::atoi( at );
	if ( tick < 1 || tick > 120 )
	{
		std::abort();
	}
	for ( int i = 0; i < tick; ++i )
	{
		server.Update( ( i + 0.1 ) / 60.0 );
	}
	const double frozen = ( tick - 0.5 ) / 60.0;
	const auto limit = steady_clock::now() + seconds( 30 );
	auto ready = limit;
	while ( steady_clock::now() < ready )
	{
		server.Update( frozen );
		if ( server.GetStats().joins && ready == limit )
		{
			ready = steady_clock::now() + milliseconds( 100 );
		}
		std::this_thread::sleep_for( milliseconds( 1 ) );
	}
	return steady_clock::now() - duration_cast<steady_clock::duration>( duration<double>( frozen ) );
}

// Only log changed rows, after combat and authoritative integer publication.
// The client timestamps frame_post_draw against the same host clock.
inline void TraceScoreDelivery( GameServer& server )
{
	using namespace std::chrono;
	const auto us = duration_cast<microseconds>( system_clock::now().time_since_epoch() ).count();
	const auto& schema = server.Schema();
	const auto* score = schema.FindField( "deathmatch.score" );
	const auto* kills = schema.FindField( "combat.kills" );
	const auto* deaths = schema.FindField( "combat.deaths" );
	if ( !score || !kills || !deaths )
	{
		return;
	}
	// Godot launches --host-local servers without capturing stdout.
	static std::ofstream file;
	static const char* path = std::getenv( "CB_SCORE_TRACE_PATH" );
	if ( path && !file.is_open() )
	{
		file.open( path );
	}
	auto& out = file.is_open() ? static_cast<std::ostream&>( file ) : std::cout;
	// Two samples bracket all ten awards and the quiet-period repair.
	// Use lifetime transport counters (not reset by the server status line).
	static uint32_t joined = 0;
	if ( !joined && server.Sim().PlayerNetId( 15 ) )
	{
		joined = server.Tick();
	}
	if ( joined && ( server.Tick() == joined + 60 || server.Tick() == joined + 720 ) )
	{
		const auto& stats = server.GetStats();
		out << "window," << server.Tick() << ',' << stats.bytesSent << ',' << stats.bytesReceived << ','
			<< stats.resultBaselineBytes + stats.resultPatchBytes << ',' << server.Results().Rows().size() << ','
			<< stats.resultRequestBytes << ',' << stats.resultPatchesSent << std::endl;
	}
	static std::array<std::array<int, 3>, 16> previous{};
	for ( PlayerSlot slot = 0; slot < 16; ++slot )
	{
		auto& sim = server.Sim();
		const auto body = sim.PlayerNetId( slot );
		if ( !body )
		{
			continue;
		}
		const auto* row = server.Results().Find( IntegerResult{ slot, score->slot }.Id() );
		const std::array<int, 3> values = { row ? row->value : sim.BoardValue( body, score->slot ),
										   sim.BoardValue( body, kills->slot ), sim.BoardValue( body, deaths->slot ) };
		if ( previous[slot] != values )
		{
			previous[slot] = values;
			out << "authority," << us << ',' << server.Tick() << ',' << unsigned( slot ) << ','
				<< values[0] << ',' << values[1] << ',' << values[2] << std::endl;
		}
	}
}
} // namespace cb
