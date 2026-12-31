// Deathmatch: free-for-all rounds.
//
// A round lasts until someone reaches the kill limit or the time runs out. The best score wins, then
// everyone stands frozen through a short intermission while the winner is shown, and the next round
// starts clean: player-spawned props and bodies cleared, everyone respawned, scores back to zero.
//
// It scores off "combat.killed", which the combat mod announces; it does not know what a weapon is.
// It announces "game.round_start" in turn, which the combat mod answers with full health and the
// pistol with a full magazine. Mods cooperate through names.
//
// In teams (M276: the teams mod runs, and players have a team.id): each kill of another team's
// player is a point for the killer's team too (deathmatch.team_score_1 to _4), a fall costs its
// team the penalty, and a round ends when a team reaches deathmatch.team_kills; the team with the
// most wins it (deathmatch.winning_team; 0: a draw). deathmatch.winner is still the best player.
//
// Options (cb_server --mod-option NAME=VALUE):
//   deathmatch.kills          kill limit (10)
//   deathmatch.team_kills     a team's kill limit, in teams (25)
//   deathmatch.round_seconds  round length (300)
//   deathmatch.pause_seconds  intermission between rounds (6)
//   deathmatch.fall_penalty   points lost for falling out of the world (1)
//   deathmatch.score_results  authoritative tables and public result delivery (0)
//   deathmatch.score_shared   confirmed additions and resets, implies score_results (0)
//   deathmatch.score_atomic   group kills and deaths with scores, implies score_results (0)
//   deathmatch.score_single   use only the result copy of bound hybrid counters, implies score_atomic (0)
//   deathmatch.score_shadow   verify integer tables alongside the existing scores (0)

#include "integer_table.h"
#include "mod_api.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace
{

using namespace cb;
using namespace cb::mods;

// deathmatch.ending. The look has a line for each (hud_deathmatch.tscn, Remark): add one here, add
// its line there.
enum Ending : int32_t
{
	NoEnding = 0,
	TimeRanOut = 1, // nobody scored
	Flawless = 2, // nobody else scored
	SinglePoint = 3, // a lead of one
	ClearWin = 4,
};

constexpr int kMostTeams = 4; // (the teams mod's most)

enum Phase : int32_t
{
	Playing = 0,
	Intermission = 1,
};

// Consume membership, signed changes and resets. Only verification reads the original totals.
struct ScoreTables
{
	IntegerTable<kMaxPlayers> players;
	IntegerTable<kMostTeams> teams;
	uint64_t ticks = 0, joins = 0, leaves = 0, awards = 0, teamChanges = 0, resets = 0, errors = 0;

	bool verify;
	explicit ScoreTables( bool shadow ) : verify( shadow )
	{
		for ( int t = 0; t < kMostTeams; ++t )
		{
			if ( !teams.Insert( t ) )
			{
				Failure( "insert team", t );
			}
		}
	}
	~ScoreTables()
	{
		if ( !verify && !errors )
		{
			return;
		}
		std::fprintf( stderr, "score shadow: ticks %llu joins %llu leaves %llu awards %llu team changes %llu resets %llu errors %llu bytes %zu\n",
					  (unsigned long long)ticks, (unsigned long long)joins, (unsigned long long)leaves, (unsigned long long)awards,
					  (unsigned long long)teamChanges, (unsigned long long)resets, (unsigned long long)errors, sizeof( *this ) );
	}

	void Failure( const char* operation, int index )
	{
		if ( errors++ == 0 )
		{
			std::fprintf( stderr, "score shadow mismatch at tick %llu: %s row %d\n", (unsigned long long)ticks, operation, index );
		}
	}

	void Membership( PlayerSlot slot, bool joining, bool leaving )
	{
		if ( leaving )
		{
			++leaves;
			if ( !players.Remove( players.Current( slot ) ) )
			{
				Failure( "leave", slot );
			}
		}
		if ( joining )
		{
			++joins;
			if ( !players.Insert( slot ) )
			{
				Failure( "join", slot );
			}
		}
	}

	void ChangePlayer( PlayerSlot slot, int32_t points )
	{
		++awards;
		if ( !players.Add( players.Current( slot ), points ) )
		{
			Failure( "change player", slot );
		}
	}

	void ChangeTeam( int team, int32_t points )
	{
		++teamChanges;
		if ( !teams.Add( teams.Current( team - 1 ), points ) )
		{
			Failure( "change team", team - 1 );
		}
	}

	void Reset()
	{
		++resets;
		players.Reset();
		teams.Reset();
	}

	void Verify( const Context& ctx, const int32_t* scores, const int32_t* teamScores )
	{
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			const auto key = players.Current( i );
			const auto value = players.Read( key );
			const auto slot = PlayerSlot( i );
			// InWorld describes the old roster until this frame steps.
			const bool present = ctx.Joining( slot ) || ( ctx.InWorld( slot ) && !ctx.Leaving( slot ) );
			if ( value.has_value() != present )
			{
				Failure( "membership", i );
			}
			if ( value.value_or( 0 ) != scores[i] )
			{
				Failure( "player total", i );
			}
		}
		for ( int i = 0; i < kMostTeams; ++i )
		{
			if ( teams.Read( teams.Current( i ) ) != teamScores[i] )
			{
				Failure( "team total", i );
			}
		}
		++ticks;
	}
};

