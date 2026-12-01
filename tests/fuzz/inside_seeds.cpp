// cb_inside_seeds DIR: writes cb_inside_fuzz's first corpus, one file for each input made of what
// ships (inside.h: InsideSeeds), named by its place in the list.

#include "inside.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

int main( int argc, char** argv )
{
	if ( argc != 2 )
	{
		std::fprintf( stderr, "cb_inside_seeds DIR\n" );
		return 2;
	}
	namespace fs = std::filesystem;
	const fs::path dir = argv[1];
	std::error_code ec;
	fs::create_directories( dir, ec );
	const std::vector<std::vector<uint8_t>> seeds = cb::fuzz::InsideSeeds();
	size_t bytes = 0;
	for ( size_t i = 0; i < seeds.size(); ++i )
	{
		char name[32];
		std::snprintf( name, sizeof( name ), "seed_%04zu_%c", i, seeds[i].empty() ? '-' : char( seeds[i][0] ) );
		std::ofstream out( dir / name, std::ios::binary );
		out.write( reinterpret_cast<const char*>( seeds[i].data() ), std::streamsize( seeds[i].size() ) );
		if ( out.good() == false )
		{
			std::fprintf( stderr, "%s: cannot be written\n", ( dir / name ).string().c_str() );
			return 1;
		}
		bytes += seeds[i].size();
	}
	std::printf( "%zu seeds, %zu KB, in %s\n", seeds.size(), bytes / 1024, dir.string().c_str() );
	return 0;
}
