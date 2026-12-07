#include "character_package.h"

#include "package_cook.h"
#include "map.h"
#include "sha256.h"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace cb
{

std::shared_ptr<const CharacterAsset> BuiltInCharacter()
{
	auto character = std::make_shared<CharacterAsset>();
	auto set = anim::AnimSet::CreateProcedural();
	character->hitboxes = anim::DefaultHitboxes();
	std::string warnings;
	anim::BindHitboxes( character->hitboxes, *set, warnings );
	character->animations = std::move( set );
	return character;
}

namespace
{

// The baked files of a character (anim.cfg, the .ozz files, hitboxes.cfg), wherever they are read from.
std::shared_ptr<const CharacterAsset> LoadCharacter( const anim::FileReader& read, const std::string& name, const std::string& where,
													 std::string& error, std::string& warnings )
{
	auto character = std::make_shared<CharacterAsset>();
	character->name = name;
	std::unique_ptr<anim::AnimSet> set = anim::AnimSet::Load( read, name, error, warnings );
	if ( set == nullptr )
	{
		error = "character " + name + ": " + error;
		return nullptr;
	}
	std::string hitboxText;
	if ( read( "hitboxes.cfg", hitboxText ) == false )
	{
		error = "character " + name + " has no " + where + "hitboxes.cfg";
		return nullptr;
	}
	if ( anim::ParseHitboxes( hitboxText, character->hitboxes, error ) == false )
	{
		error = "character " + name + ": " + error;
		return nullptr;
	}
	anim::BindHitboxes( character->hitboxes, *set, warnings );
	if ( character->hitboxes.boxes.empty() )
	{
		error = "character " + name + " has no hitboxes on its skeleton";
		return nullptr;
	}
	character->animations = std::move( set );
	return character;
}

// A chunk's bytes by its name (simulation files and ozz archives): null when the package has none.
const cb::package::Chunk* FindChunk( const cb::package::Package& item, const std::string& name )
{
	for ( const cb::package::Chunk& chunk : item.chunks )
	{
		if ( ( chunk.kind == cb::package::ChunkKind::SimCfg || chunk.kind == cb::package::ChunkKind::Ozz ) && chunk.name == name )
		{
			return &chunk;
		}
	}
	return nullptr;
}

// The files under `folder` (with its /), for anim::AnimSet::Load and the character's hitboxes.
anim::FileReader FolderOf( const cb::package::Package& item, const std::string& folder )
{
	return [&item, folder]( const std::string& file, std::string& out ) {
		const cb::package::Chunk* chunk = FindChunk( item, folder + file );
		if ( chunk == nullptr )
		{
			return false;
		}
		out.assign( chunk->bytes.begin(), chunk->bytes.end() );
		return true;
	};
}

std::string Text( const cb::package::Chunk& chunk )
{
	return std::string( chunk.bytes.begin(), chunk.bytes.end() );
}

bool Ends( const std::string& s, const char* tail )
{
	const size_t n = std::strlen( tail );
	return s.size() >= n && s.compare( s.size() - n, n, tail ) == 0;
}

// One items/<kind>.cfg as a LookItem (its body is read where the body is needed: ParseItemShape).
LookItem ParseLookItem( const std::string& kind, const std::string& text )
{
	LookItem item;
	item.kind = kind;
	std::istringstream lines( text );
	std::string line;
	while ( std::getline( lines, line ) )
	{
		std::istringstream words( line );
		std::string key, name;
		if ( !( words >> key ) || key[0] == '#' )
		{
			continue;
		}
		if ( key == "property" )
		{
			float value = 0.0f;
			if ( words >> name >> value )
			{
				item.properties[name] = value;
			}
		}
		else if ( key == "pack" )
		{
			words >> item.pack;
		}
		else if ( key == "holster" )
		{
			words >> item.holster;
		}
		else if ( key == "motions" )
		{
			item.motions = true;
		}
		else if ( key == "usekey" )
		{
			words >> item.useKey;
		}
		else if ( key == "field" )
		{
			LookItem::Field field;
			if ( words >> field.name >> field.type >> field.value )
			{
				std::string shared;
				field.shared = ( words >> shared ) && shared == "shared";
				item.fields.push_back( field );
			}
		}
	}
	return item;
}

} // namespace

std::string PackagePath( const std::string& workshopDir, const ModPackage& item )
{
	return ( std::filesystem::path( workshopDir ) / item.mod / ( item.sha256 + ".cbpackage" ) ).string();
}

std::shared_ptr<const cb::package::Package> LoadPackage( const std::string& workshopDir, const ModPackage& item, std::string& error )
{
	const std::string path = PackagePath( workshopDir, item );
	std::ifstream in( path, std::ios::binary );
	if ( in.good() == false )
	{
		error = "no package at " + path;
		return nullptr;
	}
	std::error_code ec;
	if ( std::filesystem::file_size( path, ec ) > cb::package::kMaxPackageBytes )
	{
		error = path + " is larger than a package may be";
		return nullptr;
	}
	const std::vector<uint8_t> bytes( ( std::istreambuf_iterator<char>( in ) ), std::istreambuf_iterator<char>() );
	const std::string sha = Sha256Hex( bytes.data(), bytes.size() );
	if ( sha != item.sha256 )
	{
		error = path + " is not the package the manifest names (sha256 " + sha + ", expected " + item.sha256 + ")";
		return nullptr;
	}
	auto read = std::make_shared<cb::package::Package>();
	std::string why;
	if ( cb::package::Read( bytes.data(), bytes.size(), *read, why ) == false )
	{
		error = path + " was refused: " + why;
		return nullptr;
	}
	return read;
}

std::shared_ptr<const cb::package::Package> CookFolderPackage( const std::string& dir, const std::string& mod, std::string& error )
{
	cb::package::Package cooked;
	std::vector<uint8_t> bytes;
	auto read = std::make_shared<cb::package::Package>();
	if ( cb::package::CookFolder( dir, mod, cooked, error ) == false || cb::package::Cook( cooked, bytes, error, read.get() ) == false )
	{
		error = dir + ": " + error;
		return nullptr;
	}
	return read;
}

std::shared_ptr<const CharacterAsset> LoadCharacterPackage( const cb::package::Package& item, const std::string& name, std::string& error,
														std::string& warnings )
{
	const std::string folder = "characters/" + name + "/";
	return LoadCharacter( FolderOf( item, folder ), name, folder, error, warnings );
}

std::shared_ptr<const CharacterAsset> LoadCharacterFolder( const std::string& dir, const std::string& name, std::string& error,
														   std::string& warnings )
{
	return LoadCharacter( anim::DiskReader( dir ), name, dir + "/", error, warnings );
}

std::shared_ptr<const anim::AnimSet> LoadAnimPack( const cb::package::Package& item, const std::string& pack, std::string& error,
													   std::string& warnings )
{
	return anim::AnimSet::Load( FolderOf( item, "anim/" + pack + "/" ), pack, error, warnings );
}

bool ParseItemShape( const std::string& text, ItemShape& out, std::string& error, ItemProperties* properties )
{
	ItemShape shape;
	ItemProperties found;
	bool haveShape = false;
	bool haveHalf = false;
	std::istringstream lines( text );
	std::string line;
	while ( std::getline( lines, line ) )
	{
		std::istringstream words( line );
		std::string key;
		if ( !( words >> key ) || key[0] == '#' )
		{
			continue;
		}
		if ( key == "shape" )
		{
			std::string kind;
			words >> kind;
			if ( kind != "box" && kind != "sphere" )
			{
				error = "shape must be box or sphere, not \"" + kind + "\"";
				return false;
			}
			shape.kind = kind == "sphere" ? 1 : 0;
			haveShape = true;
		}
		else if ( key == "half" || key == "center" )
		{
			Float3 v;
			if ( !( words >> v.x >> v.y >> v.z ) )
			{
				error = key + " needs three numbers";
				return false;
			}
			( key == "half" ? shape.half : shape.center ) = v;
			haveHalf |= key == "half";
		}
		else if ( key == "part" )
		{
			// part <box|sphere|capsule|hull> <half x y z> <centre x y z> <turn x y z w> [<points> <x y z>...]
			// (a hull's points, in the part's own frame)
			std::string kind;
			ItemPart part;
			float v[10];
			words >> kind;
			const char* const kinds[] = { "box", "sphere", "capsule", "hull" };
			part.kind = 255;
			for ( uint8_t k = 0; k < 4; ++k )
			{
				part.kind = kind == kinds[k] ? k : part.kind;
			}
			if ( part.kind == 255 || !( words >> v[0] >> v[1] >> v[2] >> v[3] >> v[4] >> v[5] >> v[6] >> v[7] >> v[8] >> v[9] ) )
			{
				error = "a part is box, sphere, capsule or hull, then its half size, centre and turn (x y z w)";
				return false;
			}
			part.half = { v[0], v[1], v[2] };
			part.center = { v[3], v[4], v[5] };
			for ( int k = 0; k < 4; ++k )
			{
				part.turn[k] = v[6 + k];
			}
			if ( part.kind == 3 )
			{
				size_t count = 0;
				if ( !( words >> count ) || count < 4 || count > kItemHullPointLimit )
				{
					error = "a hull part needs 4 to " + std::to_string( kItemHullPointLimit ) + " points";
					return false;
				}
				for ( size_t k = 0; k < count; ++k )
				{
					Float3 point;
					if ( !( words >> point.x >> point.y >> point.z ) )
					{
						error = "a hull part has fewer points than it says";
						return false;
					}
					part.points.push_back( point );
				}
			}
			if ( shape.parts.size() >= kItemPartLimit )
			{
				error = "an item has at most " + std::to_string( kItemPartLimit ) + " parts";
				return false;
			}
			shape.parts.push_back( std::move( part ) );
		}
		else if ( key == "mass" )
		{
			if ( !( words >> shape.mass ) )
			{
				error = "mass needs a number";
				return false;
			}
		}
		else if ( key == "rolling" || key == "drag" )
		{
			if ( !( words >> ( key == "rolling" ? shape.rolling : shape.drag ) ) )
			{
				error = key + " needs a number";
				return false;
			}
		}
		else if ( key == "friction" || key == "bounce" )
		{
			if ( !( words >> ( key == "friction" ? shape.friction : shape.restitution ) ) )
			{
				error = key + " needs a number";
				return false;
			}
		}
		else if ( key == "turn" )
		{
			// turn <qx qy qz qw>: the body in the frame the item is carried in
			float q[4];
			if ( !( words >> q[0] >> q[1] >> q[2] >> q[3] ) )
			{
				error = "turn needs a rotation (x y z w)";
				return false;
			}
			float length = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
			if ( std::isfinite( length ) == false || length < 0.9f || length > 1.1f )
			{
				error = "the body's turn is not a rotation";
				return false;
			}
			for ( int k = 0; k < 4; ++k )
			{
				shape.turn[k] = q[k];
			}
		}
		else if ( key == "grip" )
		{
			// grip <x y z> <qx qy qz qw> <0: the wrist goes there; 1: and the hand takes the rotation;
			// 2: the hand stays where the animation has it, the place is not used>
			float g[7];
			int align = 0;
			if ( !( words >> g[0] >> g[1] >> g[2] >> g[3] >> g[4] >> g[5] >> g[6] >> align ) )
			{
				error = "grip needs a position, a rotation (x y z w) and 0, 1 or 2";
				return false;
			}
			float turn = g[3] * g[3] + g[4] * g[4] + g[5] * g[5] + g[6] * g[6];
			for ( int k = 0; k < 3; ++k )
			{
				if ( std::isfinite( g[k] ) == false || g[k] < -2.0f || g[k] > 2.0f )
				{
					error = "the grip must be within 2 m of the carrying hand";
					return false;
				}
			}
			if ( std::isfinite( turn ) == false || turn < 0.9f || turn > 1.1f )
			{
				error = "the grip's rotation is not a rotation";
				return false;
			}
			if ( align < 0 || align > 2 )
			{
				error = "grip ends with 0, 1 or 2";
				return false;
			}
			shape.grip = uint8_t( 1 + align );
			shape.gripPosition = { g[0], g[1], g[2] };
			for ( int k = 0; k < 4; ++k )
			{
				shape.gripRotation[k] = g[3 + k];
			}
		}
		else if ( key == "property" )
		{
			std::string name;
			float value = 0.0f;
			if ( !( words >> name >> value ) || std::isfinite( value ) == false )
			{
				error = "a property needs a name and a number";
				return false;
			}
			found[name] = value;
		}
	}
	auto sane = []( float f, float lo, float hi ) { return std::isfinite( f ) && f >= lo && f <= hi; };
	if ( shape.parts.empty() == false )
	{
		// A body of parts sits at the item's frame; its one shape is the box that holds them.
		b3Vec3 bounds = { 0.005f, 0.005f, 0.005f };
		auto reach = [&]( b3Vec3 p ) {
			bounds = { std::max( bounds.x, std::fabs( p.x ) ), std::max( bounds.y, std::fabs( p.y ) ), std::max( bounds.z, std::fabs( p.z ) ) };
		};
		for ( const ItemPart& part : shape.parts )
		{
			const b3Vec3 c = { part.center.x, part.center.y, part.center.z };
			const b3Vec3 h = { part.half.x, part.half.y, part.half.z };
			const float length = part.turn[0] * part.turn[0] + part.turn[1] * part.turn[1] + part.turn[2] * part.turn[2] + part.turn[3] * part.turn[3];
			const bool boxy = part.kind == 0 || part.kind == 3;
			if ( sane( length, 0.9f, 1.1f ) == false || sane( h.x, 0.005f, 4.0f ) == false ||
				 ( boxy && ( sane( h.y, 0.005f, 4.0f ) == false || sane( h.z, 0.005f, 4.0f ) == false ) ) ||
				 ( part.kind == 2 && sane( h.y, 0.0f, 4.0f ) == false ) || sane( c.x, -4.0f, 4.0f ) == false ||
				 sane( c.y, -4.0f, 4.0f ) == false || sane( c.z, -4.0f, 4.0f ) == false )
			{
				error = "a part's size must be between 0.005 and 4 m, its centre within 4 m, its turn a rotation";
				return false;
			}
			const b3Quat q = b3NormalizeQuat( { { part.turn[0], part.turn[1], part.turn[2] }, part.turn[3] } );
			std::vector<b3Vec3> corners;
			if ( part.kind == 0 || part.kind == 3 )
			{
				for ( int k = 0; k < 8; ++k )
				{
					corners.push_back( { k & 1 ? h.x : -h.x, k & 2 ? h.y : -h.y, k & 4 ? h.z : -h.z } );
				}
			}
			else
			{
				const float r = h.x, y = part.kind == 2 ? h.y + h.x : h.x;
				for ( int k = 0; k < 8; ++k )
				{
					corners.push_back( { k & 1 ? r : -r, k & 2 ? y : -y, k & 4 ? r : -r } );
				}
			}
			for ( const b3Vec3& corner : corners )
			{
				reach( b3Add( c, b3RotateVector( q, corner ) ) );
			}
			if ( part.kind == 3 )
			{
				std::vector<b3Vec3> hull;
				for ( const Float3& p : part.points )
				{
					if ( sane( p.x, -4.0f, 4.0f ) == false || sane( p.y, -4.0f, 4.0f ) == false || sane( p.z, -4.0f, 4.0f ) == false )
					{
						error = "a hull part's points must be within 4 m";
						return false;
					}
					hull.push_back( { p.x, p.y, p.z } );
				}
				if ( MapHullBuilds( hull ) == false )
				{
					error = "a hull part's points make no solid (they lie in a plane)";
					return false;
				}
			}
		}
		shape.kind = 0;
		shape.half = { std::min( bounds.x, 4.0f ), std::min( bounds.y, 4.0f ), std::min( bounds.z, 4.0f ) };
		shape.center = {};
		shape.turn[0] = shape.turn[1] = shape.turn[2] = 0.0f;
		shape.turn[3] = 1.0f;
		haveShape = haveHalf = true;
	}
	if ( haveShape == false || haveHalf == false )
	{
		error = "needs a shape and its half extents, or its parts";
		return false;
	}
	for ( float h : { shape.half.x, shape.half.y, shape.half.z } )
	{
		if ( sane( h, 0.005f, 4.0f ) == false )
		{
			error = "half extents must be between 0.005 and 4 m";
			return false;
		}
	}
	for ( float c : { shape.center.x, shape.center.y, shape.center.z } )
	{
		if ( sane( c, -4.0f, 4.0f ) == false )
		{
			error = "the centre must be within 4 m of the grip";
			return false;
		}
	}
	if ( sane( shape.mass, 0.01f, 1000.0f ) == false )
	{
		error = "mass must be between 0.01 and 1000 kg";
		return false;
	}
	if ( sane( shape.friction, 0.0f, 10.0f ) == false || sane( shape.restitution, 0.0f, 1.0f ) == false )
	{
		error = "friction must be between 0 and 10, bounce between 0 and 1";
		return false;
	}
	if ( sane( shape.rolling, 0.0f, 1.0f ) == false || sane( shape.drag, 0.0f, 100.0f ) == false )
	{
		error = "rolling must be between 0 and 1, drag between 0 and 100";
		return false;
	}
	out = shape;
	if ( properties != nullptr )
	{
		*properties = found;
	}
	return true;
}

bool LoadItemShape( const cb::package::Package& item, const std::string& kind, ItemShape& out, std::string& error, ItemProperties* properties )
{
	const cb::package::Chunk* chunk = FindChunk( item, "items/" + kind + ".cfg" );
	return chunk != nullptr && ParseItemShape( Text( *chunk ), out, error, properties );
}

bool LoadMotions( const cb::package::Package& item, const std::string& set, std::string& text, std::string& error )
{
	const cb::package::Chunk* chunk = FindChunk( item, "motions/" + set + ".cfg" );
	if ( chunk == nullptr )
	{
		error = "the package has no motions/" + set + ".cfg";
		return false;
	}
	text = Text( *chunk );
	return true;
}

std::vector<LookItem> ListLookItems( const cb::package::Package& item )
{
	std::map<std::string, LookItem> found;
	for ( const cb::package::Chunk& chunk : item.chunks )
	{
		const std::string& path = chunk.name;
		if ( chunk.kind == cb::package::ChunkKind::SimCfg && path.rfind( "items/", 0 ) == 0 && path.size() > 10 && Ends( path, ".cfg" ) &&
			 path.find( '/', 6 ) == std::string::npos )
		{
			const std::string kind = path.substr( 6, path.size() - 10 );
			found[kind] = ParseLookItem( kind, Text( chunk ) );
		}
	}
	std::vector<LookItem> out;
	for ( auto& [kind, look] : found )
	{
		out.push_back( std::move( look ) );
	}
	return out;
}

std::map<std::string, std::string> ListLookKinds( const cb::package::Package& item )
{
	std::map<std::string, std::string> found;
	for ( const cb::package::Chunk& chunk : item.chunks )
	{
		const std::string& path = chunk.name;
		if ( chunk.kind == cb::package::ChunkKind::SimCfg && path.rfind( "kinds/", 0 ) == 0 && path.size() > 10 && Ends( path, ".cfg" ) &&
			 path.find( '/', 6 ) == std::string::npos )
		{
			found[path.substr( 6, path.size() - 10 )] = Text( chunk );
		}
	}
	return found;
}

Sheets ListSheets( const cb::package::Package& item )
{
	std::map<std::string, std::string> found;
	for ( const cb::package::Chunk& chunk : item.chunks )
	{
		if ( chunk.kind == cb::package::ChunkKind::Sheet && chunk.name.rfind( "res://", 0 ) == 0 )
		{
			found[chunk.name.substr( 6 )] = Text( chunk );
		}
	}
	return Sheets( found.begin(), found.end() );
}

std::map<std::string, std::string> PackageServerParts( const cb::package::Package& item )
{
	std::map<std::string, std::string> parts;
	for ( const cb::package::Chunk& chunk : item.chunks )
	{
		const std::string& path = chunk.name;
		std::string content = Text( chunk );
		if ( chunk.kind == cb::package::ChunkKind::Sheet )
		{
			// All but its looks (the blocks the viewer runs: react, predict, hud): its declarations, and
			// since M294 its motions, which the server compiles from it.
			std::string kept;
			std::istringstream lines( content );
			std::string line;
			bool look = false;
			while ( std::getline( lines, line ) )
			{
				const bool top = line.empty() == false && line[0] != ' ' && line[0] != '\t' && line[0] != '#';
				if ( top )
				{
					look = line.rfind( "react ", 0 ) == 0 || line.rfind( "predict ", 0 ) == 0 || line.rfind( "hud ", 0 ) == 0;
				}
				if ( look == false )
				{
					kept += line + "\n";
				}
			}
			content = kept;
		}
		else if ( chunk.kind == cb::package::ChunkKind::SimCfg && path.rfind( "items/", 0 ) == 0 )
		{
			// Without what only the game reads.
			std::string kept;
			std::istringstream lines( content );
			std::string line;
			while ( std::getline( lines, line ) )
			{
				if ( line.rfind( "scene ", 0 ) == 0 || line.rfind( "name ", 0 ) == 0 || line.rfind( "view", 0 ) == 0 )
				{
					continue;
				}
				kept += line + "\n";
			}
			content = kept;
		}
		else if ( chunk.kind != cb::package::ChunkKind::SimCfg && chunk.kind != cb::package::ChunkKind::Ozz )
		{
			continue; // (the look: the game's alone)
		}
		parts[path] = std::move( content );
	}
	return parts;
}

std::string DefaultWorkshopDir()
{
	// Godot's user:// for the project named "Cinderbox" (godot/project.godot).
	[[maybe_unused]] const char* suffix = "/Godot/app_userdata/Cinderbox/workshop"; // (not on Linux)
#if defined( _WIN32 )
	const char* appData = std::getenv( "APPDATA" );
	return appData != nullptr ? std::string( appData ) + suffix : std::string();
#elif defined( __APPLE__ )
	const char* home = std::getenv( "HOME" );
	return home != nullptr ? std::string( home ) + "/Library/Application Support" + suffix : std::string();
#else
	const char* data = std::getenv( "XDG_DATA_HOME" );
	if ( data != nullptr && data[0] != '\0' )
	{
		return std::string( data ) + "/godot/app_userdata/Cinderbox/workshop";
	}
	const char* home = std::getenv( "HOME" );
	return home != nullptr ? std::string( home ) + "/.local/share/godot/app_userdata/Cinderbox/workshop" : std::string();
#endif
}

} // namespace cb
