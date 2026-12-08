#include "package_format.h"
#include "ozz_check.h"
#include "sha256.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

namespace cb::package
{

namespace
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

// --- Names ----------------------------------------------------------------------------------------

bool AllOf( const std::string& s, const char* allowed, size_t most )
{
	if ( s.empty() || s.size() > most )
	{
		return false;
	}
	for ( unsigned char c : s )
	{
		const bool alnum = ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' );
		if ( alnum == false && std::strchr( allowed, c ) == nullptr )
		{
			return false;
		}
	}
	return true;
}

bool ModName( const std::string& s )
{
	return AllOf( s, "_", kMaxModName ) && std::none_of( s.begin(), s.end(), []( char c ) { return c >= 'A' && c <= 'Z'; } );
}

// A path inside the project: no climbing, no absolute, no backslash.
bool RelativePath( const std::string& s, const char* ending )
{
	return AllOf( s, "_./-", kMaxChunkName ) && s.find( ".." ) == std::string::npos && s[0] != '/' && s.size() > std::strlen( ending ) &&
		   s.compare( s.size() - std::strlen( ending ), std::strlen( ending ), ending ) == 0;
}

bool ChunkNameFits( ChunkKind kind, const std::string& s )
{
	switch ( kind )
	{
		case ChunkKind::SimCfg:
			return RelativePath( s, ".cfg" );
		case ChunkKind::Ozz:
			return RelativePath( s, ".ozz" );
		case ChunkKind::Sheet:
			return s.rfind( "res://", 0 ) == 0 && RelativePath( s.substr( 6 ), ".cbsheet" );
		case ChunkKind::Pack:
			return s == "pack.zip"; // (one a package)
		default:
			return AllOf( s, "_./:-", kMaxChunkName ) && s.find( ".." ) == std::string::npos;
	}
}

// --- Text -----------------------------------------------------------------------------------------

bool Utf8( const uint8_t* p, size_t n )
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

// --- Numbers --------------------------------------------------------------------------------------

bool Within( float v, float lo, float hi )
{
	return std::isfinite( v ) && v >= lo && v <= hi;
}

bool AllWithin( const std::vector<float>& v, float lo, float hi )
{
	return std::all_of( v.begin(), v.end(), [&]( float f ) { return Within( f, lo, hi ); } );
}

// --- Meshes ---------------------------------------------------------------------------------------

bool ReadMesh( const std::vector<uint8_t>& bytes, Mesh& mesh, std::string& why )
{
	Bytes b( bytes.data(), bytes.size() );
	mesh = Mesh{};
	mesh.boneCount = b.U16();
	const uint16_t surfaces = b.U16();
	if ( b.ok() == false || surfaces == 0 || surfaces > kMaxSurfaces || mesh.boneCount > kMaxBones )
	{
		why = "a mesh says " + std::to_string( surfaces ) + " surfaces and " + std::to_string( mesh.boneCount ) + " bones (1 to " +
			  std::to_string( kMaxSurfaces ) + " surfaces, at most " + std::to_string( kMaxBones ) + " bones)";
		return false;
	}
	auto floats = [&]( std::vector<float>& out, size_t count ) {
		// (The count is a cap times a small number: checked against what is left before it is read.)
		if ( count * 4 > b.left() )
		{
			b.Skip( b.left() + 1 );
			return;
		}
		out.resize( count );
		for ( float& f : out )
		{
			f = b.F32();
		}
	};
	for ( uint16_t s = 0; s < surfaces; ++s )
	{
		Surface surface;
		surface.format = b.U8();
		surface.vertexCount = b.U32();
		const uint32_t indexCount = b.U32();
		const std::string which = "surface " + std::to_string( s ) + ": ";
		if ( b.ok() == false )
		{
			why = which + "the mesh ends inside its header";
			return false;
		}
		if ( ( surface.format & ~kSurfaceFormatAll ) != 0 )
		{
			why = which + "an unknown vertex format bit";
			return false;
		}
		if ( surface.vertexCount == 0 || surface.vertexCount > kMaxSurfaceVertices || indexCount > kMaxSurfaceIndices || indexCount % 3 != 0 ||
			 ( indexCount == 0 && surface.vertexCount % 3 != 0 ) )
		{
			why = which + std::to_string( surface.vertexCount ) + " vertices and " + std::to_string( indexCount ) +
				  " indices (1 to " + std::to_string( kMaxSurfaceVertices ) + " vertices; indices in threes, or none and vertices in threes)";
			return false;
		}
		const size_t n = surface.vertexCount;
		floats( surface.positions, 3 * n );
		if ( surface.format & kHasNormals )
		{
			floats( surface.normals, 3 * n );
		}
		if ( surface.format & kHasTangents )
		{
			floats( surface.tangents, 4 * n );
		}
		if ( surface.format & kHasUv )
		{
			floats( surface.uv, 2 * n );
		}
		if ( surface.format & kHasUv2 )
		{
			floats( surface.uv2, 2 * n );
		}
		if ( surface.format & kHasColors )
		{
			floats( surface.colors, 4 * n );
		}
		if ( surface.format & kHasSkin )
		{
			if ( 8 * n > b.left() )
			{
				why = which + "the mesh ends inside its bones";
				return false;
			}
			surface.bones.resize( 4 * n );
			for ( uint16_t& bone : surface.bones )
			{
				bone = b.U16();
			}
			floats( surface.weights, 4 * n );
		}
		if ( size_t( indexCount ) * 4 > b.left() )
		{
			why = which + "the mesh ends inside its indices";
			return false;
		}
		surface.indices.resize( indexCount );
		for ( uint32_t& index : surface.indices )
		{
			index = b.U32();
		}
		for ( float& f : surface.aabb )
		{
			f = b.F32();
		}
		if ( b.ok() == false )
		{
			why = which + "the mesh ends before its arrays do";
			return false;
		}
		// What the arrays hold: finite, in their ranges; indices below the vertex count; bones below the
		// mesh's; positions in their box.
		if ( AllWithin( surface.positions, -kMaxCoordinate, kMaxCoordinate ) == false )
		{
			why = which + "a position that is not a number, or further than " + std::to_string( int( kMaxCoordinate ) ) + " m";
			return false;
		}
		if ( AllWithin( surface.normals, -2.0f, 2.0f ) == false || AllWithin( surface.tangents, -2.0f, 2.0f ) == false )
		{
			why = which + "a normal or a tangent that is not a direction";
			return false;
		}
		if ( AllWithin( surface.uv, -10000.0f, 10000.0f ) == false || AllWithin( surface.uv2, -10000.0f, 10000.0f ) == false )
		{
			why = which + "a texture coordinate that is not a number, or past 10000";
			return false;
		}
		if ( AllWithin( surface.colors, 0.0f, 16.0f ) == false )
		{
			why = which + "a vertex colour out of 0 to 16";
			return false;
		}
		if ( AllWithin( surface.weights, 0.0f, 1.0f ) == false )
		{
			why = which + "a bone weight out of 0 to 1";
			return false;
		}
		if ( std::any_of( surface.bones.begin(), surface.bones.end(), [&]( uint16_t bone ) { return bone >= mesh.boneCount; } ) )
		{
			why = which + "a bone the mesh does not have (it has " + std::to_string( mesh.boneCount ) + ")";
			return false;
		}
		if ( std::any_of( surface.indices.begin(), surface.indices.end(), [&]( uint32_t i ) { return i >= surface.vertexCount; } ) )
		{
			why = which + "an index past its " + std::to_string( surface.vertexCount ) + " vertices";
			return false;
		}
		bool box = true;
		for ( int k = 0; k < 3; ++k )
		{
			box = box && Within( surface.aabb[size_t( k )], -kMaxCoordinate, kMaxCoordinate ) &&
				  Within( surface.aabb[size_t( k + 3 )], -kMaxCoordinate, kMaxCoordinate ) && surface.aabb[size_t( k )] <= surface.aabb[size_t( k + 3 )];
		}
		for ( size_t v = 0; v < n && box; ++v )
		{
			for ( size_t k = 0; k < 3; ++k )
			{
				const float p = surface.positions[3 * v + k];
				const float slack = 0.001f * ( 1.0f + std::fabs( p ) );
				box = box && p >= surface.aabb[k] - slack && p <= surface.aabb[k + 3] + slack;
			}
		}
		if ( box == false )
		{
			why = which + "its box does not hold its positions";
			return false;
		}
		mesh.surfaces.push_back( std::move( surface ) );
	}
	if ( b.left() != 0 )
	{
		why = "bytes after the mesh's last surface";
		return false;
	}
	return true;
}

// --- Materials ------------------------------------------------------------------------------------

// The field lists (E4, M302): a field's channels, whether it is whole, a colour, its range.
const std::vector<FieldSpec> kMaterialFields = {
	{ 1, "albedo_color", 4, false, true, 0, 1 },
	{ 2, "metallic", 1, false, false, 0, 1 },
	{ 3, "roughness", 1, false, false, 0, 1 },
	{ 4, "emission_enabled", 1, true, false, 0, 1 },
	{ 5, "emission", 3, false, true, 0, 1 },
	{ 6, "emission_energy_multiplier", 1, false, false, 0, 1000 },
	{ 7, "transparency", 1, true, false, 0, 4 },
	{ 8, "alpha_scissor_threshold", 1, false, false, 0, 1 },
	{ 9, "shading_mode", 1, true, false, 0, 2 },
	{ 10, "cull_mode", 1, true, false, 0, 2 },
	{ 11, "billboard_mode", 1, true, false, 0, 3 },
	{ 12, "vertex_color_use_as_albedo", 1, true, false, 0, 1 },
	{ 13, "no_depth_test", 1, true, false, 0, 1 },
	{ 14, "render_priority", 1, true, false, -128, 127 },
	{ 15, "albedo_texture", 0, false, false, 0, 0 },
	{ 16, "emission_texture", 0, false, false, 0, 0 },
	{ 17, "normal_enabled", 1, true, false, 0, 1 },
	{ 18, "normal_texture", 0, false, false, 0, 0 },
	{ 19, "normal_scale", 1, false, false, -16, 16 },
	{ 20, "blend_mode", 1, true, false, 0, 4 },
	{ 21, "particles_anim_h_frames", 1, true, false, 1, 128 },
	{ 22, "particles_anim_v_frames", 1, true, false, 1, 128 },
	{ 23, "particles_anim_loop", 1, true, false, 0, 1 },
};

const std::vector<FieldSpec> kEmitterFields = {
	{ 1, "amount", 1, true, false, 1, 100000 },
	{ 2, "lifetime", 1, false, false, 0.001f, 600 },
	{ 3, "one_shot", 1, true, false, 0, 1 },
	{ 4, "explosiveness", 1, false, false, 0, 1 },
	{ 5, "randomness", 1, false, false, 0, 1 },
	{ 6, "local_coords", 1, true, false, 0, 1 },
	{ 7, "emitting", 1, true, false, 0, 1 },
	{ 8, "speed_scale", 1, false, false, 0, 64 },
	{ 9, "preprocess", 1, false, false, 0, 600 },
	{ 10, "fixed_fps", 1, true, false, 0, 1000 },
	{ 20, "process:direction", 3, false, false, -1, 1 },
	{ 21, "process:spread", 1, false, false, 0, 180 },
	{ 22, "process:initial_velocity_min", 1, false, false, -10000, 10000 },
	{ 23, "process:initial_velocity_max", 1, false, false, -10000, 10000 },
	{ 24, "process:gravity", 3, false, false, -10000, 10000 },
	{ 25, "process:damping_min", 1, false, false, 0, 10000 },
	{ 26, "process:damping_max", 1, false, false, 0, 10000 },
	{ 27, "process:scale_min", 1, false, false, 0, 1000 },
	{ 28, "process:scale_max", 1, false, false, 0, 1000 },
	{ 29, "process:color", 4, false, true, 0, 16 },
	{ 30, "process:emission_shape", 1, true, false, 0, 6 },
	{ 31, "process:emission_sphere_radius", 1, false, false, 0, 10000 },
	{ 32, "process:emission_box_extents", 3, false, false, 0, 10000 },
	{ 33, "process:emission_ring_axis", 3, false, false, -1, 1 },
	{ 34, "process:emission_ring_height", 1, false, false, 0, 10000 },
	{ 35, "process:emission_ring_radius", 1, false, false, 0, 10000 },
	{ 36, "process:emission_ring_inner_radius", 1, false, false, 0, 10000 },
	{ 37, "process:angular_velocity_min", 1, false, false, -10000, 10000 },
	{ 38, "process:angular_velocity_max", 1, false, false, -10000, 10000 },
	{ 39, "process:linear_accel_min", 1, false, false, -10000, 10000 },
	{ 40, "process:linear_accel_max", 1, false, false, -10000, 10000 },
	{ 41, "process:radial_accel_min", 1, false, false, -10000, 10000 },
	{ 42, "process:radial_accel_max", 1, false, false, -10000, 10000 },
	{ 43, "process:angle_min", 1, false, false, -720, 720 },
	{ 44, "process:angle_max", 1, false, false, -720, 720 },
	{ 45, "process:hue_variation_min", 1, false, false, -1, 1 },
	{ 46, "process:hue_variation_max", 1, false, false, -1, 1 },
};

const std::vector<FieldSpec> kLightFields = {
	{ 1, "light_color", 3, false, true, 0, 1 },
	{ 2, "light_energy", 1, false, false, 0, 10000 },
	{ 3, "light_indirect_energy", 1, false, false, 0, 10000 },
	{ 4, "light_specular", 1, false, false, 0, 64 },
	{ 5, "shadow_enabled", 1, true, false, 0, 1 },
	{ 6, "omni_range", 1, false, false, 0, 4096 },
	{ 7, "omni_attenuation", 1, false, false, -100, 100 },
	{ 8, "spot_range", 1, false, false, 0, 4096 },
	{ 9, "spot_attenuation", 1, false, false, -100, 100 },
	{ 10, "spot_angle", 1, false, false, 0, 180 },
};

// A HUD's (M304): Godot's property names. One list for every control: a control has the ones its class
// has. Two fields of one name are one property of different types (Range's value is a number,
// CbKey's a text).
constexpr float kPixels = 100000.0f;
const std::vector<FieldSpec> kControlFields = {
	{ 1, "layout_mode", 1, true, false, 0, 3 },
	{ 2, "anchors_preset", 1, true, false, -1, 15 },
	{ 3, "anchor_left", 1, false, false, -16, 16 },
	{ 4, "anchor_top", 1, false, false, -16, 16 },
	{ 5, "anchor_right", 1, false, false, -16, 16 },
	{ 6, "anchor_bottom", 1, false, false, -16, 16 },
	{ 7, "offset_left", 1, false, false, -kPixels, kPixels },
	{ 8, "offset_top", 1, false, false, -kPixels, kPixels },
	{ 9, "offset_right", 1, false, false, -kPixels, kPixels },
	{ 10, "offset_bottom", 1, false, false, -kPixels, kPixels },
	{ 11, "grow_horizontal", 1, true, false, 0, 2 },
	{ 12, "grow_vertical", 1, true, false, 0, 2 },
	{ 13, "size_flags_horizontal", 1, true, false, 0, 15 },
	{ 14, "size_flags_vertical", 1, true, false, 0, 15 },
	{ 15, "size_flags_stretch_ratio", 1, false, false, 0, 1000 },
	{ 16, "custom_minimum_size", 2, false, false, 0, kPixels },
	{ 17, "mouse_filter", 1, true, false, 0, 2 },
	{ 18, "visible", 1, true, false, 0, 1 },
	{ 19, "modulate", 4, false, true, 0, 16 },
	{ 20, "self_modulate", 4, false, true, 0, 16 },
	{ 21, "clip_contents", 1, true, false, 0, 1 },
	{ 22, "rotation", 1, false, false, -1000, 1000 },
	{ 23, "scale", 2, false, false, -1000, 1000 },
	{ 24, "pivot_offset", 2, false, false, -kPixels, kPixels },
	{ 25, "z_index", 1, true, false, -4096, 4096 },
	{ 26, "layer", 1, true, false, -128, 128 },
	{ 27, "offset", 2, false, false, -kPixels, kPixels },
	{ 28, "follow_viewport_enabled", 1, true, false, 0, 1 },
	{ 29, "position", 3, false, false, -kMaxCoordinate, kMaxCoordinate }, // (a 3D prompt's)
	{ 40, "theme_override_constants/separation", 1, true, false, -4096, 4096 },
	{ 41, "theme_override_constants/outline_size", 1, true, false, 0, 1024 },
	{ 42, "theme_override_constants/margin_left", 1, true, false, -4096, 4096 },
	{ 43, "theme_override_constants/margin_top", 1, true, false, -4096, 4096 },
	{ 44, "theme_override_constants/margin_right", 1, true, false, -4096, 4096 },
	{ 45, "theme_override_constants/margin_bottom", 1, true, false, -4096, 4096 },
	{ 46, "theme_override_constants/h_separation", 1, true, false, -4096, 4096 },
	{ 47, "theme_override_constants/v_separation", 1, true, false, -4096, 4096 },
	{ 48, "theme_override_colors/font_color", 4, false, true, 0, 16 },
	{ 49, "theme_override_colors/font_outline_color", 4, false, true, 0, 16 },
	{ 50, "theme_override_colors/font_shadow_color", 4, false, true, 0, 16 },
	{ 51, "theme_override_font_sizes/font_size", 1, true, false, 1, 4096 },
	{ 52, "theme_override_styles/panel", 1, true, false, 0, kMaxHudResources, kStyle },
	{ 53, "theme_override_styles/background", 1, true, false, 0, kMaxHudResources, kStyle },
	{ 54, "theme_override_styles/fill", 1, true, false, 0, kMaxHudResources, kStyle },
	{ 55, "theme_override_styles/normal", 1, true, false, 0, kMaxHudResources, kStyle },
	{ 56, "theme_override_styles/focus", 1, true, false, 0, kMaxHudResources, kStyle },
	{ 57, "theme_override_styles/read_only", 1, true, false, 0, kMaxHudResources, kStyle },
	{ 70, "text", 0, false, false, 0, 0, kText },
	{ 71, "horizontal_alignment", 1, true, false, 0, 3 },
	{ 72, "vertical_alignment", 1, true, false, 0, 3 },
	{ 73, "autowrap_mode", 1, true, false, 0, 3 },
	{ 74, "label_settings", 1, true, false, 0, kMaxHudResources, kLabelSettings },
	{ 75, "uppercase", 1, true, false, 0, 1 },
	{ 76, "clip_text", 1, true, false, 0, 1 },
	{ 77, "text_overrun_behavior", 1, true, false, 0, 4 },
	{ 78, "max_lines_visible", 1, true, false, -1, 4096 },
	{ 81, "placeholder_text", 0, false, false, 0, 0, kText },
	{ 82, "max_length", 1, true, false, 0, 100000 },
	{ 90, "min_value", 1, false, false, -1e9f, 1e9f },
	{ 91, "max_value", 1, false, false, -1e9f, 1e9f },
	{ 92, "value", 1, false, false, -1e9f, 1e9f },
	{ 93, "step", 1, false, false, 0, 1e9f },
	{ 94, "show_percentage", 1, true, false, 0, 1 },
	{ 95, "fill_mode", 1, true, false, 0, 5 },
	{ 100, "alignment", 1, true, false, 0, 2 },
	{ 101, "vertical", 1, true, false, 0, 1 },
	{ 102, "columns", 1, true, false, 0, 1024 },
	{ 105, "expand_mode", 1, true, false, 0, 5 },
	{ 106, "stretch_mode", 1, true, false, 0, 6 },
	{ 110, "color", 4, false, true, 0, 16 },
	// A 3D prompt's (CbPromptLabel, a Label3D).
	{ 120, "pixel_size", 1, false, false, 0, 100 },
	{ 121, "font_size", 1, true, false, 1, 4096 },
	{ 122, "outline_size", 1, true, false, 0, 1024 },
	{ 123, "outline_modulate", 4, false, true, 0, 16 },
	{ 124, "billboard", 1, true, false, 0, 2 },
	{ 125, "no_depth_test", 1, true, false, 0, 1 },
	{ 126, "fixed_size", 1, true, false, 0, 1 },
	{ 127, "double_sided", 1, true, false, 0, 1 },
	{ 128, "width", 1, false, false, 0, kPixels },
	// Our HUD nodes' (cinderbox_hud.h, cinderbox_text.h; CbRules).
	{ 130, "text_format", 0, false, false, 0, 0, kText },
	{ 131, "conditions", 0, false, false, 0, 0, kTexts },
	{ 132, "choice_field", 0, false, false, 0, 0, kText },
	{ 133, "choices", 0, false, false, 0, 0, kTexts },
	{ 134, "field", 0, false, false, 0, 0, kText },
	{ 135, "target", 0, false, false, 0, 0, kPath },
	{ 136, "property", 0, false, false, 0, 0, kText },
	{ 137, "multiply", 1, false, false, -1e9f, 1e9f },
	{ 138, "add", 1, false, false, -1e9f, 1e9f },
	{ 139, "hides", 1, true, false, 0, 1 },
	{ 140, "of", 1, true, false, 0, 64 },
	{ 141, "rows", 0, false, false, 0, 0, kText },
	{ 142, "item_kind", 0, false, false, 0, 0, kText },
	{ 143, "where", 0, false, false, 0, 0, kTexts },
	{ 144, "sort_by", 0, false, false, 0, 0, kText },
	{ 145, "descending", 1, true, false, 0, 1 },
	{ 146, "max_rows", 1, true, false, 0, 4096 },
	{ 147, "event", 0, false, false, 0, 0, kText },
	{ 148, "seconds", 1, false, false, 0, 3600 },
	{ 149, "nobody_text", 0, false, false, 0, 0, kText },
	{ 150, "action", 0, false, false, 0, 0, kText },
	{ 151, "key", 0, false, false, 0, 0, kText },
	{ 152, "mode", 1, true, false, 0, 64 },
	{ 153, "value", 0, false, false, 0, 0, kText },
	{ 154, "cursor", 1, true, false, 0, 1 },
	{ 155, "opens", 1, true, false, 0, 1 },
	{ 156, "sets", 0, false, false, 0, 0, kTexts },
	{ 157, "intent", 1, true, false, 0, 255 },
	{ 158, "from", 0, false, false, 0, 0, kText },
	{ 159, "mod_intent", 0, false, false, 0, 0, kText },
	{ 160, "intent_a", 0, false, false, 0, 0, kText },
	{ 161, "intent_b", 0, false, false, 0, 0, kText },
	{ 162, "inside", 0, false, false, 0, 0, kPath },
	{ 163, "channel", 0, false, false, 0, 0, kText },
	{ 164, "lines", 1, true, false, 0, 4096 },
	{ 165, "line_format", 0, false, false, 0, 0, kText },
	{ 166, "server_format", 0, false, false, 0, 0, kText },
	{ 167, "sheet", 0, false, false, 0, 0, kSheet },
	{ 168, "height", 1, false, false, -100, 100 },
	{ 169, "progress_field", 0, false, false, 0, 0, kText },
	{ 170, "since_field", 0, false, false, 0, 0, kText },
	{ 171, "duration_field", 0, false, false, 0, 0, kText },
	{ 172, "bar_color", 4, false, true, 0, 16 },
	// (M305.1: a restyle of the game's own HUD keeps the names its script finds, %Stats.)
	{ 180, "unique_name_in_owner", 1, true, false, 0, 1 },
};

const std::vector<FieldSpec> kStyleBoxFields = {
	{ 1, "bg_color", 4, false, true, 0, 16 },
	{ 2, "draw_center", 1, true, false, 0, 1 },
	{ 3, "skew", 2, false, false, -16, 16 },
	{ 4, "border_width_left", 1, true, false, 0, 4096 },
	{ 5, "border_width_top", 1, true, false, 0, 4096 },
	{ 6, "border_width_right", 1, true, false, 0, 4096 },
	{ 7, "border_width_bottom", 1, true, false, 0, 4096 },
	{ 8, "border_color", 4, false, true, 0, 16 },
	{ 9, "border_blend", 1, true, false, 0, 1 },
	{ 10, "corner_radius_top_left", 1, true, false, 0, 4096 },
	{ 11, "corner_radius_top_right", 1, true, false, 0, 4096 },
	{ 12, "corner_radius_bottom_right", 1, true, false, 0, 4096 },
	{ 13, "corner_radius_bottom_left", 1, true, false, 0, 4096 },
	{ 14, "corner_detail", 1, true, false, 1, 20 },
	{ 15, "expand_margin_left", 1, false, false, -4096, 4096 },
	{ 16, "expand_margin_top", 1, false, false, -4096, 4096 },
	{ 17, "expand_margin_right", 1, false, false, -4096, 4096 },
	{ 18, "expand_margin_bottom", 1, false, false, -4096, 4096 },
	{ 19, "shadow_color", 4, false, true, 0, 16 },
	{ 20, "shadow_size", 1, true, false, 0, 4096 },
	{ 21, "shadow_offset", 2, false, false, -4096, 4096 },
	{ 22, "anti_aliasing", 1, true, false, 0, 1 },
	{ 23, "anti_aliasing_size", 1, false, false, 0, 10 },
	{ 24, "content_margin_left", 1, false, false, -1, 4096 },
	{ 25, "content_margin_top", 1, false, false, -1, 4096 },
	{ 26, "content_margin_right", 1, false, false, -1, 4096 },
	{ 27, "content_margin_bottom", 1, false, false, -1, 4096 },
};

const std::vector<FieldSpec> kLabelSettingsFields = {
	{ 1, "line_spacing", 1, false, false, -1000, 1000 },
	{ 2, "font_size", 1, true, false, 1, 4096 },
	{ 3, "font_color", 4, false, true, 0, 16 },
	{ 4, "outline_size", 1, true, false, 0, 1024 },
	{ 5, "outline_color", 4, false, true, 0, 16 },
	{ 6, "shadow_size", 1, true, false, 0, 1024 },
	{ 7, "shadow_color", 4, false, true, 0, 16 },
	{ 8, "shadow_offset", 2, false, false, -1000, 1000 },
};

// The controls (E6): Godot's few the mods' HUDs use, and ours.
const std::vector<ControlKind> kControlKinds = {
	{ 1, "Node" },
	{ 2, "CanvasLayer" },
	{ 3, "Control" },
	{ 4, "Label" },
	{ 5, "Panel" },
	{ 6, "PanelContainer" },
	{ 7, "MarginContainer" },
	{ 8, "VBoxContainer" },
	{ 9, "HBoxContainer" },
	{ 10, "GridContainer" },
	{ 11, "ProgressBar" },
	{ 12, "TextureRect" },
	{ 13, "CenterContainer" },
	{ 14, "ColorRect" },
	{ 32, "CbFieldLabel" },
	{ 33, "CbFieldBinding" },
	{ 34, "CbList" },
	{ 35, "CbKey" },
	{ 36, "CbClick" },
	{ 37, "CbDrag" },
	{ 38, "CbItemIcon" },
	{ 39, "CbPromptLabel" },
	{ 40, "CbTextLog" },
	{ 41, "CbTextEntry" },
	{ 42, "CbRules" },
};

const TrackProperty kTrackProperties[] = {
	{ 1, "visible", 1, true, false, 0, 1 },
	{ 2, "emitting", 1, true, false, 0, 1 },
	{ 3, "position", 3, false, false, -kMaxCoordinate, kMaxCoordinate },
	{ 4, "rotation", 3, false, false, -1000, 1000 },
	{ 5, "scale", 3, false, false, -1000, 1000 },
	{ 6, "light_energy", 1, false, false, 0, 10000 },
	{ 7, "light_color", 3, false, true, 0, 1 },
};

const char* KindWord( FieldKind kind )
{
	switch ( kind )
	{
		case FieldKind::Material:
			return "material";
		case FieldKind::Emitter:
			return "emitter";
		case FieldKind::Light:
			return "light";
		case FieldKind::Control:
			return "control";
		case FieldKind::StyleBox:
			return "style box";
		case FieldKind::LabelSettings:
			return "label settings";
	}
	return "?";
}

// A text field's value: UTF-8, no longer than a HUD's text may be.
bool HudText( const std::string& t )
{
	return t.size() <= kMaxHudText && Utf8( reinterpret_cast<const uint8_t*>( t.data() ), t.size() );
}

// A field list's values: u16 count, each u16 id and its channels; each field once, of the list, in
// its range. `out` gets (id, numbers).
bool ReadFields( Bytes& b, FieldKind kind, std::vector<FieldValue>& out, std::string& why )
{
	const uint16_t count = b.U16();
	if ( b.ok() == false || count > kMaxMaterialFields )
	{
		why = std::string( "a " ) + KindWord( kind ) + " says " + std::to_string( count ) + " fields (at most " + std::to_string( kMaxMaterialFields ) + ")";
		return false;
	}
	std::set<uint16_t> seen;
	for ( uint16_t i = 0; i < count; ++i )
	{
		const uint16_t id = b.U16();
		const FieldSpec* spec = FieldOf( kind, id );
		if ( b.ok() == false || spec == nullptr )
		{
			why = std::string( "a " ) + KindWord( kind ) + " field the list does not have (" + std::to_string( id ) + ")";
			return false;
		}
		if ( seen.insert( id ).second == false )
		{
			why = std::string( "the " ) + KindWord( kind ) + " field " + spec->name + " twice";
			return false;
		}
		FieldValue value;
		value.field = id;
		if ( spec->type == kText || spec->type == kPath || spec->type == kSheet )
		{
			value.text = b.Str16();
			if ( b.ok() == false || HudText( value.text ) == false )
			{
				why = std::string( "the " ) + KindWord( kind ) + " field " + spec->name + ": a text (UTF-8, at most " + std::to_string( kMaxHudText ) + " bytes)";
				return false;
			}
			out.push_back( std::move( value ) );
			continue;
		}
		if ( spec->type == kTexts )
		{
			const uint16_t n = b.U16();
			if ( b.ok() == false || n > kMaxHudTexts )
			{
				why = std::string( "the " ) + KindWord( kind ) + " field " + spec->name + ": " + std::to_string( n ) + " texts (at most " + std::to_string( kMaxHudTexts ) + ")";
				return false;
			}
			for ( uint16_t k = 0; k < n; ++k )
			{
				value.texts.push_back( b.Str16() );
				if ( b.ok() == false || HudText( value.texts.back() ) == false )
				{
					why = std::string( "the " ) + KindWord( kind ) + " field " + spec->name + ": a text (UTF-8, at most " + std::to_string( kMaxHudText ) + " bytes)";
					return false;
				}
			}
			out.push_back( std::move( value ) );
			continue;
		}
		if ( spec->channels == 0 )
		{
			b.U16(); // (a texture chunk's index: textures come with E3)
			why = std::string( "the material field " ) + spec->name + ": textures are not cooked yet (E3)";
			return false;
		}
		for ( size_t c = 0; c < spec->channels; ++c )
		{
			value.numbers[c] = b.F32();
		}
		if ( b.ok() == false )
		{
			why = std::string( "the " ) + KindWord( kind ) + " ends inside its fields";
			return false;
		}
		bool fits = true;
		for ( size_t c = 0; c < spec->channels; ++c )
		{
			const float v = value.numbers[c];
			fits = fits && Within( v, spec->lo, spec->hi ) && ( spec->integral == false || v == std::floor( v ) );
		}
		if ( fits == false )
		{
			why = std::string( "the " ) + KindWord( kind ) + " field " + spec->name + " out of its range";
			return false;
		}
		out.push_back( value );
	}
	return true;
}

void WriteFields( Out& o, FieldKind kind, const std::vector<FieldValue>& fields )
{
	o.U16( uint16_t( fields.size() ) );
	for ( const FieldValue& v : fields )
	{
		o.U16( v.field );
		const FieldSpec* spec = FieldOf( kind, v.field );
		if ( spec != nullptr && ( spec->type == kText || spec->type == kPath || spec->type == kSheet ) )
		{
			o.Str16( v.text );
			continue;
		}
		if ( spec != nullptr && spec->type == kTexts )
		{
			o.U16( uint16_t( std::min<size_t>( v.texts.size(), 65535 ) ) );
			for ( const std::string& t : v.texts )
			{
				o.Str16( t );
			}
			continue;
		}
		if ( spec != nullptr && spec->channels == 0 )
		{
			o.U16( uint16_t( v.numbers[0] ) );
			continue;
		}
		for ( size_t c = 0; c < ( spec != nullptr ? spec->channels : 1 ); ++c )
		{
			o.F32( v.numbers[c] );
		}
	}
}

bool ReadMaterial( const std::vector<uint8_t>& bytes, Material& material, std::string& why )
{
	Bytes b( bytes.data(), bytes.size() );
	material = Material{};
	std::vector<FieldValue> fields;
	if ( ReadFields( b, FieldKind::Material, fields, why ) == false )
	{
		return false;
	}
	for ( const FieldValue& v : fields )
	{
		material.fields.push_back( { MaterialField( v.field ), v.numbers } );
	}
	if ( b.left() != 0 )
	{
		why = "bytes after the material's last field";
		return false;
	}
	return true;
}

// --- Looks ----------------------------------------------------------------------------------------

bool PartName( const std::string& s )
{
	return AllOf( s, "_- ", kMaxName );
}

bool BoneName( const std::string& s )
{
	return AllOf( s, "_-. :", kMaxName );
}

bool TransformFits( const std::array<float, 12>& t )
{
	bool fits = true;
	for ( size_t k = 0; k < 12; ++k )
	{
		fits = fits && Within( t[k], k < 9 ? -1000.0f : -kMaxCoordinate, k < 9 ? 1000.0f : kMaxCoordinate );
	}
	return fits;
}

bool ReadTransform( Bytes& b, std::array<float, 12>& t )
{
	for ( float& f : t )
	{
		f = b.F32();
	}
	return b.ok() && TransformFits( t );
}

bool ReadLook( const std::vector<uint8_t>& bytes, Look& look, std::string& why, uint32_t engineVersion )
{
	Bytes b( bytes.data(), bytes.size() );
	look = Look{};
	const uint16_t count = b.U16();
	const uint8_t flags = b.U8();
	for ( float& f : look.carried )
	{
		f = b.F32();
	}
	if ( b.ok() == false || count == 0 || count > kMaxParts )
	{
		why = "a look says " + std::to_string( count ) + " parts (1 to " + std::to_string( kMaxParts ) + ")";
		return false;
	}
	if ( ( flags & ~7u ) != 0 )
	{
		why = "a look's flag the reader does not know";
		return false;
	}
	look.complete = ( flags & 1u ) != 0;
	look.character = ( flags & 2u ) != 0;
	look.still = ( flags & 4u ) != 0;
	bool carried = true;
	for ( size_t k = 0; k < 12; ++k )
	{
		carried = carried && Within( look.carried[k], k < 9 ? -1000.0f : -kMaxCoordinate, k < 9 ? 1000.0f : kMaxCoordinate );
	}
	if ( carried == false )
	{
		why = "a look's carrying grip that is not a number, or too large";
		return false;
	}
	if ( look.character )
	{
		Character& body = look.body;
		body.driver = b.U8();
		for ( float& f : body.bodyColor )
		{
			f = b.F32();
		}
		const bool pose = ReadTransform( b, body.poseInRoot );
		body.skeletonPart = b.U16();
		const uint16_t bones = b.U16();
		if ( b.ok() == false || ( body.driver & ~7u ) != 0 || pose == false || bones > kMaxBones ||
			 AllWithin( std::vector<float>( body.bodyColor.begin(), body.bodyColor.end() ), 0.0f, 1.0f ) == false )
		{
			why = "a character's driver, colour, pose frame or bone count (at most " + std::to_string( kMaxBones ) + ")";
			return false;
		}
		for ( uint16_t i = 0; i < bones; ++i )
		{
			Bone bone;
			bone.name = b.Str8();
			bone.parent = b.I16();
			const bool rest = ReadTransform( b, bone.rest );
			const bool posed = ReadTransform( b, bone.pose );
			if ( b.ok() == false || BoneName( bone.name ) == false || rest == false || posed == false || bone.parent < -1 || bone.parent >= int( bones ) ||
				 bone.parent == int( i ) )
			{
				why = "bone " + std::to_string( i ) + ": its name, parent, rest or pose";
				return false;
			}
			body.bones.push_back( std::move( bone ) );
		}
		// No bone below itself: from each, its parents end within as many steps as there are bones.
		for ( size_t i = 0; i < body.bones.size(); ++i )
		{
			int at = int( i );
			for ( size_t steps = 0; at >= 0 && steps <= body.bones.size(); ++steps )
			{
				at = body.bones[size_t( at )].parent;
			}
			if ( at >= 0 )
			{
				why = "bone " + std::to_string( i ) + " is below itself";
				return false;
			}
		}
	}
	std::set<std::pair<int, std::string>> names; // (parent, name): a path names one part
	for ( uint16_t i = 0; i < count; ++i )
	{
		Part part;
		const uint8_t kind = b.U8();
		part.name = b.Str8();
		part.parent = b.I16();
		for ( float& f : part.transform )
		{
			f = b.F32();
		}
		part.visible = b.U8() != 0;
		const std::string which = "part " + std::to_string( i ) + ( part.name.empty() ? std::string() : " (" + part.name + ")" ) + ": ";
		if ( b.ok() == false )
		{
			why = which + "the look ends inside it";
			return false;
		}
		if ( kind < uint8_t( PartKind::Node ) || kind > uint8_t( PartKind::Prompt ) )
		{
			why = which + "a kind the list does not have (" + std::to_string( kind ) + ")";
			return false;
		}
		part.kind = PartKind( kind );
		if ( PartName( part.name ) == false )
		{
			why = which + "a name of letters, digits, _, - and spaces, at most " + std::to_string( kMaxName );
			return false;
		}
		if ( part.parent < -1 || part.parent >= int( i ) )
		{
			why = which + "its parent comes after it (or is not a part)";
			return false;
		}
		if ( names.insert( { part.parent, part.name } ).second == false )
		{
			why = which + "a name its parent has twice";
			return false;
		}
		bool transform = true;
		for ( size_t k = 0; k < 9; ++k )
		{
			transform = transform && Within( part.transform[k], -1000.0f, 1000.0f );
		}
		for ( size_t k = 9; k < 12; ++k )
		{
			transform = transform && Within( part.transform[k], -kMaxCoordinate, kMaxCoordinate );
		}
		if ( transform == false )
		{
			why = which + "a transform that is not a number, or too large";
			return false;
		}
		if ( part.kind == PartKind::Mesh )
		{
			part.mesh = b.U16();
			const uint8_t materials = b.U8();
			for ( uint8_t m = 0; m < materials; ++m )
			{
				part.materials.push_back( b.U16() );
			}
			part.castShadow = b.U8();
			part.layers = b.U32();
			const uint8_t meshFlags = b.U8();
			part.skinned = ( meshFlags & 1u ) != 0;
			part.ownMaterials = ( meshFlags & 2u ) != 0;
			if ( b.ok() == false || ( meshFlags & ~3u ) != 0 )
			{
				why = which + "the look ends inside it, or a mesh flag the reader does not know";
				return false;
			}
			if ( part.castShadow > 3 || part.layers == 0 || part.layers > 0xFFFFF )
			{
				why = which + "its shadow (0 to 3) or its layers (1 to 20 of them) out of range";
				return false;
			}
			if ( part.skinned )
			{
				const uint16_t binds = b.U16();
				if ( look.character == false || b.ok() == false || binds == 0 || binds > kMaxBones )
				{
					why = which + "skinned, but not to a character's bones (1 to " + std::to_string( kMaxBones ) + " binds)";
					return false;
				}
				for ( uint16_t k = 0; k < binds; ++k )
				{
					const uint16_t bone = b.U16();
					std::array<float, 12> bind;
					if ( ReadTransform( b, bind ) == false || bone >= look.body.bones.size() )
					{
						why = which + "a bind to a bone the character does not have, or a bind pose that is not one";
						return false;
					}
					part.bindBones.push_back( bone );
					part.bindPoses.push_back( bind );
				}
			}
		}
		else if ( part.kind == PartKind::Bone || part.kind == PartKind::Socket )
		{
			part.bone = b.Str8();
			if ( b.ok() == false || ( BoneName( part.bone ) == false && ( part.kind == PartKind::Bone || part.bone.empty() == false ) ) )
			{
				why = which + "the bone it is on, by its name";
				return false;
			}
		}
		else if ( part.kind == PartKind::Emitter )
		{
			part.drawMesh = b.U16();
			part.drawMaterial = b.U16();
			part.castShadow = b.U8();
			if ( b.ok() == false || part.castShadow > 3 || ReadFields( b, FieldKind::Emitter, part.fields, why ) == false )
			{
				why = which + ( why.empty() ? "its draw pass or shadow" : why );
				return false;
			}
			const uint8_t ramp = b.U8();
			part.rampInterpolation = ramp > 0 ? b.U8() : 0;
			float last = -1.0f;
			for ( uint8_t k = 0; k < ramp; ++k )
			{
				ColorPoint point;
				point.offset = b.F32();
				for ( float& c : point.color )
				{
					c = b.F32();
				}
				if ( b.ok() == false || ramp > 64 || part.rampInterpolation > 2 || Within( point.offset, 0.0f, 1.0f ) == false || point.offset < last ||
					 AllWithin( std::vector<float>( point.color.begin(), point.color.end() ), 0.0f, 16.0f ) == false )
				{
					why = which + "its colour ramp (at most 64 points, in order, offsets 0 to 1, colours 0 to 16)";
					return false;
				}
				last = point.offset;
				part.ramp.push_back( point );
			}
			const uint8_t curve = b.U8();
			if ( curve > 0 )
			{
				part.curveMin = b.F32();
				part.curveMax = b.F32();
			}
			last = -1.0f;
			for ( uint8_t k = 0; k < curve; ++k )
			{
				CurvePoint point;
				point.x = b.F32();
				point.y = b.F32();
				point.left = b.F32();
				point.right = b.F32();
				point.leftMode = b.U8();
				point.rightMode = b.U8();
				const bool range = Within( part.curveMin, -1024.0f, 1024.0f ) && Within( part.curveMax, -1024.0f, 1024.0f ) && part.curveMin < part.curveMax;
				if ( b.ok() == false || curve > 64 || range == false || Within( point.x, 0.0f, 1.0f ) == false || point.x < last ||
					 Within( point.y, part.curveMin, part.curveMax ) == false || Within( point.left, -1e4f, 1e4f ) == false ||
					 Within( point.right, -1e4f, 1e4f ) == false || point.leftMode > 1 || point.rightMode > 1 )
				{
					why = which + "its scale curve (at most 64 points, in order, within its range)";
					return false;
				}
				last = point.x;
				part.curve.push_back( point );
			}
		}
		else if ( part.kind == PartKind::Light )
		{
			part.lightKind = b.U8();
			if ( b.ok() == false || part.lightKind > 1 || ReadFields( b, FieldKind::Light, part.fields, why ) == false )
			{
				why = which + ( why.empty() ? "its kind (omni or spot)" : why );
				return false;
			}
		}
		else if ( part.kind == PartKind::Rules )
		{
			part.sheet = b.Str16();
			if ( b.ok() == false || ChunkNameFits( ChunkKind::Sheet, part.sheet ) == false )
			{
				why = which + "its sheet, by its res:// path";
				return false;
			}
		}
		else if ( part.kind == PartKind::Link )
		{
			part.linkMotion = b.Str8();
			part.linkScene = b.Str16();
			part.linkFrom = b.Str8();
			// (A motion "set/Motion" or none; a scene of the project; a socket's name or none.)
			const bool motion = part.linkMotion.empty() || AllOf( part.linkMotion, "_./- ", kMaxName );
			const bool scene = part.linkScene.rfind( "res://", 0 ) == 0 && RelativePath( part.linkScene.substr( 6 ), ".tscn" );
			const bool from = part.linkFrom.empty() || PartName( part.linkFrom );
			if ( b.ok() == false || motion == false || scene == false || from == false )
			{
				why = which + "its motion, its scene (a res:// path of a .tscn) or its socket";
				return false;
			}
		}
		else if ( part.kind == PartKind::Prompt )
		{
			part.promptAction = b.Str8();
			part.promptObject = b.Str8();
			// (Words a player reads: letters, digits, spaces and a few marks.)
			const char* const marks = " _-.,'!?&()";
			if ( b.ok() == false || AllOf( part.promptAction, marks, 64 ) == false || AllOf( part.promptObject, marks, 64 ) == false )
			{
				why = which + "its words (what E does, to what: letters, digits, spaces)";
				return false;
			}
		}
		else if ( part.kind == PartKind::Player )
		{
			part.playerRoot = b.I16();
			const uint8_t animations = b.U8();
			if ( b.ok() == false || animations > 64 )
			{
				why = which + "its animations (at most 64)";
				return false;
			}
			for ( uint8_t a = 0; a < animations; ++a )
			{
				Animation animation;
				animation.name = b.Str8();
				animation.length = b.F32();
				animation.loop = b.U8();
				const uint16_t tracks = b.U16();
				if ( b.ok() == false || AllOf( animation.name, "_- .", kMaxName ) == false || Within( animation.length, 0.0f, 3600.0f ) == false ||
					 animation.loop > 2 || tracks > 1024 )
				{
					why = which + "an animation's name, length (0 to 3600 s), loop or tracks (at most 1024)";
					return false;
				}
				for ( uint16_t t = 0; t < tracks; ++t )
				{
					Track track;
					track.target = b.Str16();
					track.property = b.U8();
					track.interpolation = b.U8();
					track.update = b.U8();
					const uint16_t keys = b.U16();
					const TrackProperty* property = TrackPropertyOf( track.property );
					bool path = track.target == "." || AllOf( track.target, "_- /", 1024 );
					for ( size_t at = 0, slash; path && at <= track.target.size(); at = slash + 1 )
					{
						slash = track.target.find( '/', at );
						slash = slash == std::string::npos ? track.target.size() : slash;
						path = track.target == "." || PartName( track.target.substr( at, slash - at ) );
					}
					if ( b.ok() == false || property == nullptr || path == false || track.interpolation > 4 || track.update > 2 || keys > 10000 ||
						 size_t( keys ) * ( 8 + 4 * property->channels ) > b.left() )
					{
						why = which + animation.name + ": a track's part, property (of the list), interpolation or keys";
						return false;
					}
					float before = -1.0f;
					for ( uint16_t k = 0; k < keys; ++k )
					{
						const float time = b.F32();
						bool fits = Within( time, 0.0f, animation.length + 0.001f ) && time >= before;
						for ( size_t c = 0; c < property->channels; ++c )
						{
							const float v = b.F32();
							fits = fits && Within( v, property->lo, property->hi ) && ( property->integral == false || v == std::floor( v ) );
							track.values.push_back( v );
						}
						const float transition = b.F32();
						if ( b.ok() == false || fits == false || Within( transition, -1000.0f, 1000.0f ) == false )
						{
							why = which + animation.name + ": a key out of order, past the animation's end, or out of its property's range";
							return false;
						}
						before = time;
						track.times.push_back( time );
						track.transitions.push_back( transition );
					}
					animation.tracks.push_back( std::move( track ) );
				}
				part.animations.push_back( std::move( animation ) );
			}
			if ( engineVersion >= 2 )
			{
				// (The animation it plays when its look is shown: 255 none.)
				const uint8_t autoplay = b.U8();
				if ( b.ok() == false || ( autoplay != 255 && autoplay >= part.animations.size() ) )
				{
					why = which + "the animation it plays when shown (one of its own, or none)";
					return false;
				}
				part.autoplay = autoplay == 255 ? int16_t( -1 ) : int16_t( autoplay );
			}
		}
		look.parts.push_back( std::move( part ) );
	}
	if ( b.left() != 0 )
	{
		why = "bytes after the look's last part";
		return false;
	}
	if ( look.character && look.body.skeletonPart != 0xFFFF && look.body.skeletonPart >= look.parts.size() )
	{
		why = "a character's skeleton is no part of it";
		return false;
	}
	for ( const Part& part : look.parts )
	{
		if ( part.kind == PartKind::Player && ( part.playerRoot < 0 || size_t( part.playerRoot ) >= look.parts.size() ) )
		{
			why = part.name + ": its animations' root is no part of the look";
			return false;
		}
	}
	return true;
}

// --- Sounds ---------------------------------------------------------------------------------------

bool ReadWav( const std::vector<uint8_t>& bytes, Sound& sound, std::string& why )
{
	Bytes b( bytes.data(), bytes.size() );
	char riff[4], wave[4];
	b.Take( riff, 4 );
	const uint32_t riffSize = b.U32();
	b.Take( wave, 4 );
	if ( b.ok() == false || std::memcmp( riff, "RIFF", 4 ) != 0 || std::memcmp( wave, "WAVE", 4 ) != 0 || uint64_t( riffSize ) + 8 > bytes.size() )
	{
		why = "not a WAV file (RIFF, WAVE, its size)";
		return false;
	}
	bool format = false, data = false;
	uint16_t blockAlign = 0;
	uint32_t byteRate = 0;
	while ( b.left() >= 8 && data == false )
	{
		char id[4];
		b.Take( id, 4 );
		const uint32_t size = b.U32();
		if ( size > b.left() )
		{
			why = "a WAV chunk past the file's end";
			return false;
		}
		if ( std::memcmp( id, "fmt ", 4 ) == 0 )
		{
			if ( size < 16 || format )
			{
				why = "a WAV's format chunk, once and whole";
				return false;
			}
			Bytes f( bytes.data() + b.at(), size );
			sound.format = f.U16();
			sound.channels = f.U16();
			sound.rate = f.U32();
			byteRate = f.U32();
			blockAlign = f.U16();
			sound.bitsPerSample = f.U16();
			const bool pcm = sound.format == 1 && ( sound.bitsPerSample == 8 || sound.bitsPerSample == 16 || sound.bitsPerSample == 24 );
			const bool real = sound.format == 3 && sound.bitsPerSample == 32;
			if ( ( pcm || real ) == false || sound.channels < 1 || sound.channels > 2 || sound.rate < 4000 || sound.rate > kMaxSoundRate ||
				 blockAlign != sound.channels * ( sound.bitsPerSample / 8 ) || byteRate != sound.rate * blockAlign )
			{
				why = "a WAV of PCM (8, 16 or 24 bits) or 32-bit float, mono or stereo, 4000 to " + std::to_string( kMaxSoundRate ) + " Hz";
				return false;
			}
			format = true;
		}
		else if ( std::memcmp( id, "data", 4 ) == 0 )
		{
			if ( format == false || size % blockAlign != 0 )
			{
				why = "a WAV's data before its format, or not in whole frames";
				return false;
			}
			const uint64_t ms = uint64_t( size / blockAlign ) * 1000 / sound.rate;
			if ( ms > kMaxSoundMilliseconds )
			{
				why = "a sound longer than " + std::to_string( kMaxSoundMilliseconds / 1000 ) + " s";
				return false;
			}
			sound.milliseconds = uint32_t( ms );
			sound.dataOffset = uint32_t( b.at() );
			sound.dataBytes = size;
			data = true;
		}
		b.Skip( size + ( size & 1 ) > b.left() ? b.left() : size + ( size & 1 ) ); // (chunks are word aligned)
	}
	if ( data == false )
	{
		why = "a WAV with no data";
		return false;
	}
	return true;
}

// --- Ozz ------------------------------------------------------------------------------------------

bool ReadOzz( const std::vector<uint8_t>& bytes, std::string& why )
{
	// ozz's own archive, a skeleton or a clip, checked whole before ozz's reader may read it (the
	// server's and the game's: anim_set.cpp, which checks it again).
	return anim::CheckOzz( bytes.data(), bytes.size(), why ) != anim::OzzKind::None;
}

// --- The pack -------------------------------------------------------------------------------------


// --- HUDs (M304) ----------------------------------------------------------------------------------

// A node path from a control: names, "." and "..", climbing no higher than `depth` (the HUD's root).
bool HudPath( const std::string& path, int depth )
{
	if ( path.empty() || path[0] == '/' || path.size() > kMaxChunkName )
	{
		return false;
	}
	int climbs = 0;
	bool named = false;
	size_t at = 0;
	while ( at <= path.size() )
	{
		const size_t slash = std::min( path.find( '/', at ), path.size() );
		const std::string part = path.substr( at, slash - at );
		if ( part == ".." )
		{
			if ( named || ++climbs > depth )
			{
				return false; // (down, then up again; or above the root)
			}
		}
		else if ( part != "." )
		{
			if ( PartName( part ) == false )
			{
				return false;
			}
			named = true;
		}
		at = slash + 1;
	}
	return true;
}

bool ReadHud( const std::vector<uint8_t>& bytes, Hud& hud, std::string& why )
{
	Bytes b( bytes.data(), bytes.size() );
	hud = Hud{};
	const uint16_t resources = b.U16();
	if ( b.ok() == false || resources > kMaxHudResources )
	{
		why = "a HUD says " + std::to_string( resources ) + " style resources (at most " + std::to_string( kMaxHudResources ) + ")";
		return false;
	}
	for ( uint16_t i = 0; i < resources; ++i )
	{
		HudResource r;
		r.kind = b.U8();
		if ( b.ok() == false || ( r.kind != HudResource::kStyleBoxFlat && r.kind != HudResource::kLabelSettings ) )
		{
			why = "a HUD's resource " + std::to_string( i ) + " of a kind the reader does not know";
			return false;
		}
		if ( ReadFields( b, r.kind == HudResource::kStyleBoxFlat ? FieldKind::StyleBox : FieldKind::LabelSettings, r.fields, why ) == false )
		{
			return false;
		}
		hud.resources.push_back( std::move( r ) );
	}
	const uint16_t count = b.U16();
	if ( b.ok() == false || count == 0 || count > kMaxControls )
	{
		why = "a HUD says " + std::to_string( count ) + " controls (1 to " + std::to_string( kMaxControls ) + ")";
		return false;
	}
	std::vector<int> depth;
	std::set<std::pair<int, std::string>> names;
	for ( uint16_t i = 0; i < count; ++i )
	{
		Control c;
		c.kind = b.U8();
		c.name = b.Str8();
		c.parent = b.I16();
		const std::string which = "a HUD's control " + std::to_string( i ) + ": ";
		if ( b.ok() == false )
		{
			why = "a HUD ends inside its controls";
			return false;
		}
		if ( ControlKindOf( c.kind ) == nullptr )
		{
			why = which + "a kind the list does not have (" + std::to_string( c.kind ) + ")";
			return false;
		}
		if ( PartName( c.name ) == false )
		{
			why = which + "a name of letters, digits, _, - and spaces, at most " + std::to_string( kMaxName );
			return false;
		}
		if ( ( i == 0 ) != ( c.parent == -1 ) || c.parent >= int( i ) )
		{
			why = which + "its parent comes after it, or the root is not first";
			return false;
		}
		if ( names.insert( { c.parent, c.name } ).second == false )
		{
			why = which + "a name its parent has twice";
			return false;
		}
		if ( ReadFields( b, FieldKind::Control, c.fields, why ) == false )
		{
			return false;
		}
		depth.push_back( c.parent < 0 ? 0 : depth[size_t( c.parent )] + 1 );
		for ( const FieldValue& v : c.fields )
		{
			const FieldSpec* spec = FieldOf( FieldKind::Control, v.field );
			// (A resource's index: a whole number in [0, kMaxHudResources], its spec's range; any other
			// field's numbers are not indices and may be negative.)
			const size_t index = spec->type == kStyle || spec->type == kLabelSettings ? size_t( v.numbers[0] ) : 0;
			if ( spec->type == kStyle && ( index >= hud.resources.size() || hud.resources[index].kind != HudResource::kStyleBoxFlat ) )
			{
				why = which + spec->name + " names no style box of the HUD";
				return false;
			}
			if ( spec->type == kLabelSettings && ( index >= hud.resources.size() || hud.resources[index].kind != HudResource::kLabelSettings ) )
			{
				why = which + spec->name + " names no label settings of the HUD";
				return false;
			}
			if ( spec->type == kPath && HudPath( v.text, depth.back() ) == false )
			{
				why = which + spec->name + ": a path of names from it, climbing no higher than the HUD";
				return false;
			}
			if ( spec->type == kSheet && ( v.text.rfind( "res://", 0 ) != 0 || RelativePath( v.text.substr( 6 ), ".cbsheet" ) == false ) )
			{
				why = which + "its sheet: a res:// path of a .cbsheet";
				return false;
			}
		}
		hud.controls.push_back( std::move( c ) );
	}
	if ( b.left() != 0 )
	{
		why = "bytes after a HUD's last control";
		return false;
	}
	return true;
}

// --- Budgets --------------------------------------------------------------------------------------

void Count( const Chunk& chunk, Budgets& b )
{
	if ( const Mesh* mesh = std::get_if<Mesh>( &chunk.read ) )
	{
		for ( const Surface& s : mesh->surfaces )
		{
			b.vertices += s.vertexCount;
			b.triangles += uint32_t( s.indices.empty() ? s.vertexCount / 3 : s.indices.size() / 3 );
		}
	}
	else if ( const Look* look = std::get_if<Look>( &chunk.read ) )
	{
		b.parts += uint32_t( look->parts.size() );
	}
	else if ( const Sound* sound = std::get_if<Sound>( &chunk.read ) )
	{
		b.soundMilliseconds += sound->milliseconds;
	}
	else if ( const Hud* hud = std::get_if<Hud>( &chunk.read ) )
	{
		b.parts += uint32_t( hud->controls.size() ); // (a HUD's controls count as parts)
	}
}

// What a chunk is, read (its kind's checks), into chunk.read.
bool ReadChunk( Chunk& chunk, std::string& why, uint32_t engineVersion )
{
	switch ( chunk.kind )
	{
		case ChunkKind::SimCfg:
		case ChunkKind::Sheet:
			if ( chunk.bytes.size() > kMaxTextBytes || Utf8( chunk.bytes.data(), chunk.bytes.size() ) == false )
			{
				why = "not UTF-8 text (or longer than " + std::to_string( kMaxTextBytes >> 20 ) + " MB)";
				return false;
			}
			return true;
		case ChunkKind::Ozz:
			return ReadOzz( chunk.bytes, why );
		case ChunkKind::Mesh:
		{
			Mesh mesh;
			if ( ReadMesh( chunk.bytes, mesh, why ) == false )
			{
				return false;
			}
			chunk.read = std::move( mesh );
			return true;
		}
		case ChunkKind::Material:
		{
			Material material;
			if ( ReadMaterial( chunk.bytes, material, why ) == false )
			{
				return false;
			}
			chunk.read = std::move( material );
			return true;
		}
		case ChunkKind::Look:
		{
			Look look;
			if ( ReadLook( chunk.bytes, look, why, engineVersion ) == false )
			{
				return false;
			}
			chunk.read = std::move( look );
			return true;
		}
		case ChunkKind::Sound:
		{
			Sound sound;
			if ( ReadWav( chunk.bytes, sound, why ) == false )
			{
				return false;
			}
			chunk.read = sound;
			return true;
		}
		case ChunkKind::Pack:
			// (M305: nothing of a package goes through a Godot loader any more.)
			why = "a Godot pack: packages carry none since M305 (publish it again)";
			return false;
		case ChunkKind::Hud:
		{
			Hud hud;
			if ( ReadHud( chunk.bytes, hud, why ) == false )
			{
				return false;
			}
			chunk.read = std::move( hud );
			return true;
		}
	}
	why = "a chunk of a kind the reader does not know";
	return false;
}

} // namespace