class DeathmatchMod final : public ServerMod
{
public:
	const char* Name() const override
	{
		return "deathmatch";
	}

	void Declare( Declarations& declare ) override
	{
		m_score = declare.Field( "deathmatch.score", BoardType::Int, BoardScope::Entity, true ); // (shared: the scores list)
		m_phase = declare.Field( "deathmatch.phase", BoardType::Int, BoardScope::Global );
		m_seconds = declare.Field( "deathmatch.seconds", BoardType::Int, BoardScope::Global );
		m_winner = declare.Field( "deathmatch.winner", BoardType::Int, BoardScope::Global );
		m_round = declare.Field( "deathmatch.round", BoardType::Int, BoardScope::Global );
		m_limit = declare.Field( "deathmatch.kill_limit", BoardType::Int, BoardScope::Global );
		// How the last round ended (Ending). A number: the words for it are the look's.
		m_ending = declare.Field( "deathmatch.ending", BoardType::Int, BoardScope::Global );
		m_team = declare.Field( "team.id", BoardType::Int, BoardScope::Entity, true ); // (the teams mod's)
		for ( int t = 0; t < kMostTeams; ++t )
		{
			m_teamScore[t] = declare.Field( "deathmatch.team_score_" + std::to_string( t + 1 ), BoardType::Int, BoardScope::Global );
		}
		m_winningTeam = declare.Field( "deathmatch.winning_team", BoardType::Int, BoardScope::Global );
		m_teamLimitField = declare.Field( "deathmatch.team_kill_limit", BoardType::Int, BoardScope::Global );

		const bool single = declare.Option( "deathmatch.score_single", 0 ) == 1;
		m_atomic = single || declare.Option( "deathmatch.score_atomic", 0 ) == 1;
		if ( m_atomic )
		{
			m_kills = declare.Field( "combat.kills", BoardType::Int, BoardScope::Entity, true );
			m_deaths = declare.Field( "combat.deaths", BoardType::Int, BoardScope::Entity, true );
			if ( single )
			{
				declare.PreferIntegerResult( m_kills );
				declare.PreferIntegerResult( m_deaths );
			}
		}
		m_killed = declare.Event( "combat.killed" );
		// a = the winner (0: nobody scored), value = the winning score.
		m_roundEnd = declare.Event( "deathmatch.round_end", true ); // (at the winner: everyone's banner)
		m_roundStart = declare.Event( "game.round_start", true );
	}

	void Start( Context& ctx ) override
	{
		uint32_t rate = ctx.Config().tickRate;
		m_killLimit = std::max( 1, int32_t( ctx.Option( "deathmatch.kills", 10.0 ) ) );
		m_teamLimit = std::max( 1, int32_t( ctx.Option( "deathmatch.team_kills", 25.0 ) ) );
		m_roundTicks = uint32_t( std::max( 10.0, ctx.Option( "deathmatch.round_seconds", 300.0 ) ) * rate );
		m_pauseTicks = uint32_t( std::max( 1.0, ctx.Option( "deathmatch.pause_seconds", 6.0 ) ) * rate );
		m_fallPenalty = int32_t( ctx.Option( "deathmatch.fall_penalty", 1.0 ) );
		m_benchBulk = ctx.Option( "deathmatch.bench_bulk", 0 ) == 1;
		// An invalid local operand can reject an operation while its absolute
		// bindings still apply. Keep a grouped award entirely absolute.
		m_shared = !m_atomic && ctx.Option( "deathmatch.score_shared", 0 ) == 1;
		m_results = m_atomic || m_shared || ctx.Option( "deathmatch.score_results", 0 ) == 1;
		m_shadow = ctx.Option( "deathmatch.score_shadow", 0 ) == 1;
		if ( m_results || m_shadow )
		{
			m_tables = std::make_unique<ScoreTables>( m_shadow );
		}
		m_phaseEnd = ctx.Tick() + m_roundTicks;
	}

