#include "packaged_map.h"

#include "package_load.h"

namespace cb
{

PackagedMapFinder FindMapsIn( std::vector<std::string> folders )
{
	return [folders = std::move( folders )]( const ModPackage& item, const std::string& map, std::vector<uint8_t>& bytes ) {
		for ( const std::string& folder : folders )
		{
			std::string ignored;
			const std::shared_ptr<const package::Package> read = package::LoadPackageFile( folder, item.mod, item.sha256, ignored );
			const package::Map* found = read != nullptr && read->mod == item.mod ? package::MapOf( *read, map ) : nullptr;
			if ( found != nullptr )
			{
				bytes = found->bytes;
				return true;
			}
		}
		return false;
	};
}

} // namespace cb