const char* ChunkKindName( ChunkKind kind )
{
	switch ( kind )
	{
		case ChunkKind::SimCfg:
			return "simcfg";
		case ChunkKind::Ozz:
			return "ozz";
		case ChunkKind::Sheet:
			return "sheet";
		case ChunkKind::Mesh:
			return "mesh";
		case ChunkKind::Material:
			return "material";
		case ChunkKind::Look:
			return "look";
		case ChunkKind::Sound:
			return "sound";
		case ChunkKind::Pack:
			return "pack";
		case ChunkKind::Hud:
			return "hud";
	}
	return "?";
}

const char* MaterialFieldName( MaterialField field )
{
	const FieldSpec* spec = FieldOf( FieldKind::Material, uint16_t( field ) );
	return spec != nullptr ? spec->name : "?";
}

const std::vector<FieldSpec>& FieldList( FieldKind kind )
{
	switch ( kind )
	{
		case FieldKind::Material:
			return kMaterialFields;
		case FieldKind::Emitter:
			return kEmitterFields;
		case FieldKind::Light:
			return kLightFields;
		case FieldKind::Control:
			return kControlFields;
		case FieldKind::StyleBox:
			return kStyleBoxFields;
		case FieldKind::LabelSettings:
			return kLabelSettingsFields;
	}
	return kLightFields;
}

