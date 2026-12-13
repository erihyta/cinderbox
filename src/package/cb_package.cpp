// cb_package (M298): a package, from the command line.
//
//   cb_package check FILE.cbpackage...   each one read as the game reads it: "ok" with what it holds, or
//                                  why it is refused; exit code 1 if any is
//   cb_package dump FILE.cbpackage       what it holds, chunk by chunk
//   cb_package sample DIR [FILE.ozz]  writes packages made in code (one of every chunk kind, and smaller
//                                  ones; with an ozz archive, an ozz chunk too): the fuzzer's first
//                                  corpus (CI), something to look at

#include "package_format.h"
#include "package_sample.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace cb::package;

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
	std::printf( "cb_package check FILE.cbpackage... | dump FILE.cbpackage | sample DIR [FILE.ozz]\n" );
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
			Package item;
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
		// The whole sample, and packages of one chunk each: small starts for a fuzzer.
		std::vector<uint8_t> ozz;
		if ( argc > 3 && Load( argv[3], ozz ) == false )
		{
			std::printf( "%s: cannot be read\n", argv[3] );
			return 1;
		}
		const Package whole = SamplePackage( ozz );
		int written = 0;
		written += Save( dir / "sample.cbpackage", Write( whole ) ) ? 1 : 0;
		// (Its scenes not deflated: what a fuzzer changes is then the scene's own bytes.)
		Package plain = whole;
		const std::vector<uint8_t> bytes = Write( whole );
		Package read;
		std::string why;
		for ( size_t c = 0; Read( bytes.data(), bytes.size(), read, why ) && c < plain.chunks.size(); ++c )
		{
			if ( const Scene* scene = std::get_if<Scene>( &read.chunks[c].read ) )
			{
				plain.chunks[c].bytes = EncodeScene( *scene, false );
			}
		}
		written += Save( dir / "plain.cbpackage", Write( plain ) ) ? 1 : 0;
		for ( size_t c = 0; c < whole.chunks.size(); ++c )
		{
			Package one;
			one.mod = whole.mod;
			one.chunks.push_back( whole.chunks[c] );
			if ( one.chunks.back().kind == ChunkKind::Look || one.chunks.back().kind == ChunkKind::Scene )
			{
				continue; // (a look names its meshes and materials, a scene its textures: not alone)
			}
			written += Save( dir / ( "chunk" + std::to_string( c ) + ".cbpackage" ), Write( one ) ) ? 1 : 0;
		}
		std::printf( "%d packages written to %s\n", written, dir.string().c_str() );
		return 0;
	}
	return Usage();
}
