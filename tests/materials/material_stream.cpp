#include "material_stream.h"
#include "bytes.h"

#include <utility>

namespace cb::materials
{
namespace
{
enum class Tag : uint8_t { Baseline, Values, Contact, Appearance };

bool Installed( Material id )
{
	return id == Material::Steel || id == Material::Rust;
}

void Header( ByteWriter& out, Tag tag, uint32_t revision )
{
	out.Write( tag );
	out.Write( revision );
}
} // namespace

bool Rule::Valid() const
{
	return below > 0 && below <= 100 && wear > 0 && wear <= 100 && normal != worn && Installed( normal ) && Installed( worn );
}

bool Rule::Contact( Conditions& items, Id first, Id second ) const
{
	auto a = items.find( first ), b = items.find( second );
	if ( first == second || a == items.end() || b == items.end() || !Valid() )
	{
		return false;
	}
	for ( auto* value : { &a->second, &b->second } )
	{
		*value = *value > wear ? uint8_t( *value - wear ) : uint8_t( 0 );
	}
	return true;
}

Packet Publisher::Baseline( const World& world, Mode mode, const std::set<Id>& visible, RuleSource source )
{
	if ( !world.rule.Valid() || visible.size() > UINT16_MAX || m_revision == UINT32_MAX || mode > Mode::Appearance )
	{
		return {};
	}
	Looks next;
	for ( Id id : visible )
	{
		auto it = world.items.find( id );
		if ( !id || it == world.items.end() || it->second > 100 )
		{
			return {};
		}
		next.emplace( id, world.rule.Bind( it->second ) );
	}
	m_visible = std::move( next );
	m_mode = mode;
	Packet packet;
	ByteWriter out( packet );
	Header( out, Tag::Baseline, ++m_revision );
	out.Write( mode );
	if ( mode != Mode::Appearance && source == RuleSource::Inline )
	{
		out.Write( world.rule.below );
		out.Write( world.rule.wear );
		out.Write( world.rule.normal );
		out.Write( world.rule.worn );
	}
	out.Write( uint16_t( visible.size() ) );
	for ( const auto& [id, material] : m_visible )
	{
		out.Write( id );
		out.Write( mode == Mode::Appearance ? uint8_t( material ) : world.items.at( id ) );
	}
	return packet;
}

Packet Publisher::AfterContact( const World& world, Id first, Id second )
{
	if ( first == second || !world.items.contains( first ) || !world.items.contains( second ) || m_revision == UINT32_MAX )
	{
		return {};
	}
	Packet packet;
	ByteWriter out( packet );
	if ( m_mode == Mode::Shared && m_visible.contains( first ) && m_visible.contains( second ) )
	{
		Header( out, Tag::Contact, ++m_revision );
		out.Write( first );
		out.Write( second );
		return packet;
	}
	// An observer missing either input gets only its own visible results.
	// Private observers get no message, even a sequence increment, for unseen changes.
	const bool appearance = m_mode == Mode::Appearance;
	if ( second < first )
	{
		std::swap( first, second ); // Appearance updates reveal no ordering of the contact.
	}
	for ( Id id : { first, second } )
	{
		auto found = m_visible.find( id );
		if ( found == m_visible.end() )
		{
			continue;
		}
		const uint8_t value = world.items.at( id );
		const Material material = world.rule.Bind( value );
		if ( appearance && found->second == material )
		{
			continue;
		}
		if ( packet.empty() )
		{
			Header( out, appearance ? Tag::Appearance : Tag::Values, ++m_revision );
		}
		found->second = material;
		out.Write( id );
		out.Write( appearance ? uint8_t( material ) : value );
	}
	return packet;
}

Status View::Receive( const Packet& packet, const std::optional<Rule>& declared )
{
	ByteReader in( packet.data(), packet.size() );
	const auto tag = in.Read<Tag>();
	const uint32_t incoming = in.Read<uint32_t>();
	if ( !in.Ok() || !incoming || tag > Tag::Appearance )
	{
		return Status::Invalid;
	}
	if ( incoming <= revision )
	{
		return Status::Old;
	}
	if ( tag == Tag::Baseline )
	{
		// Replace everything, including the rule and any now-private values.
		View next;
		next.revision = incoming;
		next.mode = in.Read<Mode>();
		if ( next.mode > Mode::Appearance || ( next.mode == Mode::Appearance && declared ) )
		{
			return Status::Invalid;
		}
		if ( next.mode != Mode::Appearance )
		{
			next.rule = declared ? *declared : Rule{ in.Read<uint8_t>(), in.Read<uint8_t>(), in.Read<Material>(), in.Read<Material>() };
			if ( !next.rule->Valid() )
			{
				return Status::Invalid;
			}
		}
		const uint16_t count = in.Read<uint16_t>();
		if ( !in.Ok() || in.Remaining() != size_t( count ) * 5 )
		{
			return Status::Invalid;
		}
		for ( uint16_t i = 0; i < count; ++i )
		{
			const Id id = in.Read<Id>();
			const uint8_t value = in.Read<uint8_t>();
			if ( !id || next.looks.contains( id ) || ( next.rule ? value > 100 : !Installed( Material( value ) ) ) )
			{
				return Status::Invalid;
			}
			if ( next.rule )
			{
				next.known.emplace( id, value );
			}
			next.looks.emplace( id, next.rule ? next.rule->Bind( value ) : Material( value ) );
		}
		*this = std::move( next );
		return Status::Applied;
	}
	if ( !revision || incoming != revision + 1 )
	{
		return Status::Gap;
	}
	if ( tag == Tag::Contact )
	{
		const Id a = in.Read<Id>(), b = in.Read<Id>();
		if ( mode != Mode::Shared || !in.Ok() || !in.AtEnd() || !rule->Contact( known, a, b ) )
		{
			return Status::Invalid;
		}
		for ( Id id : { a, b } )
		{
			looks.at( id ) = rule->Bind( known.at( id ) );
		}
	}
	else
	{
		// At most two rows. Validate both before touching either one.
		if ( ( tag == Tag::Appearance ) != ( mode == Mode::Appearance ) || ( in.Remaining() != 5 && in.Remaining() != 10 ) )
		{
			return Status::Invalid;
		}
		std::pair<Id, uint8_t> rows[2]{};
		const size_t count = in.Remaining() / 5;
		for ( size_t i = 0; i < count; ++i )
		{
			auto& [id, value] = rows[i];
			id = in.Read<Id>();
			value = in.Read<uint8_t>();
			if ( !looks.contains( id ) || ( i && id == rows[0].first ) || ( rule ? value > 100 : !Installed( Material( value ) ) ) )
			{
				return Status::Invalid;
			}
		}
		for ( size_t i = 0; i < count; ++i )
		{
			const auto [id, value] = rows[i];
			if ( rule )
			{
				known.at( id ) = value;
			}
			looks.at( id ) = rule ? rule->Bind( value ) : Material( value );
		}
	}
	revision = incoming;
	return Status::Applied;
}
} // namespace cb::materials