std::vector<const FieldSpec*> FieldsNamed( FieldKind kind, const std::string& name )
{
	std::vector<const FieldSpec*> out;
	for ( const FieldSpec& spec : FieldList( kind ) )
	{
		if ( name == spec.name )
		{
			out.push_back( &spec );
		}
	}
	return out;
}

const std::vector<ControlKind>& ControlKinds()
{
	return kControlKinds;
}

const ControlKind* ControlKindOf( uint8_t id )
{
	for ( const ControlKind& k : kControlKinds )
	{
		if ( k.id == id )
		{
			return &k;
		}
	}
	return nullptr;
}

const ControlKind* ControlKindNamed( const std::string& name )
{
	for ( const ControlKind& k : kControlKinds )
	{
		if ( name == k.name )
		{
			return &k;
		}
	}
	return nullptr;
}

const FieldSpec* FieldOf( FieldKind kind, uint16_t id )
{
	for ( const FieldSpec& spec : FieldList( kind ) )
	{
		if ( spec.id == id )
		{
			return &spec;
		}
	}
	return nullptr;
}

const TrackProperty* TrackPropertyOf( uint8_t id )
{
	for ( const TrackProperty& p : kTrackProperties )
	{
		if ( p.id == id )
		{
			return &p;
		}
	}
	return nullptr;
}

