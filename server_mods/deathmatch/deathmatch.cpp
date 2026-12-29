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

// Diagnostic only. Consume membership, signed changes and resets. Only the
// comparison reads the original totals. Nothing here issues a game command.
struct ScoreShadow
{
	IntegerTable<kMaxPlayers> players;
	IntegerTable<kMostTeams> teams;
	uint64_t ticks = 0, joins = 0, leaves = 0, awards = 0, teamChanges = 0, resets = 0, errors = 0;

	ScoreShadow()
	{
		for ( int t = 0; t < kMostTeams; ++t )
		{
			if ( !teams.Insert( t ) )
			{
				Failure( "insert team", t );
			}
		}
	}
	~ScoreShadow()
	{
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
			// The mod clears the slot before consuming the previous tick's
			// kills. Keep a departing player's key until those changes have
			// been compared. A simultaneous replacement needs a fresh key now.
			const auto key = players.Current( slot );
			if ( !( joining ? players.Remove( key ) : players.Set( key, 0 ) ) )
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

	void Change( int slot, int team, int32_t points )
	{
		++awards;
		if ( !players.Add( players.Current( slot ), points ) )
		{
			Failure( "change player", slot );
		}
		if ( team >= 1 && team <= kMostTeams )
		{
			++teamChanges;
			if ( !teams.Add( teams.Current( team - 1 ), points ) )
			{
				Failure( "change team", team - 1 );
			}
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
			const bool joining = ctx.Joining( slot );
			if ( value.has_value() != ( joining || ctx.InWorld( slot ) ) )
			{
				Failure( "membership", i );
			}
			// An empty slot can retain the last award in the legacy array.
			// Compare the outgoing row once, never expose a score for an empty slot.
			if ( value && *value != scores[i] )
			{
				Failure( "player total", i );
			}
			if ( value && !joining && ctx.Leaving( slot ) && !players.Remove( key ) )
			{
				Failure( "retire", i );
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
		if ( ctx.Option( "deathmatch.score_shadow", 0 ) == 1 )
		{
			m_shadow = std::make_unique<ScoreShadow>();
		}
		m_phaseEnd = ctx.Tick() + m_roundTicks;
	}

	void Tick( Context& ctx ) override
	{
		if ( m_published == false )
		{
			m_published = true;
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
				if ( m_shadow )
				{
					m_shadow->Membership( slot, ctx.Joining( slot ), ctx.Leaving( slot ) );
				}
				m_scores[i] = 0;
			}
			if ( ctx.Joining( slot ) )
			{
				ctx.Set( SlotTarget( slot ), m_score, 0 );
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
				ctx.Set( SlotTarget( slot ), m_score, m_scores[i] );
				if ( m_state == Intermission )
				{
					ctx.Freeze( SlotTarget( slot ), true );
				}
			}
			m_bodies[i] = body;
		}

		if ( m_state == Playing )
		{
			Score( ctx );
			bool limitReached = std::any_of( m_scores, m_scores + kMaxPlayers, [&]( int32_t s ) { return s >= m_killLimit; } ) ||
								std::any_of( m_teamScores, m_teamScores + kMostTeams, [&]( int32_t s ) { return s >= m_teamLimit; } );
			if ( limitReached || ctx.Tick() >= m_phaseEnd )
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
			m_shadow->Verify( ctx, m_scores, m_teamScores );
		}
		int32_t seconds = int32_t( std::ceil( double( m_phaseEnd - std::min( m_phaseEnd, ctx.Tick() ) ) / ctx.Config().tickRate ) );
		if ( seconds != m_lastSeconds )
		{
			m_lastSeconds = seconds;
			ctx.Set( 0, m_seconds, seconds );
		}
	}

private:
	void Score( Context& ctx )
	{
		for ( const ModEventRecord& e : ctx.RecentEvents() )
		{
			if ( int( e.type ) != m_killed.index )
			{
				continue;
			}
			int killer = ctx.SlotOf( e.netIdA );
			int victim = ctx.SlotOf( e.netIdB );
			const int32_t killerTeam = killer >= 0 ? ctx.Get( e.netIdA, m_team ) : 0;
			const int32_t victimTeam = victim >= 0 ? ctx.Get( e.netIdB, m_team ) : 0;
			if ( killer >= 0 && killer != victim && ( killerTeam == 0 || killerTeam != victimTeam ) )
			{
				Add( ctx, killer, killerTeam, 1 );
			}
			else if ( e.netIdA == 0 && victim >= 0 )
			{
				Add( ctx, victim, victimTeam, -m_fallPenalty );
			}
		}
	}

	void Add( Context& ctx, int slot, int32_t team, int32_t points )
	{
		if ( m_shadow )
		{
			m_shadow->Change( slot, team, points );
		}
		m_scores[slot] += points;
		ctx.Set( SlotTarget( PlayerSlot( slot ) ), m_score, m_scores[slot] );
		AddTeam( ctx, team, points );
	}

	void AddTeam( Context& ctx, int32_t team, int32_t points )
	{
		if ( team < 1 || team > kMostTeams )
		{
			return;
		}
		m_teamScores[team - 1] += points;
		ctx.Set( 0, m_teamScore[team - 1], m_teamScores[team - 1] );
	}

	void EndRound( Context& ctx )
	{
		// In teams: the team with the most (0: a draw, or nobody scored).
		int32_t bestTeam = 0;
		bool draw = false;
		for ( int t = 0; t < kMostTeams; ++t )
		{
			if ( bestTeam == 0 || m_teamScores[t] > m_teamScores[bestTeam - 1] )
			{
				bestTeam = t + 1;
				draw = false;
			}
			else if ( m_teamScores[t] == m_teamScores[bestTeam - 1] )
			{
				draw = true;
			}
		}
		ctx.Set( 0, m_winningTeam, draw || m_teamScores[bestTeam - 1] <= 0 ? 0 : bestTeam );

		int best = -1;
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			if ( ctx.InWorld( PlayerSlot( i ) ) && ( best < 0 || m_scores[i] > m_scores[best] ) )
			{
				best = i;
			}
		}
		uint32_t winner = best >= 0 && m_scores[best] > 0 ? ctx.PlayerNetId( PlayerSlot( best ) ) : 0;
		ctx.Set( 0, m_winner, int32_t( winner ) );
		// How it was won: by how far the winner led whoever came second.
		int32_t second = 0;
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			if ( i != best && ctx.InWorld( PlayerSlot( i ) ) )
			{
				second = std::max( second, m_scores[i] );
			}
		}
		int32_t lead = best >= 0 ? m_scores[best] - second : 0;
		ctx.Set( 0, m_ending, winner == 0 ? TimeRanOut : second == 0 ? Flawless : lead <= 1 ? SinglePoint : ClearWin );
		ctx.Set( 0, m_phase, Intermission );
		ctx.Emit( m_roundEnd, winner, 0, best >= 0 ? m_scores[best] : 0 );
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
		if ( m_shadow )
		{
			m_shadow->Reset();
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
			ctx.Set( 0, m_teamScore[t], 0 );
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
				ctx.Set( SlotTarget( slot ), m_score, 0 );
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
	std::unique_ptr<ScoreShadow> m_shadow;
	uint32_t m_bodies[kMaxPlayers] = {}; // the body each slot drove last tick
};

} // namespace

std::unique_ptr<cb::mods::ServerMod> CreateMod_deathmatch()
{
	return std::make_unique<DeathmatchMod>();
}
