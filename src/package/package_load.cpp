#include "package_load.h"

#include "sha256.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace cb::package
{

std::string PackagePath( const std::string& dir, const std::string& mod, const std::string& sha256 )
{
	return ( std::filesystem::path( dir ) / mod / ( sha256 + ".cbpackage" ) ).string();
}

std::shared_ptr<const Package> LoadPackageFile( const std::string& dir, const std::string& mod, const std::string& sha256, std::string& why )
{
	const std::string path = PackagePath( dir, mod, sha256 );
	std::ifstream in( path, std::ios::binary );
	if ( in.good() == false )
	{
		why = "no package at " + path;
		return nullptr;
	}
	std::error_code ec;
	if ( std::filesystem::file_size( path, ec ) > kMaxPackageBytes )
	{
		why = path + " is larger than a package may be";
		return nullptr;
	}
	const std::vector<uint8_t> bytes( ( std::istreambuf_iterator<char>( in ) ), std::istreambuf_iterator<char>() );
	if ( const std::string sha = Sha256Hex( bytes.data(), bytes.size() ); sha != sha256 )
	{
		why = path + " is not the package the manifest names (sha256 " + sha + ", expected " + sha256 + ")";
		return nullptr;
	}
	auto read = std::make_shared<Package>();
	std::string refused;
	if ( Read( bytes.data(), bytes.size(), *read, refused ) == false )
	{
		why = path + " was refused: " + refused;
		return nullptr;
	}
	return read;
}

} // namespace cb::package