const TrackProperty* TrackPropertyNamed( const std::string& name )
{
	for ( const TrackProperty& p : kTrackProperties )
	{
		if ( name == p.name )
		{
			return &p;
		}
	}
	return nullptr;
}

const char* PartKindName( PartKind kind )
{
	switch ( kind )
	{
		case PartKind::Node:
			return "node";
		case PartKind::Mesh:
			return "mesh";
		case PartKind::Bone:
			return "bone";
		case PartKind::Socket:
			return "socket";
		case PartKind::Emitter:
			return "emitter";
		case PartKind::Light:
			return "light";
		case PartKind::Rules:
			return "rules";
		case PartKind::Player:
			return "player";
		case PartKind::Link:
			return "link";
		case PartKind::Prompt:
			return "prompt";
	}
	return "?";
}

bool Read( const uint8_t* data, size_t size, Package& out, std::string& why )
{
	out = Package{};
	why.clear();
	auto fail = [&]( const std::string& reason ) {
		why = reason;
		out = Package{};
		return false;
	};
	if ( data == nullptr || size < 12 )
	{
		return fail( "not a package (too short)" );
	}
	if ( size > kMaxPackageBytes )
	{
		return fail( "a package larger than " + std::to_string( kMaxPackageBytes >> 20 ) + " MB" );
	}
	Bytes file( data, size );
	char magic[4];
	file.Take( magic, 4 );
	const uint32_t version = file.U32();
	const uint32_t manifestSize = file.U32();
	if ( std::memcmp( magic, "CBPK", 4 ) != 0 )
	{
		return fail( "not a package (no CBPK)" );
	}
	if ( version != kFormatVersion )
	{
		return fail( "a package of format " + std::to_string( version ) + " (this game reads " + std::to_string( kFormatVersion ) + ")" );
	}
	if ( manifestSize > kMaxManifestBytes || manifestSize > file.left() )
	{
		return fail( "its manifest's size is past the file's end (or past " + std::to_string( kMaxManifestBytes >> 10 ) + " KB)" );
	}

	// The manifest: everything about the chunks, before a byte of them is read.
	Bytes m( data + file.at(), manifestSize );
	out.engineVersion = m.U32();
	out.mod = m.Str8();
	const uint16_t chunks = m.U16();
	if ( m.ok() == false )
	{
		return fail( "the manifest ends inside its header" );
	}
	if ( out.engineVersion == 0 || out.engineVersion > kEngineVersion )
	{
		return fail( "cooked for a newer game (" + std::to_string( out.engineVersion ) + ", this one reads " + std::to_string( kEngineVersion ) + ")" );
	}
	if ( ModName( out.mod ) == false )
	{
		return fail( "its mod's name (a to z, digits, _; at most " + std::to_string( kMaxModName ) + ")" );
	}
	if ( chunks > kMaxChunks )
	{
		return fail( std::to_string( chunks ) + " chunks (at most " + std::to_string( kMaxChunks ) + ")" );
	}
	struct Entry
	{
		ChunkKind kind;
		std::string name;
		uint64_t size;
		uint8_t sha[32];
	};
	std::vector<Entry> entries;
	uint64_t total = 0;
	std::set<std::pair<uint8_t, std::string>> names;
	for ( uint16_t i = 0; i < chunks; ++i )
	{
		Entry e;
		const uint8_t kind = m.U8();
		e.name = m.Str16();
		e.size = m.U64();
		m.Take( e.sha, 32 );
		if ( m.ok() == false )
		{
			return fail( "the manifest ends inside chunk " + std::to_string( i ) );
		}
		if ( kind < uint8_t( ChunkKind::SimCfg ) || kind > uint8_t( ChunkKind::Hud ) )
		{
			return fail( "chunk " + std::to_string( i ) + ": a kind the reader does not know (" + std::to_string( kind ) + ")" );
		}
		e.kind = ChunkKind( kind );
		if ( ChunkNameFits( e.kind, e.name ) == false )
		{
			return fail( "chunk " + std::to_string( i ) + ": its name \"" + e.name.substr( 0, 64 ) + "\" (" + ChunkKindName( e.kind ) + ")" );
		}
		if ( names.insert( { kind, e.name } ).second == false )
		{
			return fail( std::string( "two " ) + ChunkKindName( e.kind ) + " chunks named " + e.name );
		}
		if ( e.size > kMaxChunkBytes )
		{
			return fail( e.name + ": a chunk larger than " + std::to_string( kMaxChunkBytes >> 20 ) + " MB" );
		}
		total += e.size;
		entries.push_back( std::move( e ) );
	}
	const uint16_t reads = m.U16();
	if ( m.ok() == false || reads > kMaxReads )
	{
		return fail( "the names it reads: " + std::to_string( reads ) + " (at most " + std::to_string( kMaxReads ) + ")" );
	}
	for ( uint16_t i = 0; i < reads; ++i )
	{
		NameRead r;
		const uint8_t what = m.U8();
		r.name = m.Str8();
		if ( m.ok() == false || what < uint8_t( ReadKind::Field ) || what > uint8_t( ReadKind::ItemKind ) || AllOf( r.name, "_.", kMaxName ) == false )
		{
			return fail( "a name it reads (" + std::to_string( i ) + ")" );
		}
		r.what = ReadKind( what );
		out.reads.push_back( std::move( r ) );
	}
	Budgets said;
	said.triangles = m.U32();
	said.vertices = m.U32();
	said.textureBytes = m.U32();
	said.soundMilliseconds = m.U32();
	said.parts = m.U32();
	if ( m.ok() == false || m.left() != 0 )
	{
		return fail( "the manifest's budgets, and nothing after them" );
	}
	if ( total != file.left() - manifestSize )
	{
		return fail( "its chunks' sizes (" + std::to_string( total ) + " bytes) are not what follows the manifest (" +
					 std::to_string( file.left() - manifestSize ) + ")" );
	}

	// The chunks: each its hash, then its kind's checks.
	const uint8_t* at = data + file.at() + manifestSize;
	for ( Entry& e : entries )
	{
		uint8_t sha[32];
		Sha256( at, size_t( e.size ), sha );
		if ( std::memcmp( sha, e.sha, 32 ) != 0 )
		{
			return fail( e.name + ": its bytes are not the ones its hash names" );
		}
		Chunk chunk;
		chunk.kind = e.kind;
		chunk.name = e.name;
		chunk.bytes.assign( at, at + e.size );
		at += e.size;
		std::string reason;
		if ( ReadChunk( chunk, reason, out.engineVersion ) == false )
		{
			return fail( e.name + " (" + ChunkKindName( e.kind ) + "): " + reason );
		}
		out.chunks.push_back( std::move( chunk ) );
	}

	// A HUD's sheets (its CbRules controls'): sheets of the package (M304).
	for ( const Chunk& chunk : out.chunks )
	{
		const Hud* hud = std::get_if<Hud>( &chunk.read );
		for ( size_t c = 0; hud != nullptr && c < hud->controls.size(); ++c )
		{
			for ( const FieldValue& v : hud->controls[c].fields )
			{
				const FieldSpec* spec = FieldOf( FieldKind::Control, v.field );
				if ( spec != nullptr && spec->type == kSheet && std::none_of( out.chunks.begin(), out.chunks.end(), [&]( const Chunk& other ) {
						 return other.kind == ChunkKind::Sheet && other.name == v.text;
					 } ) )
				{
					return fail( chunk.name + ": " + hud->controls[c].name + "'s sheet " + v.text + " is not in the package" );
				}
			}
		}
	}

	// What chunks name: a look's meshes and materials, each a chunk of that kind, as many materials as
	// the mesh has surfaces at most. (After every chunk is read: a look may name a later one.)
	for ( const Chunk& chunk : out.chunks )
	{
		const Look* look = std::get_if<Look>( &chunk.read );
		if ( look == nullptr )
		{
			continue;
		}
		for ( const Part& part : look->parts )
		{
			auto isMesh = [&]( uint16_t c ) { return c < out.chunks.size() && std::holds_alternative<Mesh>( out.chunks[c].read ); };
			auto isMaterial = [&]( uint16_t c ) { return c < out.chunks.size() && std::holds_alternative<Material>( out.chunks[c].read ); };
			if ( part.kind == PartKind::Emitter && ( ( part.drawMesh != kNoChunk && isMesh( part.drawMesh ) == false ) ||
													 ( part.drawMaterial != kNoChunk && isMaterial( part.drawMaterial ) == false ) ) )
			{
				return fail( chunk.name + ": " + part.name + "'s draw pass names a chunk of another kind" );
			}
			if ( part.kind == PartKind::Link && std::none_of( out.chunks.begin(), out.chunks.end(), [&]( const Chunk& c ) {
					 return c.kind == ChunkKind::Look && c.name == part.linkScene;
				 } ) )
			{
				return fail( chunk.name + ": " + part.name + "'s scene " + part.linkScene + " is not a look of the package" );
			}
			if ( part.kind == PartKind::Rules && std::none_of( out.chunks.begin(), out.chunks.end(), [&]( const Chunk& c ) {
					 return c.kind == ChunkKind::Sheet && c.name == part.sheet;
				 } ) )
			{
				return fail( chunk.name + ": " + part.name + "'s sheet " + part.sheet + " is not in the package" );
			}
			if ( part.kind != PartKind::Mesh )
			{
				continue;
			}
			const Mesh* mesh = part.mesh < out.chunks.size() ? std::get_if<Mesh>( &out.chunks[part.mesh].read ) : nullptr;
			if ( mesh == nullptr )
			{
				return fail( chunk.name + ": " + part.name + " names a mesh that is no mesh chunk (" + std::to_string( part.mesh ) + ")" );
			}
			if ( part.materials.size() > mesh->surfaces.size() )
			{
				return fail( chunk.name + ": " + part.name + " has more materials than its mesh has surfaces" );
			}
			if ( part.skinned && mesh->boneCount > part.bindBones.size() )
			{
				return fail( chunk.name + ": " + part.name + "'s mesh names more bones than it has binds" );
			}
			for ( uint16_t material : part.materials )
			{
				if ( material != kNoChunk && ( material >= out.chunks.size() || std::holds_alternative<Material>( out.chunks[material].read ) == false ) )
				{
					return fail( chunk.name + ": " + part.name + " names a material that is no material chunk (" + std::to_string( material ) + ")" );
				}
			}
		}
	}

	// What it uses: as its manifest says, and within the package's caps.
	const Budgets used = BudgetsOf( out );
	if ( used.vertices > kMaxPackageVertices )
	{
		return fail( std::to_string( used.vertices ) + " vertices (a package has at most " + std::to_string( kMaxPackageVertices ) + ")" );
	}
	if ( !( used == said ) )
	{
		return fail( "its manifest's budgets are not what its chunks hold" );
	}
	out.budgets = said;
	return true;
}