	void Tick( Context& ctx ) override
	{
		if ( m_published == false )
		{
			m_published = true;
			if ( m_results )
			{
				for ( int t = 0; t < kMostTeams; ++t )
				{
					ctx.PublishInteger( m_teamScore[t], TeamScore( t ) ); // initial baseline has no legacy write
				}
			}
			ctx.Set( 0, m_phase, Playing );
			ctx.Set( 0, m_round, m_roundNumber );
			ctx.Set( 0, m_limit, m_killLimit );
			ctx.Set( 0, m_teamLimitField, m_teamLimit );
			ctx.Set( 0, m_winner, 0 );
		}

		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			PlayerSlot slot = PlayerSlot( i );
			if ( ctx.Joining( slot ) || ctx.Leaving( slot ) )
			{
				if ( m_tables )
				{
					m_tables->Membership( slot, ctx.Joining( slot ), ctx.Leaving( slot ) );
				}
				m_scores[i] = 0;
			}
			if ( ctx.Joining( slot ) )
			{
				PublishPlayer( ctx, slot );
				if ( m_atomic )
				{
					// Bind zeroes before any combat update can reach the HUD.
					const auto generation = m_tables->players.Current( slot ).generation;
					ctx.PublishInteger( m_kills, 0, slot, generation );
					ctx.PublishInteger( m_deaths, 0, slot, generation );
				}
				if ( m_state == Intermission )
				{
					ctx.Freeze( SlotTarget( slot ), true );
				}
			}
			// Another body (a possession): the player's score goes on its board too, and between
			// rounds it stands still like the rest.
			const uint32_t body = ctx.PlayerNetId( slot );
			if ( body != 0 && m_bodies[i] != 0 && body != m_bodies[i] && ctx.Joining( slot ) == false )
			{
				if ( m_results )
				{
					ctx.ReserveBoardWrite(); // the binding follows possession automatically
				}
				else
				{
					PublishPlayer( ctx, slot );
				}
				if ( m_state == Intermission )
				{
					ctx.Freeze( SlotTarget( slot ), true );
				}
			}
			m_bodies[i] = body;
		}

		const bool scoring = m_state == Playing && !m_benchBulk;
		if ( scoring || m_atomic )
		{
			Score( ctx, scoring );
		}
		if ( m_state == Playing )
		{
			if ( m_benchBulk && ctx.Tick() % ctx.Config().tickRate == 15 )
			{
				// Fixed-roster playback, one ten-point award per second.
				for ( PlayerSlot slot = 0; slot < kMaxPlayers; ++slot )
				{
					if ( ctx.InWorld( slot ) )
					{
						Add( ctx, slot, 0, 10 );
					}
				}
				if ( m_shared )
				{
					ctx.ShareIntegerAddPlayers( m_score, 10 );
				}
			}
			if ( LimitReached() || ctx.Tick() >= m_phaseEnd )
			{
				EndRound( ctx );
			}
		}
		else if ( ctx.Tick() >= m_phaseEnd )
		{
			StartRound( ctx );
		}

		if ( m_shadow )
		{
			m_tables->Verify( ctx, m_scores, m_teamScores );
		}
		int32_t seconds = int32_t( std::ceil( double( m_phaseEnd - std::min( m_phaseEnd, ctx.Tick() ) ) / ctx.Config().tickRate ) );
		if ( seconds != m_lastSeconds )
		{
			m_lastSeconds = seconds;
			ctx.Set( 0, m_seconds, seconds );
		}
	}

