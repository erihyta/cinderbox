#include "schedule.h"
#include "util.h"

#include <algorithm>

namespace cb::rules
{
namespace
{
bool ValidName( std::string_view name )
{
	return !name.empty() && name.size() <= 32 && name.find_first_not_of(
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_" ) == std::string_view::npos;
}

void PutName( ByteWriter& out, const std::string& name )
{
	out.Write( uint8_t( name.size() ) );
	out.WriteBytes( name.data(), name.size() );
}

std::string GetName( ByteReader& in )
{
	const size_t size = in.Read<uint8_t>();
	const uint8_t* data = in.Take( size );
	return data ? std::string( reinterpret_cast<const char*>( data ), size ) : std::string{};
}

int32_t Operand( const State& state, const Term& t )
{
	return t.source == literal ? t.value : state.values[t.source];
}

// Ordinary jobs share a pre-state. Graph stages see preceding stages, but
// each stage still reads atomically. Callers use a disposable cursor.
Result Apply( const Program& program, State& state, uint32_t tick, std::string_view event )
{
	State next = state;
	next.tick = tick;
	uint32_t written = 0;
	for ( const Job& job : program.jobs )
	{
		if ( event.empty() ? ( !job.period || tick % job.period ) : job.event != event )
		{
			continue;
		}
		const auto holds = [&]( const Term& t ) {
			const int32_t a = state.values[t.field], b = Operand( state, t );
			return t.op == Op::Equal ? a == b : t.op == Op::Less ? a < b : a >= b;
		};
		if ( !std::all_of( job.guards.begin(), job.guards.end(), holds ) )
		{
			continue;
		}
		for ( const Term& t : job.writes )
		{
			const uint32_t bit = uint32_t( 1 ) << t.field;
			if ( written & bit )
			{
				return Result::Conflict;
			}
			written |= bit;
			const int64_t a = state.values[t.field], b = Operand( state, t );
			const int64_t value = t.op == Op::Set ? b : t.op == Op::Add ? a + b : a - b;
			const auto& field = program.fields[t.field];
			if ( value < field.low || value > field.high )
			{
				return Result::Range;
			}
			next.values[t.field] = int32_t( value );
		}
		if ( program.copies )
		{
			state = next;
			written = 0;
		}
	}
	state = next;
	return Result::Applied;
}
} // namespace

std::optional<uint8_t> Program::Find( std::string_view name ) const
{
	for ( size_t i = 0; i < fields.size(); ++i )
	{
		if ( fields[i].name == name )
		{
			return uint8_t( i );
		}
	}
	return {};
}

std::string Program::Finalize()
{
	if ( copies > 65535 || ( copies != 0 ) != ( interval != 0 ) )
	{
		return "invalid graph size or interval";
	}
	m_counters = copies ? UINT32_MAX : 0;
	if ( fields.empty() || fields.size() > maxFields || jobs.empty() || jobs.size() > maxJobs )
	{
		return "a program requires 1-32 fields and 1-16 jobs";
	}
	for ( size_t i = 0; i < fields.size(); ++i )
	{
		const auto& f = fields[i];
		if ( copies ? !ValidName( f.node ) : !f.node.empty() )
		{
			return "invalid node name";
		}
		if ( !ValidName( f.name ) || Find( f.name ) != i )
		{
			return "invalid or duplicate integer name '" + f.name + "'";
		}
		if ( f.initial < f.low || f.initial > f.high )
		{
			return "invalid initial value or bounds for '" + f.name + "'";
		}
	}
	for ( const Job& job : jobs )
	{
		if ( copies && job.period && job.period != interval )
		{
			return "graph stages require one interval";
		}
		if ( job.period ? !job.event.empty() : !ValidName( job.event ) )
		{
			return "expected a positive period or a named event";
		}
		if ( job.guards.size() > maxTerms || job.writes.empty() || job.writes.size() > maxTerms )
		{
			return "expected at most 8 guards and 1-8 changes";
		}
		uint32_t written = 0;
		for ( const auto* list : { &job.guards, &job.writes } )
		{
			for ( const auto& t : *list )
			{
				if ( t.field >= fields.size() || ( t.source != literal && t.source >= fields.size() ) ||
					 t.op > Op::Subtract || ( t.op < Op::Set ) != ( list == &job.guards ) )
				{
					return "invalid operation or field reference";
				}
				// Only unread, add-only, nonnegative accumulators
				// can differ between two otherwise identical cycles.
				if ( t.source != literal )
				{
					m_counters &= ~( uint32_t( 1 ) << t.source );
				}
				if ( t.op != Op::Add || ( t.source == literal ? t.value : fields[t.source].low ) < 0 )
				{
					m_counters &= ~( uint32_t( 1 ) << t.field );
				}
				if ( list == &job.writes )
				{
					const uint32_t bit = uint32_t( 1 ) << t.field;
					if ( written & bit )
					{
						return "duplicate write to '" + fields[t.field].name + "'";
					}
					written |= bit;
				}
			}
		}
	}
	// Fingerprint the canonical definition once. A snapshot with the same
	// field count but a different schedule cannot seed a compatible replay.
	std::vector<uint8_t> bytes;
	ByteWriter writer( bytes );
	Write( writer );
	m_identity = HashBytes( kHashSeed, bytes.data(), bytes.size() );
	m_linear = -1;
	if ( copies )
	{
		return {};
	}
	for ( size_t i = 0; i < jobs.size(); ++i )
	{
		const Job& job = jobs[i];
		if ( !job.period )
		{
			continue;
		}
		if ( m_linear >= 0 || job.writes.size() != 1 )
		{
			m_linear = -1;
			break;
		}
		const Term& write = job.writes.front();
		if ( write.op != Op::Add || write.source != literal || write.value <= 0 )
		{
			break;
		}
		// Only a strict upper bound may read the changing field. Other
		// predicates must stay constant between confirmed events.
		if ( std::any_of( job.guards.begin(), job.guards.end(), [&]( const Term& t ) {
				 return t.source == write.field || ( t.field == write.field && t.op != Op::Less );
			 } ) )
		{
			break;
		}
		m_linear = int( i );
	}
	return {};
}

State Program::Initial() const
{
	State state;
	for ( size_t i = 0; i < fields.size(); ++i )
	{
		state.values[i] = fields[i].initial;
	}
	return state;
}

Result Program::Advance( State& state, uint32_t through ) const
{
	if ( through < state.tick )
	{
		return Result::Old;
	}
	State cursor = state;
	size_t remaining = 4096;
	while ( cursor.tick < through )
	{
		uint64_t due = uint64_t( through ) + 1;
		for ( const auto& job : jobs )
		{
			if ( job.period )
			{
				due = std::min( due, uint64_t( cursor.tick ) + job.period - cursor.tick % job.period );
			}
		}
		if ( due > through )
		{
			break;
		}
		if ( !remaining )
		{
			return Result::Budget;
		}
		--remaining;
		const Result result = Apply( *this, cursor, uint32_t( due ), {} );
		if ( result != Result::Applied )
		{
			return result;
		}
	}
	cursor.tick = through;
	state = cursor;
	return Result::Applied;
}

// Brent's cycle search keeps a single previous boundary. All stages
// share one period and cannot read time. A repeated control state thus
// proves that each counter will gain exactly the same delta again.
Result Program::CalculateGraph( State& state, uint32_t through, uint32_t* skipped ) const
{
	State cursor = state, anchor = state;
	uint32_t remaining = through / interval - state.tick / interval;
	uint32_t span = 1, distance = 0, work = 0, saved = 0;
	while ( remaining )
	{
		if ( ++work > 4096 )
		{
			return Result::Budget;
		}
		const uint32_t due = ( cursor.tick / interval + 1 ) * interval;
		const auto result = Apply( *this, cursor, due, {} );
		if ( result != Result::Applied )
		{
			return result;
		}
		--remaining;
		++distance;
		bool same = true;
		for ( size_t i = 0; i < fields.size(); ++i )
		{
			if ( !( m_counters & ( 1u << i ) ) && cursor.values[i] != anchor.values[i] )
			{
				same = false;
				break;
			}
		}
		if ( same && remaining >= distance )
		{
			const auto repeats = remaining / distance;
			for ( size_t i = 0; i < fields.size(); ++i )
			{
				const int64_t delta = int64_t( cursor.values[i] ) - anchor.values[i];
				const int64_t room = int64_t( fields[i].high ) - cursor.values[i];
				if ( delta > room / repeats )
				{
					return Result::Range;
				}
				cursor.values[i] = int32_t( cursor.values[i] + delta * repeats );
			}
			const uint32_t jump = repeats * distance;
			cursor.tick += jump * interval;
			remaining -= jump;
			saved += jump;
			span = distance;
		}
		if ( distance == span )
		{
			anchor = cursor;
			span *= 2;
			distance = 0;
		}
	}
	cursor.tick = through;
	state = cursor;
	if ( skipped )
	{
		*skipped = saved;
	}
	return Result::Applied;
}

Result Program::Calculate( State& state, uint32_t through, uint32_t* skipped ) const
{
	if ( !CanCalculate() )
	{
		return Result::Invalid;
	}
	if ( through < state.tick )
	{
		return Result::Old;
	}
	if ( copies )
	{
		return CalculateGraph( state, through, skipped );
	}
	const auto& job = jobs[size_t( m_linear )];
	const auto& write = job.writes.front();
	const int64_t start = state.values[write.field];
	int64_t count = through / job.period - state.tick / job.period;
	for ( const Term& guard : job.guards )
	{
		const int64_t left = state.values[guard.field], right = Operand( state, guard );
		if ( guard.field == write.field )
		{
			// The guard reads the value before each increment, including
			// the last one when the stride doesn't divide the remaining room.
			count = std::min( count, left >= right ? int64_t( 0 ) : 1 + ( right - left - 1 ) / write.value );
		}
		else if ( !( guard.op == Op::Equal ? left == right : guard.op == Op::Less ? left < right : left >= right ) )
		{
			count = 0;
		}
	}
	const int64_t value = start + count * write.value;
	if ( value > fields[write.field].high )
	{
		return Result::Range;
	}
	state.values[write.field] = int32_t( value );
	state.tick = through;
	return Result::Applied;
}

Result Program::Event( State& state, uint32_t tick, uint32_t sequence, std::string_view name ) const
{
	if ( !sequence || name.empty() || std::none_of( jobs.begin(), jobs.end(), [&]( const Job& j ) { return j.event == name; } ) )
	{
		return Result::Invalid;
	}
	if ( sequence <= state.sequence )
	{
		return Result::Old;
	}
	// A previously unseen event from an earlier tick needs repair. It
	// cannot be dismissed as a duplicate or applied to the current values.
	if ( sequence != state.sequence + 1 || tick < state.tick )
	{
		return Result::Gap;
	}
	State next = state;
	Result result = Advance( next, tick );
	if ( result == Result::Applied )
	{
		result = Apply( *this, next, tick, name );
		if ( result == Result::Applied )
		{
			next.sequence = sequence;
			state = next;
		}
	}
	return result;
}

void Program::Write( ByteWriter& out ) const
{
	if ( copies )
	{
		out.Write( copies );
		out.Write( interval );
	}
	out.Write( uint8_t( fields.size() ) );
	for ( const auto& f : fields )
	{
		PutName( out, f.name );
		out.Write( f.initial );
		out.Write( f.low );
		out.Write( f.high );
		if ( copies )
		{
			PutName( out, f.node );
		}
	}
	out.Write( uint8_t( jobs.size() ) );
	for ( const auto& job : jobs )
	{
		out.Write( job.period );
		if ( !job.period )
		{
			PutName( out, job.event );
		}
		for ( const auto* list : { &job.guards, &job.writes } )
		{
			out.Write( uint8_t( list->size() ) );
			for ( const auto& t : *list )
			{
				out.Write( t.op );
				out.Write( t.field );
				out.Write( t.source );
				if ( t.source == literal )
				{
					out.Write( t.value );
				}
			}
		}
	}
}

std::optional<Program> Program::Read( ByteReader& in, bool graph )
{
	Program program;
	if ( graph )
	{
		program.copies = in.Read<uint32_t>();
		program.interval = in.Read<uint32_t>();
		if ( !program.copies || !program.interval )
		{
			return {};
		}
	}
	const auto count = in.Read<uint8_t>();
	if ( !count || count > maxFields )
	{
		return {};
	}
	for ( size_t i = 0; i < count; ++i )
	{
		program.fields.push_back( { GetName( in ), in.Read<int32_t>(), in.Read<int32_t>(), in.Read<int32_t>(),
									graph ? GetName( in ) : std::string{} } );
	}
	const auto jobs = in.Read<uint8_t>();
	if ( !jobs || jobs > maxJobs )
	{
		return {};
	}
	for ( size_t i = 0; i < jobs; ++i )
	{
		Job& job = program.jobs.emplace_back();
		job.period = in.Read<uint32_t>();
		if ( !job.period )
		{
			job.event = GetName( in );
		}
		for ( auto* list : { &job.guards, &job.writes } )
		{
			const auto terms = in.Read<uint8_t>();
			if ( terms > maxTerms )
			{
				return {};
			}
			for ( size_t k = 0; k < terms; ++k )
			{
				Term t{ in.Read<Op>(), in.Read<uint8_t>(), in.Read<uint8_t>() };
				if ( t.source == literal )
				{
					t.value = in.Read<int32_t>();
				}
				list->push_back( t );
			}
		}
	}
	if ( !in.Ok() || !program.Finalize().empty() )
	{
		return {};
	}
	return program;
}

std::vector<uint8_t> Program::Snapshot( const State& state ) const
{
	std::vector<uint8_t> bytes;
	bytes.reserve( 16 + fields.size() * 4 );
	ByteWriter out( bytes );
	out.Write( m_identity );
	out.Write( state.tick );
	out.Write( state.sequence );
	for ( size_t i = 0; i < fields.size(); ++i )
	{
		out.Write( state.values[i] );
	}
	return bytes;
}

std::optional<State> Program::Restore( const std::vector<uint8_t>& bytes ) const
{
	ByteReader in( bytes.data(), bytes.size() );
	if ( in.Read<uint64_t>() != m_identity )
	{
		return {};
	}
	State state;
	state.tick = in.Read<uint32_t>();
	state.sequence = in.Read<uint32_t>();
	for ( size_t i = 0; i < fields.size(); ++i )
	{
		const auto value = in.Read<int32_t>();
		if ( value < fields[i].low || value > fields[i].high )
		{
			return {};
		}
		state.values[i] = value;
	}
	if ( !in.Ok() || !in.AtEnd() )
	{
		return {};
	}
	return state;
}
} // namespace cb::rules
