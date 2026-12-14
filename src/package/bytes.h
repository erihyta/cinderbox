#pragma once

// What the package's readers and writers share (package_format.cpp, scene_format.cpp): little-endian
// bytes read and written, and the checks of names and text.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace cb::package
{

// --- Bytes ----------------------------------------------------------------------------------------

// Reads little-endian values from a span; past its end it reads nothing, says so (ok false), and
// gives zeros: a caller checks ok once, after a group of reads.
class Bytes
{
public:
	Bytes( const uint8_t* data, size_t size )
		: m_data( data )
		, m_size( size )
	{
	}
	bool ok() const
	{
		return m_ok;
	}
	size_t left() const
	{
		return m_size - m_at;
	}
	size_t at() const
	{
		return m_at;
	}
	bool Take( void* out, size_t n )
	{
		if ( m_ok == false || n > left() )
		{
			m_ok = false;
			std::memset( out, 0, n );
			return false;
		}
		std::memcpy( out, m_data + m_at, n );
		m_at += n;
		return true;
	}
	const uint8_t* Skip( size_t n )
	{
		if ( m_ok == false || n > left() )
		{
			m_ok = false;
			return nullptr;
		}
		const uint8_t* p = m_data + m_at;
		m_at += n;
		return p;
	}
	uint8_t U8()
	{
		uint8_t v = 0;
		Take( &v, 1 );
		return v;
	}
	uint16_t U16()
	{
		uint8_t b[2];
		Take( b, 2 );
		return uint16_t( b[0] | ( b[1] << 8 ) );
	}
	int16_t I16()
	{
		return int16_t( U16() );
	}
	uint32_t U32()
	{
		uint8_t b[4];
		Take( b, 4 );
		return uint32_t( b[0] ) | uint32_t( b[1] ) << 8 | uint32_t( b[2] ) << 16 | uint32_t( b[3] ) << 24;
	}
	uint64_t U64()
	{
		const uint64_t lo = U32();
		const uint64_t hi = U32();
		return lo | hi << 32;
	}
	float F32()
	{
		const uint32_t bits = U32();
		float f;
		std::memcpy( &f, &bits, 4 );
		return f;
	}
	std::string Str8()
	{
		return Str( U8() );
	}
	std::string Str16()
	{
		return Str( U16() );
	}

private:
	std::string Str( size_t n )
	{
		const uint8_t* p = Skip( n );
		return p != nullptr ? std::string( reinterpret_cast<const char*>( p ), n ) : std::string();
	}
	const uint8_t* m_data;
	size_t m_size;
	size_t m_at = 0;
	bool m_ok = true;
};

class Out
{
public:
	std::vector<uint8_t> bytes;
	void U8( uint8_t v )
	{
		bytes.push_back( v );
	}
	void U16( uint16_t v )
	{
		U8( uint8_t( v ) );
		U8( uint8_t( v >> 8 ) );
	}
	void U32( uint32_t v )
	{
		for ( int i = 0; i < 4; ++i )
		{
			U8( uint8_t( v >> ( 8 * i ) ) );
		}
	}
	void U64( uint64_t v )
	{
		U32( uint32_t( v ) );
		U32( uint32_t( v >> 32 ) );
	}
	void F32( float f )
	{
		uint32_t bits;
		std::memcpy( &bits, &f, 4 );
		U32( bits );
	}
	void Str8( const std::string& s )
	{
		U8( uint8_t( std::min<size_t>( s.size(), 255 ) ) );
		bytes.insert( bytes.end(), s.begin(), s.begin() + std::min<ptrdiff_t>( ptrdiff_t( s.size() ), 255 ) );
	}
	void Str16( const std::string& s )
	{
		U16( uint16_t( std::min<size_t>( s.size(), 65535 ) ) );
		bytes.insert( bytes.end(), s.begin(), s.begin() + std::min<ptrdiff_t>( ptrdiff_t( s.size() ), 65535 ) );
	}
	void Raw( const void* p, size_t n )
	{
		const uint8_t* b = static_cast<const uint8_t*>( p );
		bytes.insert( bytes.end(), b, b + n );
	}
};

// Letters, digits and `allowed`, at most `most` of them, not none.
inline bool AllOf( const std::string& s, const char* allowed, size_t most )
{
	if ( s.empty() || s.size() > most )
	{
		return false;
	}
	for ( unsigned char c : s )
	{
		const bool alnum = ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' );
		if ( c == 0 || ( alnum == false && std::strchr( allowed, c ) == nullptr ) )
		{
			return false;
		}
	}
	return true;
}

// --- Text -----------------------------------------------------------------------------------------

inline bool Utf8( const uint8_t* p, size_t n )
{
	for ( size_t i = 0; i < n; )
	{
		const uint8_t c = p[i];
		if ( c == 0 )
		{
			return false;
		}
		size_t len = c < 0x80 ? 1 : ( c >> 5 ) == 0x6 ? 2 : ( c >> 4 ) == 0xE ? 3 : ( c >> 3 ) == 0x1E ? 4 : 0;
		if ( len == 0 || i + len > n )
		{
			return false;
		}
		uint32_t cp = len == 1 ? c : len == 2 ? ( c & 0x1F ) : len == 3 ? ( c & 0x0F ) : ( c & 0x07 );
		for ( size_t k = 1; k < len; ++k )
		{
			if ( ( p[i + k] & 0xC0 ) != 0x80 )
			{
				return false;
			}
			cp = ( cp << 6 ) | ( p[i + k] & 0x3F );
		}
		// (No overlong form, no surrogate, nothing past U+10FFFF.)
		const uint32_t least = len == 1 ? 0 : len == 2 ? 0x80 : len == 3 ? 0x800 : 0x10000;
		if ( cp < least || ( cp >= 0xD800 && cp <= 0xDFFF ) || cp > 0x10FFFF )
		{
			return false;
		}
		i += len;
	}
	return true;
}

// Packed bytes (scene_format.h): as they are, or deflated (`deflate` off: never). Read: the rest of `b`,
// exactly `wanted` bytes when it says some, sized and bounded (`room`: what a package may still unpack to)
// before anything is made.
void WritePacked( Out& o, const std::vector<uint8_t>& bytes, bool deflate = true );
bool ReadPacked( Bytes& b, uint64_t wanted, uint64_t& room, std::vector<uint8_t>& out, std::string& why );

} // namespace cb::package
