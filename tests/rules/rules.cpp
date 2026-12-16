#include "server.h"

namespace cb::rules
{
namespace
{
constexpr uint8_t version = 1;
enum class Delivery : uint8_t { Absent, Results, Shared, Appearance };
} // namespace

std::vector<uint8_t> Plan::Publish() const
{
	using namespace materials;
	std::vector<uint8_t> bytes;
	bytes.reserve( 11 );
	ByteWriter w( bytes );
	w.Write( version );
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
	return bytes;
}

std::optional<Definitions> Decode( const std::vector<uint8_t>& bytes )
{
	using namespace materials;
	ByteReader in( bytes.data(), bytes.size() );
	Definitions result;
	if ( in.Read<uint8_t>() != version )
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
	if ( !in.Ok() || !in.AtEnd() || ( !result.award && !result.condition ) )
	{
		return {};
	}
	return result;
}
} // namespace cb::rules
