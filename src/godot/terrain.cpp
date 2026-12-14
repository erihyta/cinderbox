#include "terrain.h"

#include "map.h"
#include "scene_values.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <utility>

using namespace godot;

namespace cb::gd::terrain
{

namespace
{

const char kNode[] = "Terrain3D";
const char kRegion[] = "Terrain3DRegion";
const char kHeld[] = "cb_regions"; // on the node, until it is ready
// Places are a grid of so many regions a side around the middle.
constexpr int32_t kMostPlaces = 32;

bool SizeFits( int64_t size )
{
	return size >= 64 && size <= 2048 && ( size & ( size - 1 ) ) == 0;
}

bool PlaceFits( const Vector2i& place )
{
	return place.x >= -kMostPlaces / 2 && place.x < kMostPlaces / 2 && place.y >= -kMostPlaces / 2 && place.y < kMostPlaces / 2;
}

// A picture of numbers, one a pixel (the plugin saves heights at half precision when told to).
Ref<Image> Numbers( const Variant& held, int64_t size )
{
	Ref<Image> picture = held;
	if ( picture.is_null() || picture->get_width() != size || picture->get_height() != size )
	{
		return Ref<Image>();
	}
	if ( picture->get_format() != Image::FORMAT_RF )
	{
		picture = picture->duplicate();
		picture->convert( Image::FORMAT_RF );
	}
	return picture->get_format() == Image::FORMAT_RF ? picture : Ref<Image>();
}

// What the plugin paints in a point's 32 bits: whether it is a hole.
bool IsHole( uint32_t painted )
{
	return ( painted & 0x4u ) != 0;
}

// How the world around the regions is drawn: near their outer edges the ground runs to its level, so what is
// solid does too. (The plugin's own sum, Terrain3DData::get_modified_height.)
struct Around
{
	bool blends = true;
	float level = 0.0f;
	float blend = 0.25f;
};

Around AroundOf( Node* terrain )
{
	Around around;
	Object* material = terrain->get( "material" );
	if ( material == nullptr )
	{
		return around; // (what the plugin gives a terrain with none)
	}
	around.blends = int64_t( material->get( "world_background" ) ) != 0;
	const Dictionary values = material->get( "_shader_parameters" );
	auto number = [&]( const char* name, float otherwise ) {
		const Variant value = values.get( name, values.get( StringName( name ), Variant() ) );
		return value.get_type() == Variant::FLOAT || value.get_type() == Variant::INT ? float( double( value ) ) : otherwise;
	};
	around.level = number( "ground_level", around.level );
	around.blend = number( "region_blend", around.blend );
	return around;
}

struct Ground
{
	int size = 0; // a region's points a side
	std::map<std::pair<int, int>, std::pair<PackedByteArray, PackedByteArray>> regions; // heights, what is painted
	Around around;

	bool Has( int x, int z ) const
	{
		return regions.count( { x, z } ) != 0;
	}

	// The ground at a point of the whole grid; not a number where there is none.
	float At( int x, int z ) const
	{
		const int rx = int( std::floor( double( x ) / size ) ), rz = int( std::floor( double( z ) / size ) );
		auto found = regions.find( { rx, rz } );
		if ( found == regions.end() )
		{
			return NAN;
		}
		const size_t at = ( size_t( z - rz * size ) * size_t( size ) + size_t( x - rx * size ) ) * 4;
		float height;
		uint32_t painted = 0;
		std::memcpy( &height, found->second.first.ptr() + at, 4 );
		if ( found->second.second.is_empty() == false )
		{
			std::memcpy( &painted, found->second.second.ptr() + at, 4 );
		}
		if ( IsHole( painted ) || std::isfinite( height ) == false )
		{
			return NAN;
		}
		return around.blends ? Blended( x, z, height ) : height;
	}

