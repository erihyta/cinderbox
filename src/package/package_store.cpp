#include "package_store.h"
#include "sha256.h"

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

bool Load( const fs::path& path, uint64_t most, std::vector<uint8_t>& bytes )
{
	std::error_code ec;
	const uintmax_t size = fs::file_size( path, ec );
	if ( ec || size > most )
	{
		return false;
	}
	std::ifstream in( path, std::ios::binary );
	bytes.assign( std::istreambuf_iterator<char>( in ), std::istreambuf_iterator<char>() );
	return bool( in ) || in.eof();
}

} // namespace

std::string StoreRefusal( const std::vector<uint8_t>& bytes, const StoreLimits& limits, Package* read )
{
	if ( bytes.size() > std::max( limits.bytes, limits.mapBytes ) )
	{
		return std::to_string( bytes.size() ) + " bytes (a store takes at most " + std::to_string( limits.bytes ) + ", " +
			   std::to_string( limits.mapBytes ) + " with a map)";
	}
	Package item;
	std::string why;
	if ( Read( bytes.data(), bytes.size(), item, why ) == false )
	{
		return "the package reader refuses it: " + why;
	}
	const bool map = MapNames( item ).empty() == false;
	const Budgets& b = item.budgets;
	struct Over
	{
		const char* what;
		uint64_t used, most;
	};
	for ( const Over& o : { Over{ "bytes", bytes.size(), map ? limits.mapBytes : limits.bytes },
							Over{ "triangles", b.triangles, map ? limits.mapTriangles : limits.triangles },
							Over{ "vertices", b.vertices, map ? limits.mapVertices : limits.vertices },
							Over{ "texture bytes", b.textureBytes, map ? limits.mapTextureBytes : limits.textureBytes },
							Over{ "milliseconds of sound", b.soundMilliseconds, limits.soundMilliseconds },
							Over{ "parts", b.parts, map ? limits.mapParts : limits.parts } } )
	{
		if ( o.used > o.most )
		{
			return std::to_string( o.used ) + " " + o.what + " (a store takes at most " + std::to_string( o.most ) + ")";
		}
	}
	if ( read != nullptr )
	{
		*read = std::move( item );
	}
	return std::string();
}

bool AddToStore( const std::string& store, const std::vector<uint8_t>& bytes, const StoreLimits& limits, std::string& path, std::string& why )
{
	Package item;
	why = StoreRefusal( bytes, limits, &item );
	if ( why.empty() == false )
	{
		return false;
	}
	const fs::path dir = fs::path( store ) / item.mod;
	const fs::path to = dir / ( Sha256Hex( bytes.data(), bytes.size() ) + ".cbpackage" );
	path = to.generic_string();
	std::error_code ec;
	if ( fs::exists( to, ec ) )
	{
		std::vector<uint8_t> there;
		if ( Load( to, std::max( limits.bytes, limits.mapBytes ), there ) && there == bytes )
		{
			return true; // (the same: every version is kept, once)
		}
	}
	fs::create_directories( dir, ec );
	if ( ec )
	{
		why = "the store's folder cannot be made: " + ec.message();
		return false;
	}
	const fs::path part = dir / ( to.filename().string() + ".part" );
	{
		std::ofstream out( part, std::ios::binary | std::ios::trunc );
		out.write( reinterpret_cast<const char*>( bytes.data() ), std::streamsize( bytes.size() ) );
		if ( !out )
		{
			why = "it cannot be written to the store";
			fs::remove( part, ec );
			return false;
		}
	}
	fs::rename( part, to, ec );
	if ( ec )
	{
		why = "it cannot be put in its place: " + ec.message();
		fs::remove( part, ec );
		return false;
	}
	return true;
}

std::vector<std::string> CheckStore( const std::string& store, const StoreLimits& limits, size_t& packages )
{
	std::vector<std::string> problems;
	packages = 0;
	std::error_code ec;
	if ( fs::is_directory( store, ec ) == false )
	{
		problems.push_back( store + ": not a folder" );
		return problems;
	}
	for ( const fs::directory_entry& folder : fs::directory_iterator( store, ec ) )
	{
		const std::string mod = folder.path().filename().string();
		if ( folder.is_directory() == false )
		{
			problems.push_back( mod + ": a file where a mod's folder goes" );
			continue;
		}
		for ( const fs::directory_entry& entry : fs::directory_iterator( folder.path(), ec ) )
		{
			const std::string name = mod + "/" + entry.path().filename().string();
			if ( entry.is_regular_file() == false || entry.path().extension() != ".cbpackage" )
			{
				problems.push_back( name + ": not a package (a .cbpackage)" );
				continue;
			}
			++packages;
			std::vector<uint8_t> bytes;
			if ( Load( entry.path(), std::max( limits.bytes, limits.mapBytes ), bytes ) == false )
			{
				problems.push_back( name + ": it cannot be read, or is larger than a store takes" );
				continue;
			}
			Package item;
			const std::string why = StoreRefusal( bytes, limits, &item );
			if ( why.empty() == false )
			{
				problems.push_back( name + ": " + why );
				continue;
			}
			if ( item.mod != mod )
			{
				problems.push_back( name + ": it was cooked as " + item.mod + "'s package" );
				continue;
			}
			if ( entry.path().stem().string() != Sha256Hex( bytes.data(), bytes.size() ) )
			{
				problems.push_back( name + ": its name is not its hash" );
			}
		}
	}
	return problems;
}

} // namespace cb::package