Budgets BudgetsOf( const Package& item )
{
	Budgets b;
	for ( const Chunk& chunk : item.chunks )
	{
		if ( std::holds_alternative<std::monostate>( chunk.read ) && ( chunk.kind == ChunkKind::Mesh || chunk.kind == ChunkKind::Look || chunk.kind == ChunkKind::Sound || chunk.kind == ChunkKind::Hud ) )
		{
			// (A chunk given as bytes only, the writer's: read for what it uses; one that is not right
			// uses nothing, and the reader refuses it anyway.)
			Chunk copy;
			copy.kind = chunk.kind;
			copy.bytes = chunk.bytes;
			std::string ignored;
			if ( ReadChunk( copy, ignored, item.engineVersion ) )
			{
				Count( copy, b );
			}
			continue;
		}
		Count( chunk, b );
	}
	return b;
}

std::vector<uint8_t> Write( const Package& item )
{
	Out manifest;
	manifest.U32( item.engineVersion );
	manifest.Str8( item.mod );
	manifest.U16( uint16_t( std::min<size_t>( item.chunks.size(), 65535 ) ) );
	for ( const Chunk& chunk : item.chunks )
	{
		manifest.U8( uint8_t( chunk.kind ) );
		manifest.Str16( chunk.name );
		manifest.U64( chunk.bytes.size() );
		uint8_t sha[32];
		Sha256( chunk.bytes.data(), chunk.bytes.size(), sha );
		manifest.Raw( sha, 32 );
	}
	manifest.U16( uint16_t( std::min<size_t>( item.reads.size(), 65535 ) ) );
	for ( const NameRead& r : item.reads )
	{
		manifest.U8( uint8_t( r.what ) );
		manifest.Str8( r.name );
	}
	const Budgets b = BudgetsOf( item );
	manifest.U32( b.triangles );
	manifest.U32( b.vertices );
	manifest.U32( b.textureBytes );
	manifest.U32( b.soundMilliseconds );
	manifest.U32( b.parts );

	Out file;
	file.Raw( "CBPK", 4 );
	file.U32( kFormatVersion );
	file.U32( uint32_t( manifest.bytes.size() ) );
	file.Raw( manifest.bytes.data(), manifest.bytes.size() );
	for ( const Chunk& chunk : item.chunks )
	{
		file.Raw( chunk.bytes.data(), chunk.bytes.size() );
	}
	return std::move( file.bytes );
}

