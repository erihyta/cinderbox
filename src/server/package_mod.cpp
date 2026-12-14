#include "package_mod.h"

namespace cb::mods
{

namespace
{

class PackageMod final : public ServerMod
{
public:
	explicit PackageMod( std::string name )
		: m_name( std::move( name ) )
	{
	}
	const char* Name() const override
	{
		return m_name.c_str();
	}
	void Declare( Declarations& declare ) override
	{
		declare.ItemsOfLook();
	}
	void Tick( Context& ) override
	{
	}

private:
	std::string m_name;
};

} // namespace

std::unique_ptr<ServerMod> MakePackageMod( const std::string& name )
{
	return std::make_unique<PackageMod>( name );
}

} // namespace cb::mods
