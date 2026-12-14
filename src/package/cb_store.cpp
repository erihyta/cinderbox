// cb_store (step 6b, M305.2): what enters a store, checked (package_store.h). A store is a folder of
// <mod>/<sha256>.cbpackage (until its hosting is decided, E10): the one the game fetches missing packages
// from (--store=DIR, or Settings > Workshop store).
//
//   cb_store add STORE FILE.cbpackage...   each one read by the package reader and held to the store's limits;
//                                       accepted: written to its place in the store; refused: why, and
//                                       nothing written. Exit code 1 if any is refused
//   cb_store check STORE                every file of the store checked again (its place, its hash, the
//                                       reader, the limits). Exit code 1 if any is wrong
//
// The limits (package_store.h's defaults; a package with a map has larger ones of its own) can be set: --max-bytes N, --max-triangles N, --max-vertices N,
// --max-texture-bytes N, --max-sound-ms N, --max-parts N.

#include "package_store.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace cb::package;

namespace
{

int Usage()
{
	std::printf( "cb_store add STORE FILE.cbpackage... | check STORE  [--max-bytes N] [--max-triangles N] [--max-vertices N] "
				 "[--max-texture-bytes N] [--max-sound-ms N] [--max-parts N]\n" );
	return 2;
}

} // namespace

int main( int argc, char** argv )
{
	std::vector<std::string> args;
	StoreLimits limits;
	for ( int i = 1; i < argc; ++i )
	{
		const std::string a = argv[i];
		if ( a.rfind( "--max-", 0 ) == 0 && i + 1 < argc )
		{
			const unsigned long long n = std::strtoull( argv[++i], nullptr, 10 );
			if ( a == "--max-bytes" )
			{
				limits.bytes = n;
			}
			else if ( a == "--max-triangles" )
			{
				limits.triangles = uint32_t( n );
			}
			else if ( a == "--max-vertices" )
			{
				limits.vertices = uint32_t( n );
			}
			else if ( a == "--max-texture-bytes" )
			{
				limits.textureBytes = uint32_t( n );
			}
			else if ( a == "--max-sound-ms" )
			{
				limits.soundMilliseconds = uint32_t( n );
			}
			else if ( a == "--max-parts" )
			{
				limits.parts = uint32_t( n );
			}
			else
			{
				return Usage();
			}
			continue;
		}
		args.push_back( a );
	}
	if ( args.size() < 2 )
	{
		return Usage();
	}
	const std::string& command = args[0];
	const std::string& store = args[1];
	if ( command == "add" && args.size() >= 3 )
	{
		int refused = 0;
		for ( size_t i = 2; i < args.size(); ++i )
		{
			std::error_code ec;
			const uintmax_t size = std::filesystem::file_size( args[i], ec );
			std::string path, why;
			if ( ec || size > std::max( limits.bytes, limits.mapBytes ) )
			{
				why = ec ? "it cannot be read"
						 : std::to_string( size ) + " bytes (a store takes at most " + std::to_string( limits.bytes ) + ", " +
							   std::to_string( limits.mapBytes ) + " with a map)";
			}
			else
			{
				std::ifstream in( args[i], std::ios::binary );
				const std::vector<uint8_t> bytes( ( std::istreambuf_iterator<char>( in ) ), std::istreambuf_iterator<char>() );
				if ( AddToStore( store, bytes, limits, path, why ) )
				{
					std::printf( "%s: in the store at %s\n", args[i].c_str(), path.c_str() );
					continue;
				}
			}
			std::printf( "%s: refused: %s\n", args[i].c_str(), why.c_str() );
			++refused;
		}
		return refused == 0 ? 0 : 1;
	}
	if ( command == "check" && args.size() == 2 )
	{
		size_t packages = 0;
		const std::vector<std::string> problems = CheckStore( store, limits, packages );
		for ( const std::string& p : problems )
		{
			std::printf( "%s\n", p.c_str() );
		}
		std::printf( "%s: %zu packages, %zu wrong\n", store.c_str(), packages, problems.size() );
		return problems.empty() ? 0 : 1;
	}
	return Usage();
}