private:
	int32_t PlayerScore( int i ) const
	{
		return m_results ? m_tables->players.Read( m_tables->players.Current( i ) ).value_or( 0 ) : m_scores[i];
	}

	int32_t TeamScore( int t ) const
	{
		return m_results ? m_tables->teams.Read( m_tables->teams.Current( t ) ).value() : m_teamScores[t];
	}

	bool LimitReached() const
	{
		if ( !m_results )
		{
			return std::any_of( m_scores, m_scores + kMaxPlayers, [&]( int32_t s ) { return s >= m_killLimit; } ) ||
								std::any_of( m_teamScores, m_teamScores + kMostTeams, [&]( int32_t s ) { return s >= m_teamLimit; } );
		}
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			if ( PlayerScore( i ) >= m_killLimit )
			{
				return true;
			}
		}
		for ( int t = 0; t < kMostTeams; ++t )
		{
			if ( TeamScore( t ) >= m_teamLimit )
			{
				return true;
			}
		}
		return false;
	}

	void PublishPlayer( Context& ctx, PlayerSlot slot )
	{
		if ( m_results )
		{
			ctx.ReserveBoardWrite();
			const auto key = m_tables->players.Current( slot );
			if ( key.generation )
			{
				ctx.PublishInteger( m_score, PlayerScore( slot ), slot, key.generation );
			}
		}
		else
		{
			ctx.Set( SlotTarget( slot ), m_score, m_scores[slot] );
		}
	}

	void PublishTeam( Context& ctx, int t )
	{
		if ( m_results )
		{
			ctx.ReserveBoardWrite();
			ctx.PublishInteger( m_teamScore[t], TeamScore( t ) );
		}
		else
		{
			ctx.Set( 0, m_teamScore[t], m_teamScores[t] );
		}
	}

	// Combat wrote the counters before emitting the event. Sample the
	// committed board when consuming it, even if scoring is paused. Never
	// infer a counter from an award (falls, teams and NPCs differ).
	void PublishCounter( Context& ctx, int index, uint32_t body, FieldHandle field )
	{
		if ( index >= 0 )
		{
			const auto slot = PlayerSlot( index );
			if ( !ctx.Leaving( slot ) && !ctx.Joining( slot ) )
			{
				ctx.PublishInteger( field, ctx.Get( body, field ), slot, m_tables->players.Current( slot ).generation );
			}
		}
	}

	void Score( Context& ctx, bool scoring )
	{
		for ( const ModEventRecord& e : ctx.RecentEvents() )
		{
			if ( int( e.type ) != m_killed.index )
			{
				continue;
			}
			int killer = ctx.SlotOf( e.netIdA );
			int victim = ctx.SlotOf( e.netIdB );
			if ( m_atomic )
			{
				PublishCounter( ctx, killer, e.netIdA, m_kills );
				PublishCounter( ctx, victim, e.netIdB, m_deaths );
				if ( !scoring )
				{
					continue;
				}
			}
			const int32_t killerTeam = killer >= 0 ? ctx.Get( e.netIdA, m_team ) : 0;
			const int32_t victimTeam = victim >= 0 ? ctx.Get( e.netIdB, m_team ) : 0;
			if ( killer >= 0 && killer != victim && ( killerTeam == 0 || killerTeam != victimTeam ) )
			{
				Add( ctx, PlayerSlot( killer ), killerTeam, 1 );
			}
			else if ( e.netIdA == 0 && victim >= 0 )
			{
				Add( ctx, PlayerSlot( victim ), victimTeam, -m_fallPenalty );
			}
		}
	}

	void Add( Context& ctx, PlayerSlot slot, int32_t team, int32_t points )
	{
		// SlotOf resolved last tick's body. SlotTarget will resolve after this
		// tick's leaves and joins. Only a continuing participant gets the delta.
		if ( !ctx.Leaving( slot ) && !ctx.Joining( slot ) )
		{
			if ( m_tables )
			{
				m_tables->ChangePlayer( slot, points );
				if ( m_shared && !m_benchBulk )
				{
					ctx.ShareIntegerAdd( m_score, points, slot, m_tables->players.Current( slot ).generation );
				}
			}
			if ( !m_results || m_shadow )
			{
				m_scores[slot] += points;
			}
			PublishPlayer( ctx, slot );
		}
		// The event still counts for the team of the original body.
		AddTeam( ctx, team, points );
	}

	void AddTeam( Context& ctx, int32_t team, int32_t points )
	{
		if ( team < 1 || team > kMostTeams )
		{
			return;
		}
		if ( m_tables )
		{
			m_tables->ChangeTeam( team, points );
			if ( m_shared )
			{
				ctx.ShareIntegerAdd( m_teamScore[team - 1], points );
			}
		}
		if ( !m_results || m_shadow )
		{
			m_teamScores[team - 1] += points;
		}
		PublishTeam( ctx, team - 1 );
	}

	void EndRound( Context& ctx )
	{
		// In teams: the team with the most (0: a draw, or nobody scored).
		int32_t bestTeam = 0;
		bool draw = false;
		for ( int t = 0; t < kMostTeams; ++t )
		{
			if ( bestTeam == 0 || TeamScore( t ) > TeamScore( bestTeam - 1 ) )
			{
				bestTeam = t + 1;
				draw = false;
			}
			else if ( TeamScore( t ) == TeamScore( bestTeam - 1 ) )
			{
				draw = true;
			}
		}
		ctx.Set( 0, m_winningTeam, draw || TeamScore( bestTeam - 1 ) <= 0 ? 0 : bestTeam );

		int best = -1;
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			if ( ctx.InWorld( PlayerSlot( i ) ) && ( best < 0 || PlayerScore( i ) > PlayerScore( best ) ) )
			{
				best = i;
			}
		}
		uint32_t winner = best >= 0 && PlayerScore( best ) > 0 ? ctx.PlayerNetId( PlayerSlot( best ) ) : 0;
		ctx.Set( 0, m_winner, int32_t( winner ) );
		// How it was won: by how far the winner led whoever came second.
		int32_t second = 0;
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			if ( i != best && ctx.InWorld( PlayerSlot( i ) ) )
			{
				second = std::max( second, PlayerScore( i ) );
			}
		}
		int32_t lead = best >= 0 ? PlayerScore( best ) - second : 0;
		ctx.Set( 0, m_ending, winner == 0 ? TimeRanOut : second == 0 ? Flawless : lead <= 1 ? SinglePoint : ClearWin );
		ctx.Set( 0, m_phase, Intermission );
		ctx.Emit( m_roundEnd, winner, 0, best >= 0 ? PlayerScore( best ) : 0 );
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			if ( ctx.InWorld( PlayerSlot( i ) ) )
			{
				ctx.Freeze( SlotTarget( PlayerSlot( i ) ), true );
			}
		}
		m_state = Intermission;
		m_phaseEnd = ctx.Tick() + m_pauseTicks;
	}

	void StartRound( Context& ctx )
	{
		if ( m_tables )
		{
			m_tables->Reset();
			if ( m_shared )
			{
				ctx.ShareIntegerReset( m_score );
				for ( auto field : m_teamScore )
				{
					ctx.ShareIntegerReset( field );
				}
			}
		}
		// A clean arena: what players threw and what fell stays with the old round.
		for ( uint32_t id : ctx.SpawnedByPlayers() )
		{
			ctx.Destroy( id );
		}
		for ( uint32_t id : ctx.Ragdolls() )
		{
			ctx.Destroy( id );
		}
		for ( int t = 0; t < kMostTeams; ++t )
		{
			m_teamScores[t] = 0;
			PublishTeam( ctx, t );
		}
		ctx.Set( 0, m_winningTeam, 0 );
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			PlayerSlot slot = PlayerSlot( i );
			m_scores[i] = 0;
			if ( ctx.InWorld( slot ) )
			{
				ctx.Respawn( SlotTarget( slot ) );
				ctx.Freeze( SlotTarget( slot ), false );
				PublishPlayer( ctx, slot );
			}
		}
		m_roundNumber += 1;
		ctx.Set( 0, m_round, m_roundNumber );
		ctx.Set( 0, m_winner, 0 );
		ctx.Set( 0, m_ending, NoEnding );
		ctx.Set( 0, m_phase, Playing );
		ctx.Emit( m_roundStart, 0 );
		m_state = Playing;
		m_phaseEnd = ctx.Tick() + m_roundTicks;
	}

	bool m_atomic = false;
	FieldHandle m_kills, m_deaths;
	FieldHandle m_score;
	FieldHandle m_phase;
	FieldHandle m_seconds;
	FieldHandle m_winner;
	FieldHandle m_round;
	FieldHandle m_limit;
	FieldHandle m_ending;
	FieldHandle m_team;
	FieldHandle m_teamScore[kMostTeams];
	FieldHandle m_winningTeam;
	FieldHandle m_teamLimitField;
	EventHandle m_killed;
	EventHandle m_roundEnd;
	EventHandle m_roundStart;

	int32_t m_killLimit = 10;
	int32_t m_teamLimit = 25;
	int32_t m_teamScores[kMostTeams] = {};
	uint32_t m_roundTicks = 0;
	uint32_t m_pauseTicks = 0;
	int32_t m_fallPenalty = 1;

	Phase m_state = Playing;
	uint32_t m_phaseEnd = 0;
	int32_t m_roundNumber = 1;
	int32_t m_lastSeconds = -1;
	bool m_published = false;
	int32_t m_scores[kMaxPlayers] = {};
	bool m_benchBulk = false;
	bool m_results = false, m_shared = false, m_shadow = false;
	std::unique_ptr<ScoreTables> m_tables;
	uint32_t m_bodies[kMaxPlayers] = {}; // the body each slot drove last tick
};

} // namespace

std::unique_ptr<cb::mods::ServerMod> CreateMod_deathmatch()
{
	return std::make_unique<DeathmatchMod>();
}
