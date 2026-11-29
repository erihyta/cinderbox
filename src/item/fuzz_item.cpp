// The item reader under libFuzzer (M298, E8): CI builds it (-DCB_FUZZ=ON, Linux clang, with the
// address and undefined sanitizers) and runs it on cb_item sample's corpus for a few minutes. A
// crash, a hang or a leak is a red job. Anything else is the reader doing its job: an item read, or
// refused with why.

#include "item_format.h"

#include <cstddef>
#include <cstdint>
#include <string>

extern "C" int LLVMFuzzerTestOneInput( const uint8_t* data, size_t size )
{
	cb::item::Item item;
	std::string why;
	if ( cb::item::Read( data, size, item, why ) )
	{
		// (What was read writes back to what was read: the writer and the reader agree.)
		const std::vector<uint8_t> again = cb::item::Write( item );
		if ( again.size() != size || std::equal( again.begin(), again.end(), data ) == false )
		{
			__builtin_trap();
		}
	}
	return 0;
}