std::vector<uint8_t> EncodeMesh( const Mesh& mesh )
{
	Out o;
	o.U16( mesh.boneCount );
	o.U16( uint16_t( mesh.surfaces.size() ) );
	for ( const Surface& s : mesh.surfaces )
	{
		o.U8( s.format );
		o.U32( s.vertexCount );
		o.U32( uint32_t( s.indices.size() ) );
		auto floats = [&]( const std::vector<float>& v ) {
			for ( float f : v )
			{
				o.F32( f );
			}
		};
		floats( s.positions );
		floats( s.normals );
		floats( s.tangents );
		floats( s.uv );
		floats( s.uv2 );
		floats( s.colors );
		for ( uint16_t bone : s.bones )
		{
			o.U16( bone );
		}
		floats( s.weights );
		for ( uint32_t i : s.indices )
		{
			o.U32( i );
		}
		for ( float f : s.aabb )
		{
			o.F32( f );
		}
	}
	return std::move( o.bytes );
}

std::vector<uint8_t> EncodeMaterial( const Material& material )
{
	Out o;
	std::vector<FieldValue> fields;
	for ( const MaterialValue& v : material.fields )
	{
		fields.push_back( { uint16_t( v.field ), v.numbers } );
	}
	WriteFields( o, FieldKind::Material, fields );
	return std::move( o.bytes );
}

