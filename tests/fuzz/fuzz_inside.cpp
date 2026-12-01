// What is inside an item, under libFuzzer (inside.h). CI builds it (-DCB_FUZZ=ON, Linux clang, with
// the address and undefined sanitizers) and runs it on cb_inside_seeds' corpus for a few minutes. A
// crash, a hang or a leak is a red job; anything else is the code doing its job: a file read, or
// refused with why.

#include "inside.h"

#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput( const uint8_t* data, size_t size )
{
	cb::fuzz::Inside( data, size );
	return 0;
}
