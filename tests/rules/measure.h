#pragma once

#include <cstdlib>
#include <ctime>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

namespace cb::measure
{
inline double CpuMs()
{
#ifdef _WIN32
	FILETIME created, exited, kernel, user;
	if ( !GetProcessTimes( GetCurrentProcess(), &created, &exited, &kernel, &user ) )
	{
		std::abort();
	}
	auto ms = []( FILETIME t ) { return double( ( uint64_t( t.dwHighDateTime ) << 32 ) | t.dwLowDateTime ) / 10000.0; };
	return ms( kernel ) + ms( user );
#else
	return double( std::clock() ) * 1000.0 / CLOCKS_PER_SEC;
#endif
}

inline size_t PeakKiB()
{
#ifdef _WIN32
	PROCESS_MEMORY_COUNTERS info{};
	if ( !GetProcessMemoryInfo( GetCurrentProcess(), &info, sizeof( info ) ) )
	{
		std::abort();
	}
	return size_t( info.PeakWorkingSetSize / 1024 );
#else
	rusage usage{};
	getrusage( RUSAGE_SELF, &usage );
#ifdef __APPLE__
	return size_t( usage.ru_maxrss ) / 1024;
#else
	return size_t( usage.ru_maxrss );
#endif
#endif
}
} // namespace cb::measure
