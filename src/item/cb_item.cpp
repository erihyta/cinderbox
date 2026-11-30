// cb_item (M298): a cooked item, from the command line.
//
//   cb_item check FILE.cbitem...   each one read as the game reads it: "ok" with what it holds, or
//                                  why it is refused; exit code 1 if any is
//   cb_item dump FILE.cbitem       what it holds, chunk by chunk
//   cb_item sample DIR [FILE.ozz]  writes items made in code (one of every chunk kind, and smaller
//                                  ones; with an ozz archive, an ozz chunk too): the fuzzer's first
//                                  corpus (CI), something to look at

#include "item_format.h"
#include "item_sample.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace cb::item;

namespace
{

bool Load( const std::string& path, std::vector<uint8_t>& bytes )
{
	std::ifstream in( path, std::ios::binary );
	if ( !in )
	{
		return false;
	}
	bytes.assign( std::istreambuf_iterator<char>( in ), std::istreambuf_iterator<char>() );
	return true;
}

bool Save( const std::filesystem::path& path, const std::vector<uint8_t>& bytes )
{
	std::ofstream out( path, std::ios::binary );
	out.write( reinterpret_cast<const char*>( bytes.data() ), std::streamsize( bytes.size() ) );
	return bool( out );
}

int Usage()
{
	std::printf( "cb_item check FILE.cbitem... | dump FILE.cbitem | sample DIR [FILE.ozz]\n" );
	return 2;
}

} // namespace

int main( int argc, char** argv )
{
	if ( argc < 3 )
	{
		return Usage();
	}
	const std::string command = argv[1];
	if ( command == "check" || command == "dump" )
	{
		int refused = 0;
		for ( int i = 2; i < argc; ++i )
		{
			std::vector<uint8_t> bytes;
			Item item;
			std::string why;
			if ( Load( argv[i], bytes ) == false )
			{
				std::printf( "%s: cannot be read\n", argv[i] );
				refused += 1;
				continue;
			}
			if ( Read( bytes.data(), bytes.size(), item, why ) == false )
			{
				std::printf( "%s: refused: %s\n", argv[i], why.c_str() );
				refused += 1;
				continue;
			}
			if ( command == "dump" )
			{
				std::printf( "%s: %s", argv[i], Describe( item ).c_str() );
			}
			else
			{
				std::printf( "%s: ok (%zu chunks, %u triangles, %u parts)\n", argv[i], item.chunks.size(), item.budgets.triangles, item.budgets.parts );
			}
		}
		return refused == 0 ? 0 : 1;
	}
	if ( command == "sample" )
	{
		const std::filesystem::path dir = argv[2];
		std::error_code ec;
		std::filesystem::create_directories( dir, ec );
		// The whole sample, and items of one chunk each: small starts for a fuzzer.
		std::vector<uint8_t> ozz;
		if ( argc > 3 && Load( argv[3], ozz ) == false )
		{
			std::printf( "%s: cannot be read\n", argv[3] );
			return 1;
		}
		const Item whole = SampleItem( ozz );
		int written = 0;
		written += Save( dir / "sample.cbitem", Write( whole ) ) ? 1 : 0;
		for ( size_t c = 0; c < whole.chunks.size(); ++c )
		{
			Item one;
			one.mod = whole.mod;
			one.chunks.push_back( whole.chunks[c] );
			if ( one.chunks.back().kind == ChunkKind::Look || one.chunks.back().kind == ChunkKind::Hud )
			{
				continue; // (a look names its meshes and materials, a HUD its sheets: not alone)
			}
			written += Save( dir / ( "chunk" + std::to_string( c ) + ".cbitem" ), Write( one ) ) ? 1 : 0;
		}
		std::printf( "%d items written to %s\n", written, dir.string().c_str() );
		return 0;
	}
	return Usage();
}
