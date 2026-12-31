#pragma once

#include <cstdio>
#include <cstdlib>

namespace cb
{
// Called by the live source's own thread immediately before presentation
// capture. Only the isolated test DLL contains this fault injector.
struct ScoreDeliveryFault
{
	bool enabled = std::getenv( "CB_SCORE_FAULT" ) != nullptr;
	uint32_t due = 0;

	void Observe( GameClient& client )
	{
		if ( !enabled || !client.Sim() || client.State() != ClientState::Playing )
		{
			return;
		}
		auto& sim = *client.Sim();
		const auto* field = client.Schema().FindField( "deathmatch.score" );
		const auto id = sim.PlayerNetId( 0 );
		if ( !id || !field )
		{
			return;
		}
		const auto* row = client.Results().Find( IntegerResult{ 0, field->slot }.Id() );
		if ( ( row ? row->value : sim.BoardValue( id, field->slot ) ) != 6 )
		{
			return;
		}
		// Allow the sixth point to render, then inject just after a 60 Hz
		// checkpoint. Leave identity, sequence and other fields alone.
		if ( !due )
		{
			due = ( client.ConfirmedTick() / 60 + 1 ) * 60 + 5;
		}
		if ( client.ConfirmedTick() < due )
		{
			return;
		}
		// Inspect the simulation copy before CaptureFrame overlays results.
		// The first victim died well before the sixth award.
		const auto* kills = client.Schema().FindField( "combat.kills" );
		const auto* deaths = client.Schema().FindField( "combat.deaths" );
		if ( kills && deaths )
		{
			std::printf( "raw counters %d %d\n", sim.BoardValue( id, kills->slot ),
						 sim.BoardValue( sim.PlayerNetId( 1 ), deaths->slot ) );
		}
		if ( row )
		{
			auto bad = *row;
			bad.value = 777;
			if ( !const_cast<IntegerResults&>( client.Results() ).Apply( { bad }, client.Schema() ) )
			{
				return;
			}
		}
		else
		{
			const auto board = sim.World().lookup( "Blackboard" );
			auto* values = static_cast<int32_t*>( ecs_get_mut_id( sim.World().c_ptr(), sim.FindEntity( id ).id(), board.id() ) );
			if ( !values )
			{
				return;
			}
			values[field->slot] = 777;
		}
		std::printf( "score fault at confirmed tick %u\n", client.ConfirmedTick() );
		enabled = false;
	}
};
} // namespace cb
