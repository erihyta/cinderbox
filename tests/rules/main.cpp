#include "server.h"

#include <cstdio>
#include <fstream>

int main( int argc, char** argv )
{
	using namespace cb::rules;
	if ( argc != 3 )
	{
		std::fprintf( stderr, "usage: cb_rulec INPUT.luau OUTPUT.cbrules\n" );
		return 1;
	}
	std::ifstream input( argv[1], std::ios::binary );
	std::string source( maxSource + 1, '\0' );
	input.read( source.data(), std::streamsize( source.size() ) );
	if ( !input && !input.eof() )
	{
		std::fprintf( stderr, "cannot read %s\n", argv[1] );
		return 1;
	}
	source.resize( size_t( input.gcount() ) );
	std::string error;
	const auto plan = Compile( source, error );
	if ( !plan )
	{
		std::fprintf( stderr, "%s: %s\n", argv[1], error.c_str() );
		return 1;
	}
	const auto bytes = plan->Publish();
	std::ofstream output( argv[2], std::ios::binary );
	output.write( reinterpret_cast<const char*>( bytes.data() ), std::streamsize( bytes.size() ) );
	output.close();
	if ( !output )
	{
		std::fprintf( stderr, "cannot write %s\n", argv[2] );
		return 1;
	}
	std::printf( "%s: %zu bytes of client definitions\n", argv[2], bytes.size() );
	return 0;
}
