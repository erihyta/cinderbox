#include "package_cook.h"

#include "project_layout.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace cb::package
{

namespace
{

namespace fs = std::filesystem;

bool Ends( const std::string& s, const char* tail )
{
	const size_t n = std::char_traits<char>::length( tail );
	return s.size() >= n && s.compare( s.size() - n, n, tail ) == 0;
}

// What a baked file is cooked as, by its path in the baked folder (with /): false when it is not cooked.
bool KindOfBaked( const std::string& path, ChunkKind& kind )
{
	std::vector<std::string> parts;
	for ( size_t at = 0;; )
	{
		const size_t slash = path.find( '/', at );
		parts.push_back( path.substr( at, slash == std::string::npos ? std::string::npos : slash - at ) );
		if ( slash == std::string::npos )
		{
			break;
		}
		at = slash + 1;
	}
	const std::string& file = parts.back();
	if ( parts.size() == 2 && ( parts[0] == "items" || parts[0] == "motions" || parts[0] == "kinds" ) && Ends( file, ".cfg" ) )
	{
		kind = ChunkKind::SimCfg;
		return true;
	}
	if ( parts.size() == 2 && parts[0] == "maps" && Ends( file, ".cbmap" ) )
	{
		kind = ChunkKind::Map;
		return true;
	}
	if ( parts.size() == 3 && ( parts[0] == "anim" || parts[0] == "characters" ) )
	{
		if ( Ends( file, ".ozz" ) )
		{
			kind = ChunkKind::Ozz;
			return true;
		}
		if ( file == "anim.cfg" || file == "graph.cfg" || ( parts[0] == "characters" && file == "hitboxes.cfg" ) )
		{
			kind = ChunkKind::SimCfg;
			return true;
		}
	}
	return false;
}

} // namespace

bool CookFolder( const std::string& dir, const std::string& mod, Package& out, std::string& why )
{
	out = Package{};
	out.mod = mod;
	std::error_code ec;
	const fs::path root( dir );
	const std::string baked = std::string( project::kBakedFolder ) + "/";
	if ( fs::is_directory( root, ec ) == false )
	{
		why = "no project at " + dir;
		return false;
	}
	for ( fs::recursive_directory_iterator it( root, fs::directory_options::skip_permission_denied, ec ), end; it != end; it.increment( ec ) )
	{
		if ( ec )
		{
			why = "the project could not be read: " + ec.message();
			return false;
		}
		const std::string name = it->path().filename().string();
		if ( it->is_directory( ec ) )
		{
			if ( project::HoldsNothing( name ) && it->path() != root / project::kBakedFolder )
			{
				it.disable_recursion_pending();
			}
			continue;
		}
		// A baked file by its name in the baked folder (items/gun.pistol.cfg); a sheet by its res:// path.
		std::string path = fs::relative( it->path(), root, ec ).generic_string();
		ChunkKind kind = ChunkKind::Sheet;
		const bool isBaked = path.rfind( baked, 0 ) == 0;
		if ( isBaked )
		{
			path = path.substr( baked.size() );
		}
		if ( it->is_regular_file( ec ) == false || ( isBaked ? KindOfBaked( path, kind ) : Ends( path, ".cbsheet" ) ) == false )
		{
			continue;
		}
		std::ifstream in( it->path(), std::ios::binary );
		if ( !in )
		{
			why = path + " could not be read";
			return false;
		}
		Chunk chunk;
		chunk.kind = kind;
		chunk.name = kind == ChunkKind::Sheet ? "res://" + path : path;
		chunk.bytes.assign( std::istreambuf_iterator<char>( in ), std::istreambuf_iterator<char>() );
		if ( kind == ChunkKind::Map )
		{
			chunk.bytes = EncodeMap( chunk.bytes );
		}
		out.chunks.push_back( std::move( chunk ) );
	}
	std::sort( out.chunks.begin(), out.chunks.end(), []( const Chunk& a, const Chunk& b ) { return a.name < b.name; } );
	return true;
}

bool Cook( const Package& item, std::vector<uint8_t>& out, std::string& why, Package* read )
{
	out = Write( item );
	Package back;
	if ( Read( out.data(), out.size(), back, why ) == false )
	{
		why = "the package would be refused: " + why;
		out.clear();
		return false;
	}
	if ( read != nullptr )
	{
		*read = std::move( back );
	}
	return true;
}

} // namespace cb::package
