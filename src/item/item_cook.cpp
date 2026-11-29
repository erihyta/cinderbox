#include "item_cook.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace cb::item
{

namespace
{

namespace fs = std::filesystem;

bool Ends( const std::string& s, const char* tail )
{
	const size_t n = std::char_traits<char>::length( tail );
	return s.size() >= n && s.compare( s.size() - n, n, tail ) == 0;
}

// What a project's file is cooked as, by its path (with /): false when it is not cooked.
bool KindOf( const std::string& path, ChunkKind& kind )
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
	if ( Ends( file, ".cbsheet" ) )
	{
		kind = ChunkKind::Sheet;
		return true;
	}
	if ( parts.size() == 2 && ( parts[0] == "items" || parts[0] == "motions" ) && Ends( file, ".cfg" ) )
	{
		kind = ChunkKind::SimCfg;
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

bool CookFolder( const std::string& dir, const std::string& mod, Item& out, std::string& why )
{
	out = Item{};
	out.mod = mod;
	std::error_code ec;
	const fs::path root( dir );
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
			if ( name.empty() || name[0] == '.' || name == "bin" || name == "starters" || name == "placeholder" )
			{
				it.disable_recursion_pending();
			}
			continue;
		}
		const std::string path = fs::relative( it->path(), root, ec ).generic_string();
		ChunkKind kind;
		if ( it->is_regular_file( ec ) == false || KindOf( path, kind ) == false )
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
		out.chunks.push_back( std::move( chunk ) );
	}
	std::sort( out.chunks.begin(), out.chunks.end(), []( const Chunk& a, const Chunk& b ) { return a.name < b.name; } );
	return true;
}

void AddPack( Item& item, std::vector<uint8_t> bytes )
{
	Chunk pack;
	pack.kind = ChunkKind::Pack;
	pack.name = "pack.zip";
	pack.bytes = std::move( bytes );
	item.chunks.push_back( std::move( pack ) );
}

bool Cook( const Item& item, std::vector<uint8_t>& out, std::string& why, Item* read )
{
	out = Write( item );
	Item back;
	if ( Read( out.data(), out.size(), back, why ) == false )
	{
		why = "the cooked item would be refused: " + why;
		out.clear();
		return false;
	}
	if ( read != nullptr )
	{
		*read = std::move( back );
	}
	return true;
}

} // namespace cb::item
