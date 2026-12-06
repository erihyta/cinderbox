// The package reader under libFuzzer (M298, E8): CI builds it (-DCB_FUZZ=ON, Linux clang, with the
// address and undefined sanitizers) and runs it on cb_package sample's corpus for a few minutes. A
// crash, a hang or a leak is a red job. Anything else is the reader doing its job: a package read, or
// refused with why.

#include "package_format.h"

#include <cstddef>
#include <cstdint>
#include <string>

extern "C" int LLVMFuzzerTestOneInput( const uint8_t* data, size_t size )
{
	cb::package::Package item;
	std::string why;
	if ( cb::package::Read( data, size, item, why ) )
	{
		// (What was read writes back to what was read: the writer and the reader agree.)
		const std::vector<uint8_t> again = cb::package::Write( item );
		if ( again.size() != size || std::equal( again.begin(), again.end(), data ) == false )
		{
			__builtin_trap();
		}
	}
	return 0;
}