	float Blended( int x, int z, float height ) const
	{
		// (Nothing to blend with: the point's region and all around it are there.)
		const double u = double( x ) / size - 0.5011, v = double( z ) / size - 0.5011;
		const double floorU = std::floor( u ), floorV = std::floor( v );
		const double a = Has( int( floorU ), int( floorV ) + 1 ), b = Has( int( floorU ) + 1, int( floorV ) + 1 );
		const double c = Has( int( floorU ) + 1, int( floorV ) ), d = Has( int( floorU ), int( floorV ) );
		if ( a + b + c + d == 4.0 )
		{
			return height;
		}
		const double steep = 2.0 + 126.0 * ( 1.0 - around.blend );
		auto weight = [&]( double f ) {
			f = std::clamp( f, 1e-8, 1.0 - 1e-8 );
			return 1.0 / ( 1.0 + std::exp( steep * std::log( ( 1.0 - f ) / f ) ) );
		};
		const double wu = weight( u - floorU ), wv = weight( v - floorV );
		const double there = ( d + ( c - d ) * wu ) * ( 1.0 - wv ) + ( a + ( b - a ) * wu ) * wv;
		const double t = std::clamp( ( 1.0 - there ) * 2.0, 0.0, 1.0 );
		return float( height + ( around.level - height ) * ( t * t * ( 3.0 - 2.0 * t ) ) );
	}
};

// Regions side by side, all of them there, that make one height field.
struct Span
{
	int lowX, lowZ, highX, highZ;
};

// As few as hold them all, none more than `across` a side.
std::vector<Span> SpansOf( const Ground& ground, int across )
{
	auto block = [&]( int place ) { return int( std::floor( double( place ) / across ) ); };
	std::vector<Span> spans;
	for ( int z = -kMostPlaces / 2; z < kMostPlaces / 2; ++z )
	{
		for ( int x = -kMostPlaces / 2; x < kMostPlaces / 2; ++x )
		{
			if ( ground.Has( x, z ) == false )
			{
				continue;
			}
			Span row{ x, z, x, z };
			while ( ground.Has( row.highX + 1, z ) && block( row.highX + 1 ) == block( x ) )
			{
				row.highX += 1;
			}
			x = row.highX;
			// (The row before it, the same from end to end: one with it.)
			auto above = std::find_if( spans.begin(), spans.end(), [&]( const Span& s ) {
				return s.lowX == row.lowX && s.highX == row.highX && s.highZ == z - 1 && block( s.lowZ ) == block( z );
			} );
			if ( above != spans.end() )
			{
				above->highZ = z;
			}
			else
			{
				spans.push_back( row );
			}
		}
	}
	return spans;
}

// The node is ready: its regions are the plugin's now. (Earlier it has nowhere to put them; and the size of a
// region goes first, or they come in with no heights.)
void Settle( Object* object )
{
	auto* terrain = Object::cast_to<Node>( object );
	if ( terrain == nullptr || terrain->has_meta( kHeld ) == false )
	{
		return;
	}
	const Array regions = terrain->get_meta( kHeld );
	terrain->remove_meta( kHeld );
	Object* data = terrain->call( "get_data" );
	if ( data == nullptr || regions.is_empty() )
	{
		return;
	}
	terrain->call( "change_region_size", Object::cast_to<Resource>( regions[0] )->get( "region_size" ) );
	for ( int64_t i = 0; i < regions.size(); ++i )
	{
		data->call( "add_region", regions[i], false );
	}
	data->call( "update_maps" );
	data->call( "calc_height_range", true );
	if ( Object* plants = terrain->call( "get_instancer" ) )
	{
		plants->call( "update_mmis" );
	}
	// (Its viewport for finding what is under the mouse is the editor's: the game never asks.)
	if ( auto* mouse = Object::cast_to<SubViewport>( terrain->get_node_or_null( "MouseViewport" ) ) )
	{
		mouse->set_update_mode( SubViewport::UPDATE_DISABLED );
	}
	// Its ground is finer near the camera: the game's. (Left to find one itself, it keeps the first it meets.)
	if ( Viewport* view = terrain->get_viewport(); view != nullptr && view->get_camera_3d() != nullptr )
	{
		terrain->call( "set_camera", view->get_camera_3d() );
	}
}

} // namespace

bool Is( const Object* node )
{
	return node != nullptr && node->get_class() == String( kNode );
}

std::vector<Ref<Resource>> RegionsOf( Node* terrain, String& why )
{
	why = String();
	std::vector<Ref<Resource>> regions;
	const String folder = terrain->get( "data_directory" );
	if ( folder.is_empty() )
	{
		why = "it has no data directory: give it one (Terrain3D's data_directory), and save the scene";
		return regions;
	}
	PackedStringArray files = DirAccess::get_files_at( folder );
	files.sort();
	int64_t size = 0;
	for ( const String& file : files )
	{
		if ( file.begins_with( "terrain3d" ) == false || file.ends_with( ".res" ) == false )
		{
			continue;
		}
		// (Not the one the editor holds: what is saved is what is baked.)
		const Ref<Resource> region = ResourceLoader::get_singleton()->load( folder.path_join( file ), kRegion, ResourceLoader::CACHE_MODE_IGNORE );
		const Vector2i place = scenes::Kinds()->class_call_static( "Terrain3DUtil", "filename_to_location", file );
		if ( region.is_null() || region->get_class() != String( kRegion ) || PlaceFits( place ) == false )
		{
			why = folder.path_join( file ) + String( " is no region of a terrain" );
			return {};
		}
		region->set( "location", place );
		const int64_t its = region->get( "region_size" );
		if ( SizeFits( its ) == false || ( size != 0 && its != size ) )
		{
			why = folder.path_join( file ) + String( ": a region of " ) + String::num_int64( its ) + " points a side, where another has " + String::num_int64( size );
			return {};
		}
		size = its;
		regions.push_back( region );
	}
	if ( regions.empty() )
	{
		why = "its data directory (" + folder + ") has no region: add one with Terrain3D's tools, and save the scene";
	}
	return regions;
}

package::TextureFormat FormatOf( Object* region, const String& property, const Ref<Image>& picture, bool& drop )
{
	drop = false;
	if ( region->get_class() != String( kRegion ) )
	{
		return package::TextureFormat::Rgba8;
	}
	if ( property == String( "height_map" ) )
	{
		return package::TextureFormat::Heights;
	}
	if ( property == String( "control_map" ) )
	{
		return package::TextureFormat::Bits;
	}
	if ( property == String( "color_map" ) )
	{
		const Ref<Image> compressed = region->get( "compressed_color_map" );
		drop = compressed.is_valid();
		if ( drop == false && picture->get_format() == Image::FORMAT_RGBA8 )
		{
			// (White all over: what the plugin makes where there is none.)
			const PackedByteArray pixels = picture->get_data();
			const uint8_t* p = pixels.ptr();
			drop = true;
			for ( int64_t i = 4; drop && i < int64_t( picture->get_width() ) * picture->get_height() * 4; ++i )
			{
				drop = p[i] == p[i - 4];
			}
			drop = drop && p[0] == 255 && p[1] == 255 && p[2] == 255 && ( p[3] == 127 || p[3] == 128 );
		}
	}
	return package::TextureFormat::Rgba8;
}

std::vector<BakedShape> ShapesOf( Node* terrain, String& why )
{
	std::vector<BakedShape> shapes;
	Ground ground;
	for ( const Ref<Resource>& region : RegionsOf( terrain, why ) )
	{
		ground.size = int( int64_t( region->get( "region_size" ) ) );
		const Vector2i place = region->get( "location" );
		const Ref<Image> heights = Numbers( region->get( "height_map" ), ground.size );
		const Ref<Image> painted = Numbers( region->get( "control_map" ), ground.size );
		if ( heights.is_null() )
		{
			why = "its region " + String( Variant( place ) ) + " has no heights";
			return {};
		}
		ground.regions[{ place.x, place.y }] = { heights->get_data(), painted.is_valid() ? painted->get_data() : PackedByteArray() };
	}
	if ( why.is_empty() == false )
	{
		return {};
	}
	ground.around = AroundOf( terrain );
	const float spacing = float( double( terrain->get( "vertex_spacing" ) ) );

	for ( const Span& span : SpansOf( ground, std::max( 1, int( kMapHeightFieldSideLimit - 1 ) / ground.size ) ) )
	{
		// The last points of one field are the first of the next, where there is one; the ground ends at a
		// region's last point where there is none.
		bool nextX = false, nextZ = false;
		for ( int z = span.lowZ; z <= span.highZ + 1; ++z )
		{
			nextX |= ground.Has( span.highX + 1, z );
		}
		for ( int x = span.lowX; x <= span.highX + 1; ++x )
		{
			nextZ |= ground.Has( x, span.highZ + 1 );
		}
		const int startX = span.lowX * ground.size, startZ = span.lowZ * ground.size;
		const int pointsX = ( span.highX - span.lowX + 1 ) * ground.size + ( nextX ? 1 : 0 );
		const int pointsZ = ( span.highZ - span.lowZ + 1 ) * ground.size + ( nextZ ? 1 : 0 );

		// The plugin draws a cell's two triangles along its other diagonal than Box3D does: so the field is
		// turned a quarter, its columns along -Z and its rows along X.
		BakedShape shape;
		shape.kind = ShapeKind::HeightField;
		shape.half = Vector3( 1, 1, 1 );
		shape.countX = pointsZ;
		shape.countZ = pointsX;
		shape.scale = Vector3( spacing, 1, spacing );
		shape.at.basis = Basis( Vector3( 0, 1, 0 ), real_t( Math_PI * 0.5 ) );
		shape.at.origin = Vector3( float( startX ) * spacing, 0, float( startZ + pointsZ - 1 ) * spacing );
		shape.heights.reserve( size_t( pointsX ) * size_t( pointsZ ) );
		for ( int x = 0; x < pointsX; ++x )
		{
			for ( int column = 0; column < pointsZ; ++column )
			{
				shape.heights.push_back( ground.At( startX + x, startZ + pointsZ - 1 - column ) );
			}
		}
		shapes.push_back( std::move( shape ) );
	}
	return shapes;
}

void Compare( Node* terrain, Node* built, const String& path, PackedStringArray& out )
{
	String why;
	const std::vector<Ref<Resource>> regions = RegionsOf( terrain, why );
	const Array held = built->get_meta( kHeld, Array() );
	if ( int64_t( regions.size() ) != held.size() )
	{
		out.push_back( path + String( ": " ) + String::num_int64( int64_t( regions.size() ) ) + " regions, built " + String::num_int64( held.size() ) );
		return;
	}
	for ( size_t i = 0; i < regions.size(); ++i )
	{
		const Ref<Resource>& a = regions[i];
		const Ref<Resource> b = held[int64_t( i )];
		const String which = path + String( ": its region " ) + String( Variant( a->get( "location" ) ) );
		const int64_t size = a->get( "region_size" );
		if ( a->get( "location" ) != b->get( "location" ) || size != int64_t( b->get( "region_size" ) ) )
		{
			out.push_back( which + String( " is another's" ) );
			continue;
		}
		const Ref<Image> x = Numbers( a->get( "height_map" ), size ), y = Numbers( b->get( "height_map" ), size );
		const PackedByteArray p = x.is_valid() ? x->get_data() : PackedByteArray(), q = y.is_valid() ? y->get_data() : PackedByteArray();
		float apart = p.size() == q.size() ? 0.0f : INFINITY;
		for ( int64_t k = 0; k + 4 <= std::min( p.size(), q.size() ); k += 4 )
		{
			float from, to;
			std::memcpy( &from, p.ptr() + k, 4 );
			std::memcpy( &to, q.ptr() + k, 4 );
			apart = std::max( apart, std::fabs( package::OnGrid( from ) - to ) );
		}
		if ( apart > 0.0f )
		{
			out.push_back( which + String( ": its heights are apart by " ) + String::num( apart ) );
		}
		const Ref<Image> painted = Numbers( a->get( "control_map" ), size ), again = Numbers( b->get( "control_map" ), size );
		if ( painted.is_valid() && ( again.is_null() || painted->get_data() != again->get_data() ) )
		{
			out.push_back( which + String( ": what is painted on it" ) );
		}
		if ( scenes::Same( a->get( "instances" ), b->get( "instances" ) ) == false )
		{
			out.push_back( which + String( ": its plants" ) );
		}
	}
}

void Number( Array& assets )
{
	std::set<int64_t> numbers;
	for ( int64_t i = 0; i < assets.size(); ++i )
	{
		const auto* asset = Object::cast_to<Resource>( assets[i] );
		if ( asset == nullptr || asset->get_class().begins_with( "Terrain3D" ) == false )
		{
			return;
		}
		if ( const int64_t its = asset->get( "id" ); its >= 0 && its < assets.size() )
		{
			numbers.insert( its );
		}
	}
	for ( int64_t i = 0; i < assets.size() && int64_t( numbers.size() ) != assets.size(); ++i )
	{
		Object::cast_to<Resource>( assets[i] )->set( "id", i );
	}
}

String Hold( Node* terrain, const Array& regions )
{
	// (The plugin reads no folder here, makes no collision, and keeps the textures it was given.)
	terrain->set( "data_directory", String() );
	terrain->set( "collision_mode", 0 );
	terrain->set( "free_editor_textures", false );
	Array fit;
	String why;
	int64_t size = 0;
	std::set<std::pair<int, int>> places;
	for ( int64_t i = 0; i < regions.size() && fit.size() < int64_t( kMostPlaces ) * kMostPlaces; ++i )
	{
		const Ref<Resource> region = regions[i];
		if ( region.is_null() || region->get_class() != String( kRegion ) )
		{
			why = "one that is none";
			continue;
		}
		const int64_t its = region->get( "region_size" );
		const Vector2i place = region->get( "location" );
		// (One size for all, a place each, and its heights: the plugin trusts those it is given.)
		if ( SizeFits( its ) == false || ( size != 0 && its != size ) || PlaceFits( place ) == false || places.count( { place.x, place.y } ) != 0 ||
			 Numbers( region->get( "height_map" ), its ).is_null() || Numbers( region->get( "control_map" ), its ).is_null() )
		{
			why = "the one at " + String( Variant( place ) ) + " (its size, its place or its heights)";
			continue;
		}
		size = its;
		places.insert( { place.x, place.y } );
		fit.push_back( region );
	}
	terrain->set_meta( kHeld, fit );
	terrain->connect( "ready", callable_mp_static( &Settle ).bind( terrain ), Object::CONNECT_ONE_SHOT );
	return why.is_empty() ? String() : "its regions: " + why;
}

} // namespace cb::gd::terrain