std::vector<uint8_t> EncodeLook( const Look& look, uint32_t engineVersion )
{
	Out o;
	o.U16( uint16_t( look.parts.size() ) );
	o.U8( uint8_t( ( look.complete ? 1 : 0 ) | ( look.character ? 2 : 0 ) | ( look.still ? 4 : 0 ) ) );
	auto transform = [&]( const std::array<float, 12>& t ) {
		for ( float f : t )
		{
			o.F32( f );
		}
	};
	transform( look.carried );
	if ( look.character )
	{
		o.U8( look.body.driver );
		for ( float f : look.body.bodyColor )
		{
			o.F32( f );
		}
		transform( look.body.poseInRoot );
		o.U16( look.body.skeletonPart );
		o.U16( uint16_t( look.body.bones.size() ) );
		for ( const Bone& bone : look.body.bones )
		{
			o.Str8( bone.name );
			o.U16( uint16_t( bone.parent ) );
			transform( bone.rest );
			transform( bone.pose );
		}
	}
	for ( const Part& p : look.parts )
	{
		o.U8( uint8_t( p.kind ) );
		o.Str8( p.name );
		o.U16( uint16_t( p.parent ) );
		for ( float f : p.transform )
		{
			o.F32( f );
		}
		o.U8( p.visible ? 1 : 0 );
		if ( p.kind == PartKind::Mesh )
		{
			o.U16( p.mesh );
			o.U8( uint8_t( std::min<size_t>( p.materials.size(), 255 ) ) );
			for ( size_t m = 0; m < p.materials.size() && m < 255; ++m )
			{
				o.U16( p.materials[m] );
			}
			o.U8( p.castShadow );
			o.U32( p.layers );
			o.U8( uint8_t( ( p.skinned ? 1 : 0 ) | ( p.ownMaterials ? 2 : 0 ) ) );
			if ( p.skinned )
			{
				o.U16( uint16_t( p.bindBones.size() ) );
				for ( size_t k = 0; k < p.bindBones.size(); ++k )
				{
					o.U16( p.bindBones[k] );
					transform( k < p.bindPoses.size() ? p.bindPoses[k] : std::array<float, 12>{ 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 } );
				}
			}
		}
		else if ( p.kind == PartKind::Bone || p.kind == PartKind::Socket )
		{
			o.Str8( p.bone );
		}
		else if ( p.kind == PartKind::Emitter )
		{
			o.U16( p.drawMesh );
			o.U16( p.drawMaterial );
			o.U8( p.castShadow );
			WriteFields( o, FieldKind::Emitter, p.fields );
			o.U8( uint8_t( std::min<size_t>( p.ramp.size(), 255 ) ) );
			if ( p.ramp.empty() == false )
			{
				o.U8( p.rampInterpolation );
			}
			for ( size_t k = 0; k < p.ramp.size() && k < 255; ++k )
			{
				o.F32( p.ramp[k].offset );
				for ( float c : p.ramp[k].color )
				{
					o.F32( c );
				}
			}
			o.U8( uint8_t( std::min<size_t>( p.curve.size(), 255 ) ) );
			if ( p.curve.empty() == false )
			{
				o.F32( p.curveMin );
				o.F32( p.curveMax );
			}
			for ( size_t k = 0; k < p.curve.size() && k < 255; ++k )
			{
				const CurvePoint& c = p.curve[k];
				o.F32( c.x );
				o.F32( c.y );
				o.F32( c.left );
				o.F32( c.right );
				o.U8( c.leftMode );
				o.U8( c.rightMode );
			}
		}
		else if ( p.kind == PartKind::Light )
		{
			o.U8( p.lightKind );
			WriteFields( o, FieldKind::Light, p.fields );
		}
		else if ( p.kind == PartKind::Rules )
		{
			o.Str16( p.sheet );
		}
		else if ( p.kind == PartKind::Link )
		{
			o.Str8( p.linkMotion );
			o.Str16( p.linkScene );
			o.Str8( p.linkFrom );
		}
		else if ( p.kind == PartKind::Prompt )
		{
			o.Str8( p.promptAction );
			o.Str8( p.promptObject );
		}
		else if ( p.kind == PartKind::Player )
		{
			o.U16( uint16_t( p.playerRoot ) );
			o.U8( uint8_t( std::min<size_t>( p.animations.size(), 255 ) ) );
			for ( const Animation& a : p.animations )
			{
				o.Str8( a.name );
				o.F32( a.length );
				o.U8( a.loop );
				o.U16( uint16_t( a.tracks.size() ) );
				for ( const Track& t : a.tracks )
				{
					o.Str16( t.target );
					o.U8( t.property );
					o.U8( t.interpolation );
					o.U8( t.update );
					o.U16( uint16_t( t.times.size() ) );
					const TrackProperty* property = TrackPropertyOf( t.property );
					const size_t channels = property != nullptr ? property->channels : 1;
					for ( size_t k = 0; k < t.times.size(); ++k )
					{
						o.F32( t.times[k] );
						for ( size_t c = 0; c < channels; ++c )
						{
							o.F32( k * channels + c < t.values.size() ? t.values[k * channels + c] : 0.0f );
						}
						o.F32( k < t.transitions.size() ? t.transitions[k] : 1.0f );
					}
				}
			}
			if ( engineVersion >= 2 )
			{
				o.U8( p.autoplay >= 0 ? uint8_t( p.autoplay ) : uint8_t( 255 ) );
			}
		}
	}
	return std::move( o.bytes );
}

