#include "scene_format.h"

#include "bytes.h"

#include "miniz.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace cb::package
{

namespace
{
constexpr int kDeflateLevel = 6; // (made once, at publishing)
} // namespace

void WritePacked( Out& o, const std::vector<uint8_t>& bytes, bool deflate )
{
	std::vector<uint8_t> deflated( size_t( mz_compressBound( mz_ulong( bytes.size() ) ) ) );
	mz_ulong size = mz_ulong( deflated.size() );
	// (Not worth it for what hardly shrinks: the blocks of a busy picture.)
	if ( deflate == false || bytes.empty() || mz_compress2( deflated.data(), &size, bytes.data(), mz_ulong( bytes.size() ), kDeflateLevel ) != MZ_OK ||
		 size + 5 > bytes.size() - bytes.size() / 20 )
	{
		o.U8( 0 );
		o.Raw( bytes.data(), bytes.size() );
		return;
	}
	o.U8( 1 );
	o.U32( uint32_t( bytes.size() ) );
	o.Raw( deflated.data(), size );
}

bool ReadPacked( Bytes& b, uint64_t wanted, uint64_t& room, std::vector<uint8_t>& out, std::string& why )
{
	out.clear();
	const uint8_t packed = b.U8();
	const uint64_t size = packed == 1 ? b.U32() : b.left();
	if ( b.ok() == false || packed > 1 || size > kMaxUnpackedBytes || size > room || ( wanted != 0 && size != wanted ) )
	{
		why = "its size, unpacked (" + std::to_string( size ) + " bytes" + ( wanted != 0 ? ", " + std::to_string( wanted ) + " wanted" : std::string() ) +
			  "; a package's at most " + std::to_string( kMaxPackageUnpackedBytes >> 20 ) + " MB together)";
		return false;
	}
	room -= size;
	const size_t left = b.left();
	const uint8_t* p = b.Skip( left );
	if ( packed == 0 )
	{
		if ( left > 0 )
		{
			out.assign( p, p + left );
		}
		return true;
	}
	// (Deflate makes nothing smaller than a thousandth: a small chunk cannot ask for a large one.)
	if ( size / 1100 > left )
	{
		why = "its size, unpacked, is more than it can be";
		return false;
	}
	out.resize( size_t( size ) );
	mz_ulong got = mz_ulong( size );
	if ( size == 0 || mz_uncompress( out.data(), &got, p, mz_ulong( left ) ) != MZ_OK || got != size )
	{
		why = "it does not unpack";
		out.clear();
		return false;
	}
	return true;
}

namespace
{

bool TextFits( const std::string& s )
{
	return s.size() <= kMaxSceneText && Utf8( reinterpret_cast<const uint8_t*>( s.data() ), s.size() );
}

std::string Str32( Bytes& b )
{
	const uint32_t n = b.U32();
	const uint8_t* p = n <= kMaxSceneText ? b.Skip( n ) : b.Skip( b.left() + 1 );
	return p != nullptr ? std::string( reinterpret_cast<const char*>( p ), n ) : std::string();
}

void PutStr32( Out& o, const std::string& s )
{
	o.U32( uint32_t( s.size() ) );
	o.Raw( s.data(), s.size() );
}

double F64( Bytes& b )
{
	const uint64_t bits = b.U64();
	double v;
	std::memcpy( &v, &bits, 8 );
	return v;
}

void PutF64( Out& o, double v )
{
	uint64_t bits;
	std::memcpy( &bits, &v, 8 );
	o.U64( bits );
}

bool KnownKind( uint8_t k )
{
	return ( k >= 1 && k <= 7 ) || ( k >= 10 && k <= 20 ) || ( k >= 25 && k <= 28 ) || k == 30 || k == 31 || k == 40 || k == 41 || ( k >= 50 && k <= 60 );
}

class SceneReader
{
public:
	SceneReader( Bytes& bytes, Scene& scene )
		: b( bytes )
		, m_scene( scene )
	{
	}
	std::string why;
	uint32_t resourcesBefore = 0; // a value may name only these

	bool ReadProperties( std::vector<Property>& out )
	{
		const uint16_t count = b.U16();
		if ( b.ok() == false || count > kMaxProperties )
		{
			return Fail( std::to_string( count ) + " properties (at most " + std::to_string( kMaxProperties ) + ")" );
		}
		std::set<uint16_t> seen;
		for ( uint16_t i = 0; i < count; ++i )
		{
			Property p;
			p.name = b.U16();
			if ( b.ok() == false || p.name >= m_scene.names.size() || seen.insert( p.name ).second == false )
			{
				return Fail( "a property with no name, or twice" );
			}
			if ( ReadValue( p.value, 0 ) == false )
			{
				why = m_scene.names[p.name] + ": " + why;
				return false;
			}
			out.push_back( std::move( p ) );
		}
		return true;
	}

private:
	bool Fail( const std::string& what )
	{
		why = what;
		return false;
	}

	// Whether `count` things of `each` bytes at least can be left to read.
	bool Holds( uint64_t count, size_t each ) const
	{
		return b.ok() && count * each <= b.left();
	}

	bool ReadFloats( std::vector<float>& out, size_t count )
	{
		if ( Holds( count, 4 ) == false )
		{
			return Fail( "it ends inside its numbers" );
		}
		out.resize( count );
		for ( float& f : out )
		{
			f = b.F32();
			if ( std::isfinite( f ) == false )
			{
				return Fail( "not a number" );
			}
		}
		return true;
	}

	bool ReadValue( Value& v, uint32_t depth )
	{
		const uint8_t kind = b.U8();
		if ( b.ok() == false || KnownKind( kind ) == false || depth > kMaxValueDepth )
		{
			return Fail( "a value of a kind the reader does not know (" + std::to_string( kind ) + "), or lists in lists past " + std::to_string( kMaxValueDepth ) );
		}
		v.kind = ValueKind( kind );
		if ( const size_t floats = FloatsOf( v.kind ) )
		{
			return ReadFloats( v.floats, floats );
		}
		if ( const size_t wholes = WholesOf( v.kind ) )
		{
			for ( size_t i = 0; i < wholes; ++i )
			{
				v.wholes.push_back( int32_t( b.U32() ) );
			}
			return b.ok() || Fail( "it ends inside its numbers" );
		}
		switch ( v.kind )
		{
			case ValueKind::Bool:
				v.whole = b.U8();
				return ( b.ok() && v.whole <= 1 ) || Fail( "neither true nor false" );
			case ValueKind::Int:
				v.whole = int64_t( b.U64() );
				return b.ok() || Fail( "it ends inside its number" );
			case ValueKind::Float:
				v.number = F64( b );
				return ( b.ok() && std::isfinite( v.number ) ) || Fail( "not a number" );
			case ValueKind::Text:
			case ValueKind::Name:
			case ValueKind::Path:
				v.text = Str32( b );
				return ( b.ok() && TextFits( v.text ) ) || Fail( "a text (UTF-8, at most " + std::to_string( kMaxSceneText ) + " bytes)" );
			case ValueKind::Nothing:
				return true;
			case ValueKind::Resource:
				v.whole = b.U32();
				return ( b.ok() && v.whole < int64_t( resourcesBefore ) ) || Fail( "a resource that does not come before it" );
			case ValueKind::Chunk:
				v.whole = b.U16();
				m_scene.chunks.push_back( uint16_t( v.whole ) );
				return b.ok() || Fail( "it ends inside its chunk's number" );
			case ValueKind::List:
			case ValueKind::Table:
			{
				const uint64_t count = uint64_t( b.U32() ) * ( v.kind == ValueKind::Table ? 2 : 1 );
				m_values += count;
				if ( Holds( count, 1 ) == false || m_values > kMaxValues )
				{
					return Fail( "a list longer than what is left, or more than " + std::to_string( kMaxValues ) + " values in the scene's" );
				}
				for ( uint64_t i = 0; i < count; ++i )
				{
					v.values.emplace_back();
					if ( ReadValue( v.values.back(), depth + 1 ) == false )
					{
						return false;
					}
				}
				return true;
			}
			case ValueKind::Bytes:
			{
				const uint32_t count = b.U32();
				const uint8_t* p = Holds( count, 1 ) ? b.Skip( count ) : nullptr;
				if ( p == nullptr )
				{
					return Fail( "it ends inside its bytes" );
				}
				v.bytes.assign( p, p + count );
				return true;
			}
			case ValueKind::Ints:
			case ValueKind::Longs:
			{
				const uint32_t count = b.U32();
				const size_t each = v.kind == ValueKind::Ints ? 4 : 8;
				if ( Holds( count, each ) == false )
				{
					return Fail( "it ends inside its numbers" );
				}
				v.wholes.resize( count );
				for ( int64_t& whole : v.wholes )
				{
					whole = each == 4 ? int64_t( int32_t( b.U32() ) ) : int64_t( b.U64() );
				}
				return true;
			}
			case ValueKind::Doubles:
			{
				const uint32_t count = b.U32();
				if ( Holds( count, 8 ) == false )
				{
					return Fail( "it ends inside its numbers" );
				}
				v.numbers.resize( count );
				for ( double& number : v.numbers )
				{
					number = F64( b );
					if ( std::isfinite( number ) == false )
					{
						return Fail( "not a number" );
					}
				}
				return true;
			}
			case ValueKind::Texts:
			{
				const uint32_t count = b.U32();
				if ( Holds( count, 4 ) == false )
				{
					return Fail( "it ends inside its texts" );
				}
				for ( uint32_t i = 0; i < count; ++i )
				{
					v.texts.push_back( Str32( b ) );
					if ( b.ok() == false || TextFits( v.texts.back() ) == false )
					{
						return Fail( "a text (UTF-8, at most " + std::to_string( kMaxSceneText ) + " bytes)" );
					}
				}
				return true;
			}
			default:
			{
				const uint64_t count = uint64_t( b.U32() ) * FloatsEach( v.kind );
				return Holds( count, 4 ) ? ReadFloats( v.floats, size_t( count ) ) : Fail( "it ends inside its numbers" );
			}
		}
	}

	Bytes& b;
	Scene& m_scene;
	uint64_t m_values = 0; // in lists and tables, so far
};

void WriteValue( Out& o, const Value& v )
{
	o.U8( uint8_t( v.kind ) );
	if ( const size_t floats = FloatsOf( v.kind ) )
	{
		for ( size_t i = 0; i < floats; ++i )
		{
			o.F32( i < v.floats.size() ? v.floats[i] : 0.0f );
		}
		return;
	}
	if ( const size_t wholes = WholesOf( v.kind ) )
	{
		for ( size_t i = 0; i < wholes; ++i )
		{
			o.U32( uint32_t( i < v.wholes.size() ? v.wholes[i] : 0 ) );
		}
		return;
	}
	switch ( v.kind )
	{
		case ValueKind::Bool:
			o.U8( v.whole != 0 ? 1 : 0 );
			break;
		case ValueKind::Int:
			o.U64( uint64_t( v.whole ) );
			break;
		case ValueKind::Float:
			PutF64( o, v.number );
			break;
		case ValueKind::Text:
		case ValueKind::Name:
		case ValueKind::Path:
			PutStr32( o, v.text );
			break;
		case ValueKind::Nothing:
			break;
		case ValueKind::Resource:
			o.U32( uint32_t( v.whole ) );
			break;
		case ValueKind::Chunk:
			o.U16( uint16_t( v.whole ) );
			break;
		case ValueKind::List:
		case ValueKind::Table:
			o.U32( uint32_t( v.kind == ValueKind::Table ? v.values.size() / 2 : v.values.size() ) );
			for ( const Value& inner : v.values )
			{
				WriteValue( o, inner );
			}
			break;
		case ValueKind::Bytes:
			o.U32( uint32_t( v.bytes.size() ) );
			o.Raw( v.bytes.data(), v.bytes.size() );
			break;
		case ValueKind::Ints:
		case ValueKind::Longs:
			o.U32( uint32_t( v.wholes.size() ) );
			for ( int64_t whole : v.wholes )
			{
				if ( v.kind == ValueKind::Ints )
				{
					o.U32( uint32_t( whole ) );
				}
				else
				{
					o.U64( uint64_t( whole ) );
				}
			}
			break;
		case ValueKind::Doubles:
			o.U32( uint32_t( v.numbers.size() ) );
			for ( double number : v.numbers )
			{
				PutF64( o, number );
			}
			break;
		case ValueKind::Texts:
			o.U32( uint32_t( v.texts.size() ) );
			for ( const std::string& text : v.texts )
			{
				PutStr32( o, text );
			}
			break;
		default:
			o.U32( uint32_t( v.floats.size() / std::max<size_t>( FloatsEach( v.kind ), 1 ) ) );
			for ( float f : v.floats )
			{
				o.F32( f );
			}
			break;
	}
}

void WriteProperties( Out& o, const std::vector<Property>& properties )
{
	o.U16( uint16_t( properties.size() ) );
	for ( const Property& p : properties )
	{
		o.U16( p.name );
		WriteValue( o, p.value );
	}
}

// A picture format's block: its side in pixels (1: none) and its bytes.
struct Block
{
	uint32_t side = 1;
	uint32_t bytes = 4;
};
Block BlockOf( TextureFormat format )
{
	switch ( format )
	{
		case TextureFormat::Rgba8:
		case TextureFormat::Rf:
		case TextureFormat::Heights:
		case TextureFormat::Bits:
			return { 1, 4 };
		case TextureFormat::R8:
			return { 1, 1 };
		case TextureFormat::Rg8:
		case TextureFormat::Rh:
			return { 1, 2 };
		case TextureFormat::Bc1:
		case TextureFormat::Bc4:
			return { 4, 8 };
		case TextureFormat::Bc3:
		case TextureFormat::Bc5:
		case TextureFormat::Bc6h:
		case TextureFormat::Bc6hu:
		case TextureFormat::Bc7:
			return { 4, 16 };
	}
	return {};
}

} // namespace

size_t FloatsOf( ValueKind kind )
{
	switch ( kind )
	{
		case ValueKind::Vector2:
			return 2;
		case ValueKind::Vector3:
			return 3;
		case ValueKind::Rect2:
		case ValueKind::Vector4:
		case ValueKind::Plane:
		case ValueKind::Quaternion:
		case ValueKind::Color:
			return 4;
		case ValueKind::Transform2D:
		case ValueKind::Aabb:
			return 6;
		case ValueKind::Basis:
			return 9;
		case ValueKind::Transform3D:
			return 12;
		default:
			return 0;
	}
}

size_t WholesOf( ValueKind kind )
{
	switch ( kind )
	{
		case ValueKind::Vector2i:
			return 2;
		case ValueKind::Vector3i:
			return 3;
		case ValueKind::Rect2i:
		case ValueKind::Vector4i:
			return 4;
		default:
			return 0;
	}
}

size_t FloatsEach( ValueKind kind )
{
	switch ( kind )
	{
		case ValueKind::Floats:
			return 1;
		case ValueKind::Vector2s:
			return 2;
		case ValueKind::Vector3s:
			return 3;
		case ValueKind::Colors:
		case ValueKind::Vector4s:
			return 4;
		case ValueKind::Transform3Ds:
			return 12;
		default:
			return 0;
	}
}

bool IsArray( ValueKind kind )
{
	return uint8_t( kind ) >= uint8_t( ValueKind::List ) && kind != ValueKind::Texts;
}

bool NodeNameFits( const std::string& name )
{
	if ( name.empty() || name.size() > kMaxNodeName || Utf8( reinterpret_cast<const uint8_t*>( name.data() ), name.size() ) == false )
	{
		return false;
	}
	return std::none_of( name.begin(), name.end(), []( char c ) {
		const unsigned char u = static_cast<unsigned char>( c );
		return u < 32 || u == 127 || std::strchr( ".:@/\"%", c ) != nullptr;
	} );
}

bool PathInside( const std::string& path, int depth )
{
	const std::string nodes = path.substr( 0, path.find( ':' ) );
	if ( nodes.empty() )
	{
		return true; // (none, or the node's own property)
	}
	if ( nodes[0] == '/' )
	{
		return false;
	}
	for ( size_t at = 0; at <= nodes.size(); )
	{
		const size_t slash = std::min( nodes.find( '/', at ), nodes.size() );
		const std::string part = nodes.substr( at, slash - at );
		at = slash + 1;
		if ( part == "." )
		{
			continue;
		}
		if ( part == ".." )
		{
			if ( --depth < 0 )
			{
				return false;
			}
		}
		else if ( part.size() > 1 && part[0] == '%' && NodeNameFits( part.substr( 1 ) ) )
		{
			depth = 1; // (somewhere under the root: at least this deep)
		}
		else if ( NodeNameFits( part ) )
		{
			++depth;
		}
		else
		{
			return false;
		}
	}
	return true;
}

float OnGrid( float height )
{
	// (Within what a whole number holds, and a float holds exactly.)
	return std::isfinite( height ) ? std::round( std::clamp( height, -kMostHeight, kMostHeight ) * kHeightGrid ) / kHeightGrid : 0.0f;
}

namespace
{

// What a height is expected to be: on the plane of the three before it, as a baked map's are (sim/map.cpp).
uint32_t Expected( const std::vector<uint32_t>& heights, size_t at, size_t width )
{
	const bool first = at < width;
	if ( at % width == 0 )
	{
		return first ? 0u : heights[at - width];
	}
	return first ? heights[at - 1] : heights[at - 1] + heights[at - width] - heights[at - width - 1];
}

std::vector<uint8_t> DifferencesOf( const std::vector<uint8_t>& floats, size_t width )
{
	const size_t n = floats.size() / 4;
	std::vector<uint32_t> heights( n );
	std::vector<uint8_t> out( n * 4 );
	for ( size_t i = 0; i < n; ++i )
	{
		float height;
		std::memcpy( &height, &floats[i * 4], 4 );
		heights[i] = uint32_t( int32_t( OnGrid( height ) * kHeightGrid ) );
		const int32_t d = int32_t( heights[i] - Expected( heights, i, width ) );
		const uint32_t difference = ( uint32_t( d ) << 1 ) ^ uint32_t( d >> 31 );
		for ( size_t plane = 0; plane < 4; ++plane )
		{
			out[plane * n + i] = uint8_t( difference >> ( 8 * plane ) );
		}
	}
	return out;
}

std::vector<uint8_t> HeightsFrom( const std::vector<uint8_t>& planes, size_t width )
{
	const size_t n = planes.size() / 4;
	std::vector<uint32_t> heights( n );
	std::vector<uint8_t> out( n * 4 );
	for ( size_t i = 0; i < n; ++i )
	{
		const uint32_t difference =
			uint32_t( planes[i] ) | uint32_t( planes[n + i] ) << 8 | uint32_t( planes[2 * n + i] ) << 16 | uint32_t( planes[3 * n + i] ) << 24;
		heights[i] = Expected( heights, i, width ) + ( ( difference >> 1 ) ^ ( 0u - ( difference & 1u ) ) );
		const float height = std::clamp( float( int32_t( heights[i] ) ) / kHeightGrid, -kMostHeight, kMostHeight );
		std::memcpy( &out[i * 4], &height, 4 );
	}
	return out;
}

} // namespace

bool TextureFormatKnown( uint8_t format )
{
	return format >= uint8_t( TextureFormat::Rgba8 ) && format <= uint8_t( TextureFormat::Bits );
}

uint64_t TextureBytes( TextureFormat format, uint32_t width, uint32_t height, bool mipmaps )
{
	const Block block = BlockOf( format );
	uint64_t bytes = 0;
	for ( ;; )
	{
		bytes += uint64_t( ( width + block.side - 1 ) / block.side ) * ( ( height + block.side - 1 ) / block.side ) * block.bytes;
		if ( mipmaps == false || ( width <= 1 && height <= 1 ) )
		{
			return bytes;
		}
		width = std::max( 1u, width / 2 );
		height = std::max( 1u, height / 2 );
	}
}

bool ReadTexture( const std::vector<uint8_t>& bytes, Texture& texture, uint64_t& room, std::string& why )
{
	Bytes b( bytes.data(), bytes.size() );
	texture = Texture{};
	const uint8_t format = b.U8();
	const uint8_t mipmaps = b.U8();
	texture.width = b.U16();
	texture.height = b.U16();
	if ( b.ok() == false || TextureFormatKnown( format ) == false || mipmaps > 1 )
	{
		why = "a picture of a format the reader does not know (" + std::to_string( format ) + ")";
		return false;
	}
	texture.format = TextureFormat( format );
	texture.mipmaps = mipmaps == 1;
	if ( texture.width == 0 || texture.height == 0 || texture.width > kMaxTextureSide || texture.height > kMaxTextureSide )
	{
		why = "a picture of " + std::to_string( texture.width ) + " x " + std::to_string( texture.height ) + " (1 to " + std::to_string( kMaxTextureSide ) +
			  " a side)";
		return false;
	}
	if ( texture.mipmaps && ( texture.format == TextureFormat::Heights || texture.format == TextureFormat::Bits ) )
	{
		why = "heights, or what is painted, with mipmaps";
		return false;
	}
	if ( ReadPacked( b, TextureBytes( texture.format, texture.width, texture.height, texture.mipmaps ), room, texture.pixels, why ) == false )
	{
		return false;
	}
	if ( texture.format == TextureFormat::Heights )
	{
		texture.pixels = HeightsFrom( texture.pixels, texture.width );
	}
	return true;
}

std::vector<uint8_t> EncodeTexture( const Texture& texture )
{
	Out o;
	o.U8( uint8_t( texture.format ) );
	o.U8( texture.mipmaps ? 1 : 0 );
	o.U16( texture.width );
	o.U16( texture.height );
	WritePacked( o, texture.format == TextureFormat::Heights ? DifferencesOf( texture.pixels, texture.width ) : texture.pixels );
	return std::move( o.bytes );
}

bool ReadScene( const std::vector<uint8_t>& bytes, Scene& scene, uint64_t& room, std::string& why )
{
	scene = Scene{};
	Bytes head( bytes.data(), bytes.size() );
	const uint8_t use = head.U8();
	if ( head.ok() == false || use < uint8_t( SceneUse::Hud ) || use > uint8_t( SceneUse::Part ) )
	{
		why = "a scene for something the reader does not know (" + std::to_string( use ) + ")";
		return false;
	}
	scene.use = SceneUse( use );
	std::vector<uint8_t> body;
	if ( ReadPacked( head, 0, room, body, why ) == false )
	{
		return false;
	}
	Bytes b( body.data(), body.size() );
	const uint16_t names = b.U16();
	for ( uint16_t i = 0; i < names; ++i )
	{
		scene.names.push_back( b.Str8() );
		const std::string& name = scene.names.back();
		if ( b.ok() == false || name.empty() || Utf8( reinterpret_cast<const uint8_t*>( name.data() ), name.size() ) == false )
		{
			why = "a kind's or a property's name";
			return false;
		}
	}
	SceneReader reader( b, scene );
	const uint32_t resources = b.U32();
	if ( b.ok() == false || resources > kMaxSceneResources )
	{
		why = std::to_string( resources ) + " resources (at most " + std::to_string( kMaxSceneResources ) + ")";
		return false;
	}
	for ( uint32_t i = 0; i < resources; ++i )
	{
		SceneResource r;
		r.kind = b.U16();
		reader.resourcesBefore = i;
		const std::string which = "its resource " + std::to_string( i );
		if ( b.ok() == false || r.kind >= scene.names.size() )
		{
			why = which + " is of no kind";
			return false;
		}
		if ( reader.ReadProperties( r.properties ) == false )
		{
			why = which + " (" + scene.names[r.kind] + "): " + reader.why;
			return false;
		}
		scene.resources.push_back( std::move( r ) );
	}
	reader.resourcesBefore = resources;
	const uint32_t nodes = b.U32();
	if ( b.ok() == false || nodes == 0 || nodes > kMaxSceneNodes )
	{
		why = std::to_string( nodes ) + " nodes (1 to " + std::to_string( kMaxSceneNodes ) + ")";
		return false;
	}
	std::vector<uint32_t> depth;
	std::set<std::pair<uint32_t, std::string>> taken;
	for ( uint32_t i = 0; i < nodes; ++i )
	{
		SceneNode n;
		n.kind = b.U16();
		const uint8_t base = b.U8();
		n.name = b.Str8();
		n.parent = b.U32();
		const std::string which = "its node " + std::to_string( i );
		if ( b.ok() == false || n.kind >= scene.names.size() || base > uint8_t( NodeBase::Node2D ) )
		{
			why = which + " is of no kind";
			return false;
		}
		n.base = NodeBase( base );
		if ( NodeNameFits( n.name ) == false )
		{
			why = which + ": a name a node cannot have";
			return false;
		}
		if ( ( i == 0 ) != ( n.parent == kNoParent ) || ( i > 0 && n.parent >= i ) )
		{
			why = which + " (" + n.name + "): its parent comes after it, or the root is not first";
			return false;
		}
		depth.push_back( i == 0 ? 0 : depth[n.parent] + 1 );
		if ( depth.back() > kMaxSceneDepth )
		{
			why = which + " (" + n.name + ") is more than " + std::to_string( kMaxSceneDepth ) + " nodes under the root";
			return false;
		}
		if ( taken.insert( { n.parent, n.name } ).second == false )
		{
			why = which + " (" + n.name + "): a name its parent has twice";
			return false;
		}
		if ( reader.ReadProperties( n.properties ) == false )
		{
			why = which + " (" + n.name + "): " + reader.why;
			return false;
		}
		for ( const Property& p : n.properties )
		{
			if ( p.value.kind == ValueKind::Path && PathInside( p.value.text, int( depth.back() ) ) == false )
			{
				why = which + " (" + n.name + "): " + scene.names[p.name] + ": a path out of the scene";
				return false;
			}
		}
		scene.nodes.push_back( std::move( n ) );
	}
	if ( b.left() != 0 )
	{
		why = "bytes after its last node";
		return false;
	}
	return true;
}

std::vector<uint8_t> EncodeScene( const Scene& scene, bool deflate )
{
	Out body;
	body.U16( uint16_t( scene.names.size() ) );
	for ( const std::string& name : scene.names )
	{
		body.Str8( name );
	}
	body.U32( uint32_t( scene.resources.size() ) );
	for ( const SceneResource& r : scene.resources )
	{
		body.U16( r.kind );
		WriteProperties( body, r.properties );
	}
	body.U32( uint32_t( scene.nodes.size() ) );
	for ( const SceneNode& n : scene.nodes )
	{
		body.U16( n.kind );
		body.U8( uint8_t( n.base ) );
		body.Str8( n.name );
		body.U32( n.parent );
		WriteProperties( body, n.properties );
	}
	Out o;
	o.U8( uint8_t( scene.use ) );
	WritePacked( o, body.bytes, deflate );
	return std::move( o.bytes );
}

} // namespace cb::package
