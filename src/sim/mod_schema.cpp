#include "mod_schema.h"
#include "move_params.h"

#include "map.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cb
{

namespace
{

constexpr uint32_t kSchemaMagic = 0x4942434Du; // 'MCBI': 18 a list of characters, each its state machine and capsule; 17 an item its slot's key uses; 16 an item kind's own key, no slot keys; 15 intents a mod declares; 14 stacks; 13 an item thrown fast (a bullet); 12 an item's time is up; 11 an item's hand; 10 an item's own fields' defaults; 2 packages, 3 the character, 4 layers and stances, 5 the
												// character's state machine, 6 item kinds and sockets, 7 animation packs,
												// 8 item shapes, 9 slots' keys

void PutU8( std::vector<uint8_t>& out, uint8_t v )
{
	out.push_back( v );
}

void PutU16( std::vector<uint8_t>& out, uint16_t v )
{
	out.push_back( uint8_t( v ) );
	out.push_back( uint8_t( v >> 8 ) );
}

void PutF32( std::vector<uint8_t>& out, float v )
{
	uint32_t bits;
	std::memcpy( &bits, &v, 4 );
	for ( int i = 0; i < 4; ++i )
	{
		out.push_back( uint8_t( bits >> ( 8 * i ) ) );
	}
}

void PutString( std::vector<uint8_t>& out, const std::string& s )
{
	size_t n = std::min( s.size(), kMaxSchemaName );
	out.push_back( uint8_t( n ) );
	out.insert( out.end(), s.begin(), s.begin() + std::ptrdiff_t( n ) );
}

void PutText( std::vector<uint8_t>& out, const std::string& s )
{
	uint32_t n = uint32_t( std::min( s.size(), kMaxSchemaText ) );
	for ( int i = 0; i < 4; ++i )
	{
		out.push_back( uint8_t( n >> ( 8 * i ) ) );
	}
	out.insert( out.end(), s.begin(), s.begin() + std::ptrdiff_t( n ) );
}

struct Reader
{
	const uint8_t* data;
	size_t size;
	size_t at = 0;
	bool ok = true;

	uint8_t U8()
	{
		if ( at + 1 > size )
		{
			ok = false;
			return 0;
		}
		return data[at++];
	}

	float F32()
	{
		uint32_t bits = 0;
		for ( int i = 0; i < 4; ++i )
		{
			bits |= uint32_t( U8() ) << ( 8 * i );
		}
		float v;
		std::memcpy( &v, &bits, 4 );
		return v;
	}

	uint16_t U16()
	{
		uint16_t low = U8();
		return uint16_t( low | ( uint16_t( U8() ) << 8 ) );
	}

	std::string String()
	{
		uint8_t n = U8();
		if ( n > kMaxSchemaName || at + n > size )
		{
			ok = false;
			return {};
		}
		std::string s( reinterpret_cast<const char*>( data + at ), n );
		at += n;
		return s;
	}

	std::string Text()
	{
		uint32_t n = 0;
		for ( int i = 0; i < 4; ++i )
		{
			n |= uint32_t( U8() ) << ( 8 * i );
		}
		if ( ok == false || n > kMaxSchemaText || at + n > size )
		{
			ok = false;
			return {};
		}
		std::string s( reinterpret_cast<const char*>( data + at ), n );
		at += n;
		return s;
	}
};

} // namespace

int ModSchema::FieldCount( BoardScope scope ) const
{
	int count = 0;
	for ( const BoardField& f : fields )
	{
		if ( f.scope == scope )
		{
			count = std::max( count, int( f.slot ) + 1 );
		}
	}
	return count;
}

const BoardField* ModSchema::FindField( const std::string& name ) const
{
	for ( const BoardField& f : fields )
	{
		if ( f.name == name )
		{
			return &f;
		}
	}
	return nullptr;
}

int ModSchema::FindLayer( const std::string& name ) const
{
	for ( size_t i = 0; i < layers.size(); ++i )
	{
		if ( layers[i] == name )
		{
			return int( i );
		}
	}
	return -1;
}

int ModSchema::FindStatus( const std::string& name ) const
{
	for ( size_t i = 0; i < statuses.size(); ++i )
	{
		if ( statuses[i] == name )
		{
			return int( i );
		}
	}
	return -1;
}

int ModSchema::FindStance( const std::string& name ) const
{
	for ( size_t i = 0; i < stances.size(); ++i )
	{
		if ( stances[i] == name )
		{
			return int( i );
		}
	}
	return -1;
}

int ModSchema::FindItemKind( const std::string& name ) const
{
	for ( size_t i = 0; i < itemKinds.size(); ++i )
	{
		if ( itemKinds[i] == name )
		{
			return int( i );
		}
	}
	return -1;
}

int ModSchema::FindCharacter( const std::string& name ) const
{
	for ( size_t i = 0; i < characters.size(); ++i )
	{
		if ( characters[i].name == name )
		{
			return int( i );
		}
	}
	return -1;
}

int ModSchema::FindSocket( const std::string& name ) const
{
	for ( size_t i = 0; i < sockets.size(); ++i )
	{
		if ( sockets[i] == name )
		{
			return int( i );
		}
	}
	return -1;
}

int ModSchema::FindIntent( const std::string& name ) const
{
	for ( size_t i = 0; i < intents.size(); ++i )
	{
		if ( intents[i] == name )
		{
			return int( i );
		}
	}
	return -1;
}

int ModSchema::FindEvent( const std::string& name ) const
{
	for ( size_t i = 0; i < events.size(); ++i )
	{
		if ( events[i] == name )
		{
			return int( i );
		}
	}
	return -1;
}

const ModAction* ModSchema::FindAction( const std::string& name ) const
{
	for ( const ModAction& a : actions )
	{
		if ( a.name == name )
		{
			return &a;
		}
	}
	return nullptr;
}

ActionBits ModSchema::ActionMask( const std::string& name ) const
{
	const ModAction* a = FindAction( name );
	return a != nullptr && a->bit < kMaxActions ? ActionBits( 1 ) << a->bit : 0;
}

void EncodeSchema( const ModSchema& schema, std::vector<uint8_t>& out )
{
	out.clear();
	for ( int i = 0; i < 4; ++i )
	{
		PutU8( out, uint8_t( kSchemaMagic >> ( 8 * i ) ) );
	}
	PutU8( out, uint8_t( std::min<size_t>( schema.mods.size(), 255 ) ) );
	for ( size_t i = 0; i < schema.mods.size() && i < 255; ++i )
	{
		PutString( out, schema.mods[i] );
	}
	PutU16( out, uint16_t( std::min<size_t>( schema.fields.size(), 65535 ) ) );
	for ( size_t i = 0; i < schema.fields.size() && i < 65535; ++i )
	{
		const BoardField& f = schema.fields[i];
		PutString( out, f.name );
		PutU8( out, uint8_t( f.type ) );
		PutU8( out, uint8_t( uint8_t( f.scope ) | ( f.shared ? 0x80 : 0 ) | ( f.timer ? 0x40 : 0 ) | ( f.start != 0 ? 0x20 : 0 ) ) ); // (shared M255, timer M287)
		PutU16( out, f.slot );
		if ( f.start != 0 )
		{
			PutU16( out, uint16_t( uint32_t( f.start ) ) );
			PutU16( out, uint16_t( uint32_t( f.start ) >> 16 ) );
		}
	}
	PutU16( out, uint16_t( std::min<size_t>( schema.events.size(), 65535 ) ) );
	for ( size_t i = 0; i < schema.events.size() && i < 65535; ++i )
	{
		PutString( out, schema.events[i] );
	}
	const size_t intents = std::min<size_t>( schema.intents.size(), size_t( 255 - kFirstModIntent ) );
	PutU8( out, uint8_t( intents ) );
	for ( size_t i = 0; i < intents; ++i )
	{
		PutString( out, schema.intents[i] );
	}
	PutU8( out, uint8_t( std::min<size_t>( schema.actions.size(), size_t( kMaxActions ) ) ) );
	for ( size_t i = 0; i < schema.actions.size() && i < size_t( kMaxActions ); ++i )
	{
		const ModAction& a = schema.actions[i];
		PutString( out, a.name );
		PutU8( out, a.bit );
		PutString( out, a.key );
	}
	PutU8( out, uint8_t( std::min<size_t>( schema.packages.size(), 255 ) ) );
	for ( size_t i = 0; i < schema.packages.size() && i < 255; ++i )
	{
		PutString( out, schema.packages[i].mod );
		PutString( out, schema.packages[i].sha256 );
	}
	// The characters: [0] the server's own, then those mods declare.
	PutU8( out, uint8_t( std::min<size_t>( schema.characters.size(), kMaxCharacters ) ) );
	for ( size_t i = 0; i < schema.characters.size() && i < kMaxCharacters; ++i )
	{
		const CharacterInfo& c = schema.characters[i];
		PutString( out, c.name );
		PutString( out, c.mod );
		PutText( out, c.graph );
		PutF32( out, c.radius );
		PutF32( out, c.halfHeight );
		PutU8( out, uint8_t( ( c.firstPerson ? 1 : 0 ) | ( c.ragdoll ? 2 : 0 ) ) );
		PutU8( out, uint8_t( std::min<size_t>( c.packs.size(), 255 ) ) );
		for ( size_t p = 0; p < c.packs.size() && p < 255; ++p )
		{
			PutU8( out, c.packs[p] );
		}
		PutU8( out, uint8_t( std::min<size_t>( c.move.size(), 64 ) ) );
		for ( size_t m = 0; m < c.move.size() && m < 64; ++m )
		{
			PutU8( out, c.move[m].first );
			PutF32( out, c.move[m].second );
		}
	}
	PutU8( out, uint8_t( std::min<size_t>( schema.layers.size(), size_t( kLayerLimit ) ) ) );
	for ( size_t i = 0; i < schema.layers.size() && i < size_t( kLayerLimit ); ++i )
	{
		PutString( out, schema.layers[i] );
	}
	PutU8( out, uint8_t( std::min<size_t>( schema.stances.size(), size_t( kMaxStances ) ) ) );
	for ( size_t i = 0; i < schema.stances.size() && i < size_t( kMaxStances ); ++i )
	{
		PutString( out, schema.stances[i] );
	}
	PutU8( out, uint8_t( std::min<size_t>( schema.itemKinds.size(), 255 ) ) );
	for ( size_t i = 0; i < schema.itemKinds.size() && i < 255; ++i )
	{
		PutString( out, schema.itemKinds[i] );
		ItemShape shape = i < schema.itemShapes.size() ? schema.itemShapes[i] : ItemShape{};
		PutU8( out, shape.kind );
		for ( float v : { shape.half.x, shape.half.y, shape.half.z, shape.center.x, shape.center.y, shape.center.z, shape.mass } )
		{
			PutF32( out, v );
		}
		PutF32( out, shape.friction );
		PutF32( out, shape.restitution );
		for ( float v : shape.turn )
		{
			PutF32( out, v );
		}
		PutU8( out, shape.grip );
		for ( float v : { shape.gripPosition.x, shape.gripPosition.y, shape.gripPosition.z, shape.gripRotation[0], shape.gripRotation[1],
						  shape.gripRotation[2], shape.gripRotation[3] } )
		{
			PutF32( out, v );
		}
		PutU8( out, shape.slot );
		PutU8( out, shape.holster );
		PutU8( out, shape.use );
		PutU8( out, shape.useAction );
		PutU8( out, shape.slotKeyUses );
		PutU8( out, shape.hand );
		PutU8( out, shape.bullet );
		PutU8( out, shape.stack );
		PutU8( out, uint8_t( shape.usedEvent & 0xFF ) );
		PutU8( out, uint8_t( shape.usedEvent >> 8 ) );
		PutU8( out, uint8_t( shape.expiredEvent & 0xFF ) );
		PutU8( out, uint8_t( shape.expiredEvent >> 8 ) );
		PutF32( out, shape.rolling );
		PutF32( out, shape.drag );
		PutF32( out, shape.breakSpeed );
		PutF32( out, shape.breakHole );
		PutF32( out, shape.breakThrough );
		PutU8( out, uint8_t( shape.breakEvent & 0xFF ) );
		PutU8( out, uint8_t( shape.breakEvent >> 8 ) );
		PutU8( out, uint8_t( std::min<size_t>( shape.parts.size(), kItemPartLimit ) ) );
		for ( size_t p = 0; p < shape.parts.size() && p < kItemPartLimit; ++p )
		{
			const ItemPart& part = shape.parts[p];
			PutU8( out, part.kind );
			for ( float v : { part.half.x, part.half.y, part.half.z, part.center.x, part.center.y, part.center.z, part.turn[0], part.turn[1],
							  part.turn[2], part.turn[3] } )
			{
				PutF32( out, v );
			}
			const size_t points = std::min( part.points.size(), kItemHullPointLimit );
			PutU8( out, uint8_t( points & 0xFF ) );
			PutU8( out, uint8_t( points >> 8 ) );
			for ( size_t k = 0; k < points; ++k )
			{
				for ( float v : { part.points[k].x, part.points[k].y, part.points[k].z } )
				{
					PutF32( out, v );
				}
			}
		}
		PutU8( out, uint8_t( std::min<size_t>( shape.fieldDefaults.size(), 64 ) ) );
		for ( size_t f = 0; f < shape.fieldDefaults.size() && f < 64; ++f )
		{
			PutU8( out, uint8_t( shape.fieldDefaults[f].slot & 0xFF ) );
			PutU8( out, uint8_t( shape.fieldDefaults[f].slot >> 8 ) );
			uint32_t raw = uint32_t( shape.fieldDefaults[f].raw );
			for ( int b = 0; b < 4; ++b )
			{
				PutU8( out, uint8_t( raw >> ( 8 * b ) ) );
			}
		}
	}
	PutU8( out, uint8_t( std::min<size_t>( schema.sockets.size(), 255 ) ) );
	for ( size_t i = 0; i < schema.sockets.size() && i < 255; ++i )
	{
		PutString( out, schema.sockets[i] );
	}
	PutU8( out, uint8_t( std::min<size_t>( schema.animPacks.size(), 255 ) ) );
	for ( size_t i = 0; i < schema.animPacks.size() && i < 255; ++i )
	{
		PutString( out, schema.animPacks[i].mod );
		PutString( out, schema.animPacks[i].name );
		PutText( out, schema.animPacks[i].graph );
	}
	PutU8( out, uint8_t( std::min<size_t>( schema.motionSets.size(), 255 ) ) );
	for ( size_t i = 0; i < schema.motionSets.size() && i < 255; ++i )
	{
		PutString( out, schema.motionSets[i].mod );
		PutString( out, schema.motionSets[i].name );
		PutText( out, schema.motionSets[i].text );
	}
	PutU8( out, uint8_t( std::min<size_t>( schema.statuses.size(), 255 ) ) );
	for ( size_t i = 0; i < schema.statuses.size() && i < 255; ++i )
	{
		PutString( out, schema.statuses[i] );
	}
}

bool IsSha256( const std::string& hex )
{
	if ( hex.size() != 64 )
	{
		return false;
	}
	for ( char c : hex )
	{
		if ( ( c < '0' || c > '9' ) && ( c < 'a' || c > 'f' ) )
		{
			return false;
		}
	}
	return true;
}

bool DecodeSchema( const uint8_t* data, size_t size, ModSchema& out )
{
	out = ModSchema{};
	if ( size == 0 )
	{
		return true; // a server without mods
	}
	Reader r{ data, size };
	uint32_t magic = 0;
	for ( int i = 0; i < 4; ++i )
	{
		magic |= uint32_t( r.U8() ) << ( 8 * i );
	}
	if ( magic != kSchemaMagic )
	{
		return false;
	}

	uint8_t mods = r.U8();
	for ( uint8_t i = 0; i < mods && r.ok; ++i )
	{
		out.mods.push_back( r.String() );
	}
	uint16_t fields = r.U16();
	for ( uint16_t i = 0; i < fields && r.ok; ++i )
	{
		BoardField f;
		f.name = r.String();
		uint8_t type = r.U8();
		uint8_t scope = r.U8();
		f.shared = ( scope & 0x80 ) != 0;
		f.timer = ( scope & 0x40 ) != 0;
		const bool started = ( scope & 0x20 ) != 0;
		scope &= 0x1F;
		f.slot = r.U16();
		if ( started )
		{
			const uint32_t low = r.U16();
			f.start = int32_t( low | ( uint32_t( r.U16() ) << 16 ) );
		}
		if ( type > uint8_t( BoardType::Bool ) || scope > uint8_t( BoardScope::Private ) || f.slot >= kFieldLimit )
		{
			return false;
		}
		f.type = BoardType( type );
		f.scope = BoardScope( scope );
		out.fields.push_back( std::move( f ) );
	}
	uint16_t events = r.U16();
	for ( uint16_t i = 0; i < events && r.ok; ++i )
	{
		out.events.push_back( r.String() );
	}
	uint8_t intents = r.U8();
	out.intents.clear();
	for ( uint8_t i = 0; i < intents && r.ok; ++i )
	{
		out.intents.push_back( r.String() );
	}
	uint8_t actions = r.U8();
	if ( actions > kMaxActions )
	{
		return false;
	}
	for ( uint8_t i = 0; i < actions && r.ok; ++i )
	{
		ModAction a;
		a.name = r.String();
		a.bit = r.U8();
		a.key = r.String();
		if ( a.bit >= kMaxActions )
		{
			return false;
		}
		out.actions.push_back( std::move( a ) );
	}
	uint8_t items = r.U8();
	for ( uint8_t i = 0; i < items && r.ok; ++i )
	{
		ModPackage item;
		item.mod = r.String();
		item.sha256 = r.String();
		if ( IsSha256( item.sha256 ) == false || item.mod.empty() )
		{
			return false;
		}
		out.packages.push_back( std::move( item ) );
	}
	// The characters (a workshop character is also one of the items; one that ships with the game is
	// not): at least the server's own, each a capsule a body can be.
	uint8_t characters = r.U8();
	if ( characters == 0 || characters > kMaxCharacters )
	{
		return false;
	}
	out.characters.clear();
	for ( uint8_t i = 0; i < characters && r.ok; ++i )
	{
		CharacterInfo c;
		c.name = r.String();
		c.mod = r.String();
		c.graph = r.Text();
		c.radius = r.F32();
		c.halfHeight = r.F32();
		const uint8_t flags = r.U8();
		c.firstPerson = ( flags & 1 ) != 0;
		c.ragdoll = ( flags & 2 ) != 0;
		const uint8_t packCount = r.U8();
		for ( uint8_t p = 0; p < packCount && r.ok; ++p )
		{
			c.packs.push_back( r.U8() != 0 ? 1 : 0 );
		}
		uint8_t moves = r.U8();
		for ( uint8_t m = 0; m < moves && r.ok; ++m )
		{
			uint8_t param = r.U8();
			float value = r.F32();
			if ( param >= kMoveParams || ClampMoveParam( param, value ) != value )
			{
				return false;
			}
			c.move.push_back( { param, value } );
		}
		if ( ( c.radius >= 0.05f && c.radius <= 5.0f ) == false || ( c.halfHeight >= 0.0f && c.halfHeight <= 10.0f ) == false )
		{
			return false;
		}
		out.characters.push_back( std::move( c ) );
	}
	uint8_t layers = r.U8();
	for ( uint8_t i = 0; i < layers && r.ok; ++i )
	{
		out.layers.push_back( r.String() );
	}
	uint8_t stances = r.U8();
	if ( stances > kMaxStances )
	{
		return false;
	}
	for ( uint8_t i = 0; i < stances && r.ok; ++i )
	{
		out.stances.push_back( r.String() );
	}
	uint8_t kinds = r.U8();
	for ( uint8_t i = 0; i < kinds && r.ok; ++i )
	{
		out.itemKinds.push_back( r.String() );
		ItemShape shape;
		shape.kind = r.U8();
		float v[7];
		for ( float& f : v )
		{
			f = r.F32();
		}
		shape.half = { v[0], v[1], v[2] };
		shape.center = { v[3], v[4], v[5] };
		shape.mass = v[6];
		shape.friction = r.F32();
		shape.restitution = r.F32();
		// A body the physics can build: finite, not tiny, not huge.
		auto sane = []( float f, float lo, float hi ) { return std::isfinite( f ) && f >= lo && f <= hi; };
		if ( shape.kind > 1 || sane( v[0], 0.005f, 4.0f ) == false || sane( v[1], 0.005f, 4.0f ) == false ||
			 sane( v[2], 0.005f, 4.0f ) == false || sane( v[3], -4.0f, 4.0f ) == false || sane( v[4], -4.0f, 4.0f ) == false ||
			 sane( v[5], -4.0f, 4.0f ) == false || sane( v[6], 0.01f, 1000.0f ) == false || sane( shape.friction, 0.0f, 10.0f ) == false ||
			 sane( shape.restitution, 0.0f, 1.0f ) == false )
		{
			return false;
		}
		float bodyTurn = 0.0f;
		for ( float& f : shape.turn )
		{
			f = r.F32();
			bodyTurn += f * f;
		}
		if ( sane( bodyTurn, 0.9f, 1.1f ) == false )
		{
			return false;
		}
		shape.grip = r.U8();
		float g[7];
		for ( float& f : g )
		{
			f = r.F32();
		}
		shape.gripPosition = { g[0], g[1], g[2] };
		float turn = 0.0f;
		for ( int k = 0; k < 4; ++k )
		{
			shape.gripRotation[k] = g[3 + k];
			turn += g[3 + k] * g[3 + k];
		}
		// Within arm's reach of the carrying hand, and a rotation that is one.
		if ( shape.grip > 3 || sane( g[0], -2.0f, 2.0f ) == false || sane( g[1], -2.0f, 2.0f ) == false || sane( g[2], -2.0f, 2.0f ) == false ||
			 sane( turn, 0.9f, 1.1f ) == false )
		{
			return false;
		}
		shape.slot = r.U8();
		shape.holster = r.U8();
		shape.use = r.U8();
		shape.useAction = r.U8();
		shape.slotKeyUses = r.U8();
		shape.hand = r.U8();
		shape.bullet = r.U8();
		shape.stack = r.U8();
		shape.usedEvent = r.U8();
		shape.usedEvent = uint16_t( shape.usedEvent | ( uint16_t( r.U8() ) << 8 ) );
		shape.expiredEvent = r.U8();
		shape.expiredEvent = uint16_t( shape.expiredEvent | ( uint16_t( r.U8() ) << 8 ) );
		shape.rolling = r.F32();
		shape.drag = r.F32();
		if ( sane( shape.rolling, 0.0f, 1.0f ) == false || sane( shape.drag, 0.0f, 100.0f ) == false )
		{
			return false;
		}
		shape.breakSpeed = r.F32();
		shape.breakHole = r.F32();
		shape.breakThrough = r.F32();
		shape.breakEvent = r.U8();
		shape.breakEvent = uint16_t( shape.breakEvent | ( uint16_t( r.U8() ) << 8 ) );
		if ( sane( shape.breakSpeed, 0.0f, 1000.0f ) == false || sane( shape.breakHole, 0.0f, 20.0f ) == false ||
			 sane( shape.breakThrough, 0.0f, 1.0f ) == false )
		{
			return false;
		}
		// Its parts: shapes the physics can build, within reach of the item, turned by a rotation.
		uint8_t parts = r.U8();
		if ( parts > kItemPartLimit )
		{
			return false;
		}
		for ( uint8_t p = 0; p < parts && r.ok; ++p )
		{
			ItemPart part;
			part.kind = r.U8();
			float q[10];
			for ( float& f : q )
			{
				f = r.F32();
			}
			part.half = { q[0], q[1], q[2] };
			part.center = { q[3], q[4], q[5] };
			float length = 0.0f;
			for ( int k = 0; k < 4; ++k )
			{
				part.turn[k] = q[6 + k];
				length += q[6 + k] * q[6 + k];
			}
			size_t points = r.U8();
			points |= size_t( r.U8() ) << 8;
			if ( part.kind > 3 || points > kItemHullPointLimit || ( part.kind == 3 ) != ( points >= 4 ) || sane( length, 0.9f, 1.1f ) == false ||
				 sane( q[3], -4.0f, 4.0f ) == false || sane( q[4], -4.0f, 4.0f ) == false || sane( q[5], -4.0f, 4.0f ) == false )
			{
				return false;
			}
			const bool boxy = part.kind == 0 || part.kind == 3; // (a hull's half is its bounds)
			if ( sane( q[0], 0.005f, 4.0f ) == false || ( boxy && ( sane( q[1], 0.005f, 4.0f ) == false || sane( q[2], 0.005f, 4.0f ) == false ) ) ||
				 ( part.kind == 2 && sane( q[1], 0.0f, 4.0f ) == false ) )
			{
				return false;
			}
			std::vector<b3Vec3> hull;
			for ( size_t k = 0; k < points && r.ok; ++k )
			{
				Float3 point = { r.F32(), r.F32(), r.F32() };
				if ( sane( point.x, -4.0f, 4.0f ) == false || sane( point.y, -4.0f, 4.0f ) == false || sane( point.z, -4.0f, 4.0f ) == false )
				{
					return false;
				}
				part.points.push_back( point );
				hull.push_back( { point.x, point.y, point.z } );
			}
			if ( part.kind == 3 && r.ok && MapHullBuilds( hull ) == false )
			{
				return false;
			}
			shape.parts.push_back( std::move( part ) );
		}
		uint8_t defaults = r.U8();
		for ( uint8_t f = 0; f < defaults && f < 64 && r.ok; ++f )
		{
			ItemShape::FieldDefault field;
			field.slot = r.U8();
			field.slot = uint16_t( field.slot | ( uint16_t( r.U8() ) << 8 ) );
			uint32_t raw = 0;
			for ( int b = 0; b < 4; ++b )
			{
				raw |= uint32_t( r.U8() ) << ( 8 * b );
			}
			field.raw = int32_t( raw );
			shape.fieldDefaults.push_back( field );
		}
		if ( shape.slot > kMaxSlots || shape.use > kItemUseHold || shape.hand > kItemHandLeft || shape.bullet > 1 ||
			 ( shape.useAction != 255 && shape.useAction >= kMaxActions ) || shape.slotKeyUses > 1 )
		{
			return false;
		}
		out.itemShapes.push_back( shape );
	}
	uint8_t sockets = r.U8();
	out.sockets.clear();
	for ( uint8_t i = 0; i < sockets && r.ok; ++i )
	{
		out.sockets.push_back( r.String() );
	}
	uint8_t packs = r.U8();
	for ( uint8_t i = 0; i < packs && r.ok; ++i )
	{
		AnimPackInfo pack;
		pack.mod = r.String();
		pack.name = r.String();
		pack.graph = r.Text();
		out.animPacks.push_back( std::move( pack ) );
	}
	uint8_t motionSets = r.U8();
	for ( uint8_t i = 0; i < motionSets && r.ok; ++i )
	{
		MotionSetInfo set;
		set.mod = r.String();
		set.name = r.String();
		set.text = r.Text();
		out.motionSets.push_back( std::move( set ) );
	}
	uint8_t statuses = r.U8();
	for ( uint8_t i = 0; i < statuses && r.ok; ++i )
	{
		out.statuses.push_back( r.String() );
	}
	return r.ok && r.at == size;
}

} // namespace cb