std::vector<uint8_t> EncodeHud( const Hud& hud )
{
	Out o;
	o.U16( uint16_t( hud.resources.size() ) );
	for ( const HudResource& r : hud.resources )
	{
		o.U8( r.kind );
		WriteFields( o, r.kind == HudResource::kStyleBoxFlat ? FieldKind::StyleBox : FieldKind::LabelSettings, r.fields );
	}
	o.U16( uint16_t( hud.controls.size() ) );
	for ( const Control& c : hud.controls )
	{
		o.U8( c.kind );
		o.Str8( c.name );
		o.U16( uint16_t( c.parent ) );
		WriteFields( o, FieldKind::Control, c.fields );
	}
	return std::move( o.bytes );
}

std::string Describe( const Package& item )
{
	std::ostringstream s;
	s << "mod " << item.mod << ", cooked for " << item.engineVersion << ": " << item.chunks.size() << " chunks; " << item.budgets.triangles
	  << " triangles, " << item.budgets.vertices << " vertices, " << item.budgets.parts << " parts, " << item.budgets.soundMilliseconds
	  << " ms of sound\n";
	for ( size_t i = 0; i < item.chunks.size(); ++i )
	{
		const Chunk& c = item.chunks[i];
		s << "  " << i << "  " << ChunkKindName( c.kind ) << "  " << c.name << "  " << c.bytes.size() << " bytes";
		if ( const Mesh* mesh = std::get_if<Mesh>( &c.read ) )
		{
			s << ", " << mesh->surfaces.size() << " surfaces";
		}
		else if ( const Material* material = std::get_if<Material>( &c.read ) )
		{
			s << ",";
			for ( const MaterialValue& v : material->fields )
			{
				s << " " << MaterialFieldName( v.field );
			}
		}
		else if ( const Look* look = std::get_if<Look>( &c.read ) )
		{
			s << ", " << look->parts.size() << " parts";
		}
		else if ( const Sound* sound = std::get_if<Sound>( &c.read ) )
		{
			s << ", " << sound->channels << " ch " << sound->rate << " Hz " << sound->bitsPerSample << " bits, " << sound->milliseconds << " ms";
		}
		else if ( const Hud* hud = std::get_if<Hud>( &c.read ) )
		{
			s << ", " << hud->controls.size() << " controls, " << hud->resources.size() << " styles";
		}
		s << "\n";
	}
	for ( const NameRead& r : item.reads )
	{
		static const char* kWhat[] = { "?", "field", "event", "action", "status", "item" };
		s << "  reads " << kWhat[size_t( r.what ) < 6 ? size_t( r.what ) : 0] << " " << r.name << "\n";
	}
	return s.str();
}

} // namespace cb::package
