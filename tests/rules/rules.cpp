#include "server.h"

namespace cb::rules
{
namespace
{
constexpr uint8_t original = 1, withForce = 2, withProgram = 3, withGraph = 4;
enum class Delivery : uint8_t { Absent, Results, Shared, Appearance };
} // namespace

std::vector<uint8_t> Plan::Publish() const
{
	using namespace materials;
	std::vector<uint8_t> bytes;
	bytes.reserve( force ? 19 : 11 );
	ByteWriter w( bytes );
	w.Write( program ? ( program->copies ? withGraph : withProgram ) : force ? withForce : original );
	w.Write( !award ? Delivery::Absent : *award == score_test::Kind::Award ? Delivery::Shared : Delivery::Results );
	if ( award == score_test::Kind::Award )
	{
		w.Write( points );
	}
	w.Write( !condition ? Delivery::Absent : *condition == Mode::Shared ? Delivery::Shared :
			 *condition == Mode::Results ? Delivery::Results : Delivery::Appearance );
	if ( condition && *condition != Mode::Appearance )
	{
		w.Write( binding.below );
		w.Write( binding.wear );
		w.Write( binding.normal );
		w.Write( binding.worn );
	}
	if ( program )
	{
		w.Write( uint8_t( force.has_value() ) );
		program->Write( w );
	}
	if ( force )
	{
		w.Write( force->entity );
		w.Write( force->key );
		w.Write( force->axis );
		w.Write( force->acceleration );
	}
	return bytes;
}

std::optional<Definitions> Decode( const std::vector<uint8_t>& bytes )
{
	using namespace materials;
	ByteReader in( bytes.data(), bytes.size() );
	Definitions result;
	const uint8_t version = in.Read<uint8_t>();
	if ( version < original || version > withGraph )
	{
		return {};
	}
	switch ( in.Read<Delivery>() )
	{
		case Delivery::Absent: break;
		case Delivery::Results: result.award = score_test::Kind::Totals; break;
		case Delivery::Shared:
			result.award = score_test::Kind::Award;
			result.points = in.Read<uint32_t>();
			if ( !result.points )
			{
				return {};
			}
			break;
		default: return {};
	}
	const auto delivery = in.Read<Delivery>();
	switch ( delivery )
	{
		case Delivery::Absent: break;
		case Delivery::Appearance: result.condition = Mode::Appearance; break;
		case Delivery::Results:
		case Delivery::Shared:
			result.condition = delivery == Delivery::Shared ? Mode::Shared : Mode::Results;
			result.binding = Rule{ in.Read<uint8_t>(), in.Read<uint8_t>(), in.Read<Material>(), in.Read<Material>() };
			if ( !result.binding->Valid() )
			{
				return {};
			}
			break;
		default: return {};
	}
	bool hasForce = version == withForce;
	if ( version >= withProgram )
	{
		const auto flag = in.Read<uint8_t>();
		if ( flag > 1 )
		{
			return {};
		}
		hasForce = flag == 1;
		result.program = Program::Read( in, version == withGraph );
		if ( !result.program )
		{
			return {};
		}
	}
	if ( hasForce )
	{
		result.force = HeldForce{ in.Read<uint32_t>(), in.Read<uint8_t>(), in.Read<HeldForce::Axis>(), in.Read<uint16_t>() };
		if ( !result.force->Valid() )
		{
			return {};
		}
	}
	if ( !in.Ok() || !in.AtEnd() || ( !result.award && !result.condition && !result.force && !result.program ) )
	{
		return {};
	}
	return result;
}
} // namespace cb::rules
