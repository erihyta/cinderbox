#include "ozz_check.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace cb::anim
{

namespace
{

// (ozz 0.17's: Skeleton::kMaxJoints, kNoParent; the archive's tags with their terminating zero.)
constexpr int32_t kMaxJoints = 1024;
constexpr int32_t kNoParent = -1;
constexpr uint32_t kMaxTimePoints = 65535;
constexpr char kSkeletonTag[] = "ozz-skeleton";
constexpr char kAnimationTag[] = "ozz-animation";
constexpr uint8_t kLittleEndian = 1;
// A SoaTransform: a translation and a scale of three, a rotation of four, four lanes each.
constexpr size_t kSoaTransformFloats = ( 3 + 4 + 3 ) * 4;
// A compressed key: three 16-bit values.
constexpr size_t kKeyBytes = 6;

// Reads the bytes in order, never past the end: a read past it fails, and so does every one after.
class Bytes
{
public:
	Bytes( const uint8_t* data, size_t size )
		: m_data( data ), m_size( size )
	{
	}

	bool Has( uint64_t count ) const
	{
		return m_ok && count <= m_size - m_at;
	}
	const uint8_t* Take( uint64_t count )
	{
		if ( Has( count ) == false )
		{
			m_ok = false;
			return nullptr;
		}
		const uint8_t* at = m_data + m_at;
		m_at += size_t( count );
		return at;
	}
	uint32_t U32()
	{
		const uint8_t* b = Take( 4 );
		return b == nullptr ? 0 : uint32_t( b[0] ) | uint32_t( b[1] ) << 8 | uint32_t( b[2] ) << 16 | uint32_t( b[3] ) << 24;
	}
	float F32()
	{
		const uint32_t bits = U32();
		float f = 0.0f;
		std::memcpy( &f, &bits, sizeof( f ) );
		return f;
	}
	size_t Left() const
	{
		return m_size - m_at;
	}
	bool Ok() const
	{
		return m_ok;
	}

private:
	const uint8_t* m_data;
	size_t m_size;
	size_t m_at = 0;
	bool m_ok = true;
};

uint16_t U16At( const uint8_t* b, size_t i )
{
	return uint16_t( b[i * 2] | b[i * 2 + 1] << 8 );
}

float F32At( const uint8_t* b, size_t i )
{
	const uint32_t bits = uint32_t( b[i * 4] ) | uint32_t( b[i * 4 + 1] ) << 8 | uint32_t( b[i * 4 + 2] ) << 16 | uint32_t( b[i * 4 + 3] ) << 24;
	float f = 0.0f;
	std::memcpy( &f, &bits, sizeof( f ) );
	return f;
}

bool Tagged( Bytes& b, const char* tag, size_t length )
{
	const uint8_t* at = b.Take( length + 1 );
	return at != nullptr && std::memcmp( at, tag, length + 1 ) == 0;
}

bool Skeleton( Bytes& b, std::string& why )
{
	if ( b.U32() != 2 )
	{
		why = "an ozz skeleton of another version than 2";
		return false;
	}
	const int32_t joints = int32_t( b.U32() );
	if ( b.Ok() == false || joints < 1 || joints > kMaxJoints )
	{
		why = "an ozz skeleton without 1 to " + std::to_string( kMaxJoints ) + " joints";
		return false;
	}
	const int32_t chars = int32_t( b.U32() );
	const uint8_t* names = chars >= joints ? b.Take( uint64_t( chars ) ) : nullptr;
	if ( names == nullptr )
	{
		why = "an ozz skeleton whose joints' names are not there";
		return false;
	}
	// Each name ends inside the names.
	size_t at = 0;
	for ( int32_t j = 0; j < joints; ++j )
	{
		const void* end = at < size_t( chars ) ? std::memchr( names + at, 0, size_t( chars ) - at ) : nullptr;
		if ( end == nullptr )
		{
			why = "an ozz skeleton whose joint " + std::to_string( j ) + "'s name does not end";
			return false;
		}
		at = size_t( static_cast<const uint8_t*>( end ) - names ) + 1;
	}
	const uint8_t* parents = b.Take( uint64_t( joints ) * 2 );
	const size_t soa = size_t( joints + 3 ) / 4;
	const uint8_t* rest = b.Take( uint64_t( soa ) * kSoaTransformFloats * 4 );
	if ( rest == nullptr || b.Left() != 0 )
	{
		why = "an ozz skeleton whose size is not what its joints take";
		return false;
	}
	for ( int32_t j = 0; j < joints; ++j )
	{
		const int16_t parent = int16_t( U16At( parents, size_t( j ) ) );
		if ( parent != kNoParent && ( parent < 0 || parent >= j ) )
		{
			why = "an ozz skeleton whose joint " + std::to_string( j ) + " has a parent that does not come before it";
			return false;
		}
	}
	for ( size_t f = 0; f < soa * kSoaTransformFloats; ++f )
	{
		if ( std::isfinite( F32At( rest, f ) ) == false )
		{
			why = "an ozz skeleton with a rest pose that is not a number";
			return false;
		}
	}
	return true;
}

// One of a clip's three streams (translations, rotations, scales), as sampling walks it.
struct Stream
{
	uint32_t keys = 0;
	const uint8_t* ratios = nullptr; // a time point's index per key (1 byte each, or 2 past 255 points)
	const uint8_t* previouses = nullptr; // per key, how far back its track's previous key is
	const uint8_t* values = nullptr;
};

bool Keys( const Stream& s, const char* what, uint32_t tracks, const uint8_t* timepoints, uint32_t points, bool rotations, std::string& why )
{
	auto fail = [&]( const std::string& how ) {
		why = std::string( "an ozz clip whose " ) + what + " " + how;
		return false;
	};
	const bool wide = points > 255;
	auto ratio = [&]( uint32_t k ) -> uint32_t { return wide ? U16At( s.ratios, k ) : s.ratios[k]; };
	for ( uint32_t k = 0; k < s.keys; ++k )
	{
		if ( ratio( k ) >= points )
		{
			return fail( "name a time point it does not have" );
		}
	}
	// Each track's first key is at time 0, its second key right after the first keys (sampling starts
	// from those two), and every later key follows its track's latest one: the chain sampling walks
	// forward and back.
	for ( uint32_t t = 0; t < tracks; ++t )
	{
		if ( F32At( timepoints, ratio( t ) ) != 0.0f || U16At( s.previouses, tracks + t ) != tracks )
		{
			return fail( "do not start each track at time 0" );
		}
	}
	std::vector<uint32_t> trackOf( s.keys, 0 );
	std::vector<uint32_t> latest( tracks, 0 );
	for ( uint32_t t = 0; t < tracks; ++t )
	{
		trackOf[tracks + t] = t;
		latest[t] = tracks + t;
	}
	for ( uint32_t k = 2 * tracks; k < s.keys; ++k )
	{
		const uint32_t back = U16At( s.previouses, k );
		if ( back == 0 || back > k - tracks || latest[trackOf[k - back]] != k - back )
		{
			return fail( "do not follow one another in their tracks" );
		}
		// (Sampling divides by how far apart a key and its previous are: never back in time.)
		if ( F32At( timepoints, ratio( k ) ) < F32At( timepoints, ratio( k - back ) ) )
		{
			return fail( "go back in time in a track" );
		}
		trackOf[k] = trackOf[k - back];
		latest[trackOf[k]] = k;
	}
	for ( uint32_t k = 0; k < s.keys; ++k )
	{
		if ( rotations )
		{
			// Three of the four parts, 15 bits each from -sqrt(1/2) to sqrt(1/2), the largest left out:
			// whole when the three are less than the fourth would be (at most 3/4 of the whole).
			const uint64_t packed = uint64_t( U16At( s.values, size_t( k ) * 3 ) ) | uint64_t( U16At( s.values, size_t( k ) * 3 + 1 ) ) << 16 |
									uint64_t( U16At( s.values, size_t( k ) * 3 + 2 ) ) << 32;
			double dot = 0.0;
			for ( int c = 0; c < 3; ++c )
			{
				const double v = double( ( packed >> ( 3 + 15 * c ) ) & 0x7fff ) * ( std::sqrt( 2.0 ) / 32767.0 ) - std::sqrt( 0.5 );
				dot += v * v;
			}
			if ( dot > 0.8 )
			{
				return fail( "are not rotations" );
			}
		}
		else
		{
			for ( int c = 0; c < 3; ++c )
			{
				// (A half float: all of its exponent's bits set is an infinity or not a number.)
				if ( ( U16At( s.values, size_t( k ) * 3 + size_t( c ) ) & 0x7c00 ) == 0x7c00 )
				{
					return fail( "are not numbers" );
				}
			}
		}
	}
	return true;
}

bool Animation( Bytes& b, std::string& why )
{
	if ( b.U32() != 7 )
	{
		why = "an ozz clip of another version than 7";
		return false;
	}
	const float duration = b.F32();
	const uint32_t tracks = b.U32();
	const uint32_t nameLength = b.U32();
	const uint32_t points = b.U32();
	uint32_t keys[3], entries[3], frames[3];
	keys[0] = b.U32();
	keys[1] = b.U32();
	keys[2] = b.U32();
	for ( int s = 0; s < 3; ++s )
	{
		entries[s] = b.U32();
		frames[s] = b.U32();
	}
	if ( b.Ok() == false )
	{
		why = "an ozz clip cut short";
		return false;
	}
	if ( std::isfinite( duration ) == false || duration <= 0.0f )
	{
		why = "an ozz clip whose duration is not above 0";
		return false;
	}
	if ( tracks < 1 || tracks > uint32_t( kMaxJoints ) )
	{
		why = "an ozz clip without 1 to " + std::to_string( kMaxJoints ) + " tracks";
		return false;
	}
	if ( points < 1 || points > kMaxTimePoints )
	{
		why = "an ozz clip without 1 to " + std::to_string( kMaxTimePoints ) + " time points";
		return false;
	}
	for ( int s = 0; s < 3; ++s )
	{
		if ( entries[s] != 0 || frames[s] != 0 )
		{
			why = "an ozz clip with seek frames (the character bake makes none)";
			return false;
		}
	}
	// Sampling works on tracks four at a time: the last four are made whole.
	const uint32_t padded = ( tracks + 3 ) / 4 * 4;
	for ( int s = 0; s < 3; ++s )
	{
		if ( keys[s] < 2 * padded )
		{
			why = "an ozz clip without two keys for each track";
			return false;
		}
	}
	b.Take( nameLength );
	const uint8_t* timepoints = b.Take( uint64_t( points ) * 4 );
	const uint64_t ratioBytes = points > 255 ? 2 : 1;
	Stream streams[3];
	for ( int s = 0; s < 3; ++s )
	{
		streams[s].keys = keys[s];
		streams[s].ratios = b.Take( keys[s] * ratioBytes );
		streams[s].previouses = b.Take( uint64_t( keys[s] ) * 2 );
		const float interval = b.F32(); // (with no seek frames, unused)
		streams[s].values = b.Take( uint64_t( keys[s] ) * kKeyBytes );
		if ( std::isfinite( interval ) == false )
		{
			why = "an ozz clip whose seek interval is not a number";
			return false;
		}
	}
	if ( b.Ok() == false || b.Left() != 0 )
	{
		why = "an ozz clip whose size is not what its keys take";
		return false;
	}
	float before = 0.0f;
	for ( uint32_t p = 0; p < points; ++p )
	{
		const float at = F32At( timepoints, p );
		if ( ( at >= before && at <= 1.0f ) == false || std::signbit( at ) )
		{
			why = "an ozz clip whose time points do not run from 0 to 1";
			return false;
		}
		before = at;
	}
	const char* const what[3] = { "translations", "rotations", "scales" };
	for ( int s = 0; s < 3; ++s )
	{
		if ( Keys( streams[s], what[s], padded, timepoints, points, s == 1, why ) == false )
		{
			return false;
		}
	}
	return true;
}

} // namespace

OzzKind CheckOzz( const uint8_t* data, size_t size, std::string& why )
{
	Bytes b( data, size );
	const uint8_t* endianness = b.Take( 1 );
	if ( endianness == nullptr || *endianness != kLittleEndian )
	{
		why = "not an ozz archive (little-endian)";
		return OzzKind::None;
	}
	const size_t after = 1;
	if ( Tagged( b, kSkeletonTag, sizeof( kSkeletonTag ) - 1 ) )
	{
		return Skeleton( b, why ) ? OzzKind::Skeleton : OzzKind::None;
	}
	b = Bytes( data, size );
	b.Take( after );
	if ( Tagged( b, kAnimationTag, sizeof( kAnimationTag ) - 1 ) )
	{
		return Animation( b, why ) ? OzzKind::Animation : OzzKind::None;
	}
	why = "not an ozz skeleton or animation";
	return OzzKind::None;
}

} // namespace cb::anim
