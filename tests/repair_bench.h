#pragma once

#include "netsim.h"
#include "transport.h"
#include "result_patch.h"
#include "result_repair.h"

#include <chrono>
#include <cstdio>
#include <thread>

namespace cb::bench
{
inline void StartRepair( bool selective, const IntegerResults& view, uint64_t expected, uint64_t actual,
						 ResultRepair& pending, std::vector<uint8_t>& bytes )
{
	net::MsgResultRequest req{ 60 };
	if ( selective )
	{
		pending.BeginSelective( 60, view, expected );
		req.hints = net::SummarizeResults( view, actual );
	}
	else
	{
		pending.Begin( 60 );
	}
	net::Encode( req, bytes );
}

inline bool ReplyToRepair( const std::vector<uint8_t>& request, const IntegerResults& authority, std::vector<uint8_t>& reply )
{
	using namespace net;
	ByteReader r( request.data(), request.size() );
	MsgResultRequest decoded;
	if ( ReadType( r ) != MsgType::ResultRequest || !Decode( r, decoded ) )
	{
		return false;
	}
	MsgResultPatch patch;
	if ( decoded.hints.count && MakeResultPatch( decoded, authority, patch ) )
	{
		Encode( patch, reply );
	}
	else
	{
		Encode( MsgResultBaseline{ 60, 60, authority.Digest( 60 ), authority.Rows() }, reply );
	}
	return true;
}

inline bool InstallRepair( const std::vector<uint8_t>& reply, const ModSchema& schema, ResultRepair& pending,
						   IntegerResults& view, size_t& patched )
{
	using namespace net;
	ByteReader r( reply.data(), reply.size() );
	const auto type = ReadType( r );
	if ( type == MsgType::ResultPatch )
	{
		MsgResultPatch patch;
		if ( !Decode( r, patch ) || !pending.Receive( patch, schema, view ) )
		{
			return false;
		}
		patched = patch.rows.size();
		return true;
	}
	MsgResultBaseline baseline;
	patched = 0;
	return type == MsgType::ResultBaseline && Decode( r, baseline ) && pending.Receive( baseline, 60, schema, view );
}

// Exercise actual reliable fragmentation and retransmission without
// running a crowd simulation. Each sample uses a fresh connection.
inline bool MeasureRepairLink( const ModSchema& schema, const IntegerResults& authority, IntegerResults view,
							   bool selective, bool impaired, bool outage, unsigned seed )
{
	using namespace net;
	using Clock = std::chrono::steady_clock;
	Transport server, client;
	NetSimProxy proxy;
	NetSimConfig config;
	config.seed = seed;
	if ( impaired )
	{
		config.latencyMs = 75;
		config.jitterMs = 10;
		config.lossPercent = outage ? 0.0f : 5.0f;
	}
	if ( !server.Listen( 48490, 1 ) || !proxy.Start( 48491, "127.0.0.1", 48490, config ) ||
		 !client.Connect( "127.0.0.1", 48491 ) )
	{
		return false;
	}
	const auto expected = authority.Digest( 60 ), actual = view.Digest( 60 );
	const auto deadline = Clock::now() + std::chrono::seconds( 20 );
	ResultRepair pending;
	std::vector<NetEvent> events;
	std::vector<uint8_t> bytes;
	Clock::time_point start{}, resume{};
	uint64_t sent = 0, uploaded = 0, dropped = 0;
	while ( Clock::now() < deadline )
	{
		if ( resume != Clock::time_point{} && Clock::now() >= resume )
		{
			proxy.SetConfig( config );
			resume = {};
		}
		proxy.Update( std::chrono::duration<double>( Clock::now().time_since_epoch() ).count() );
		events.clear();
		server.Poll( events );
		for ( auto& ev : events )
		{
			if ( ev.type == NetEvent::Type::Connected )
			{
				start = Clock::now();
				sent = server.BytesSent();
				uploaded = client.BytesSent();
				dropped = proxy.GetStats().dropped;
				StartRepair( selective, view, expected, actual, pending, bytes );
				client.Send( client.ServerPeer(), ChannelReliable, bytes, true );
				client.Flush();
			}
			else if ( ev.type == NetEvent::Type::Received && ReplyToRepair( ev.data, authority, bytes ) )
			{
				// Interrupt the first reply even when it fits in a single
				// packet. ENet must recover it with no new score event.
				if ( outage )
				{
					auto down = config;
					down.lossPercent = 100;
					proxy.SetConfig( down );
					resume = Clock::now() + std::chrono::milliseconds( 30 );
				}
				server.Send( ev.peer, ChannelReliable, bytes, true );
				server.Flush();
			}
			else
			{
				return false;
			}
		}
		events.clear();
		client.Poll( events );
		for ( auto& ev : events )
		{
			if ( ev.type == NetEvent::Type::Connected )
			{
				continue;
			}
			size_t patched = 0;
			if ( ev.type != NetEvent::Type::Received || !InstallRepair( ev.data, schema, pending, view, patched ) )
			{
				return false;
			}
			const double elapsed = std::chrono::duration<double, std::milli>( Clock::now() - start ).count();
			if ( view.Rows() != authority.Rows() || patched != size_t( selective ) || ( outage && proxy.GetStats().dropped == dropped ) )
			{
				return false;
			}
			std::printf( "%s,%u,%s,%llu,%llu,%llu,%.3f\n", outage ? "outage" : impaired ? "combined" : "clean", seed,
						 selective ? "selective" : "full", (unsigned long long)( client.BytesSent() - uploaded ),
						 (unsigned long long)( server.BytesSent() - sent ), (unsigned long long)( proxy.GetStats().dropped - dropped ), elapsed );
			return true;
		}
		std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
	}
	return false;
}


// Each iteration must recover every row. The link test uses the same
// repair routines as the isolated CPU measurement.
inline int BenchResultRepair( bool link )
{
	using namespace net;
	using Timer = std::chrono::steady_clock;
	std::puts( link ? "profile,seed,mode,clientBytes,serverBytes,drops,repairMs" :
			   "players,block,fault,mode,iterations,requestBytes,replyBytes,patchRows,clientUs,serverUs" );
	for ( PlayerSlot n : { 16, 255, 1023 } )
	{
		if ( link && n != kMaxPlayers )
		{
			continue;
		}
		ModSchema schema;
		std::vector<IntegerResult> rows;
		for ( uint16_t i = 0; i < 3; ++i )
		{
			schema.fields.push_back( { "counter", BoardType::Int, BoardScope::Entity, i, true } );
		}
		for ( PlayerSlot p = 0; p < n; ++p )
		{
			for ( uint16_t i = 0; i < 3; ++i )
			{
				rows.push_back( { p, i, 1, uint32_t( p + 1 ), p + i } );
			}
		}
		for ( uint16_t i = 0; i < 4; ++i )
		{
			schema.fields.push_back( { "team", BoardType::Int, BoardScope::Global, i } );
			rows.push_back( { kNoPlayer, i, 0, 0, i } );
		}
		IntegerResults authority;
		if ( !authority.Apply( rows, schema ) )
		{
			return 1;
		}
		if ( link )
		{
			rows.front().value = 777;
			IntegerResults bad;
			if ( !bad.Apply( rows, schema ) )
			{
				return 1;
			}
			for ( unsigned profile = 0; profile < 3; ++profile )
			{
				for ( unsigned seed = 42; seed < 62; ++seed )
				{
					for ( unsigned order = 0; order < 2; ++order )
					{
						if ( !MeasureRepairLink( schema, authority, bad, ( order + seed ) % 2 != 0, profile != 0, profile == 2, seed ) )
						{
							std::fprintf( stderr, "Repair failed for seed %u order %u\n", seed, order );
							return 1;
						}
					}
				}
			}
			continue;
		}
		const uint64_t expected = authority.Digest( 60 );
		for ( int block = 0; block <= 6; ++block )
		{
			for ( int fault = 0; fault < 3; ++fault )
			{
				auto wrong = rows;
				wrong[0].value = 777;
				if ( fault == 1 )
				{
					wrong[1].value = -1;
					wrong[2].value = 333;
				}
				else if ( fault == 2 )
				{
					wrong[8].value = 999;
				}
				IntegerResults bad;
				if ( !bad.Apply( wrong, schema ) )
				{
					return 1;
				}
				const uint64_t actual = bad.Digest( 60 );
				for ( int order = 0; order < 2; ++order )
				{
					const bool selective = ( block + order ) % 2 == 0;
					const int iterations = n == 16 ? 2000 : n == 255 ? 250 : 80;
					double server = 0, client = 0;
					std::vector<uint8_t> request, reply;
					size_t patched = 0;
					for ( int i = 0; i < iterations; ++i )
					{
						IntegerResults view = bad;
						ResultRepair pending;
						const auto begin = Timer::now();
						StartRepair( selective, view, expected, actual, pending, request );
						const auto sent = Timer::now();
						if ( !ReplyToRepair( request, authority, reply ) )
						{
							return 1;
						}
						const auto received = Timer::now();
						if ( !InstallRepair( reply, schema, pending, view, patched ) )
						{
							return 1;
						}
						const auto end = Timer::now();
						if ( view.Rows() != rows || patched != ( selective && fault < 2 ? fault == 0 ? 1u : 3u : 0u ) )
						{
							return 1;
						}
						client += std::chrono::duration<double, std::micro>( ( sent - begin ) + ( end - received ) ).count();
						server += std::chrono::duration<double, std::micro>( received - sent ).count();
					}
					if ( block )
					{
						std::printf( "%u,%d,%s,%s,%d,%zu,%zu,%zu,%.3f,%.3f\n", unsigned( n ), block,
									 fault == 0 ? "one" : fault == 1 ? "three" : "collision",
									 selective ? "selective" : "full", iterations, request.size(), reply.size(), patched,
									 client / iterations, server / iterations );
					}
				}
			}
		}
	}
	return 0;
}

} // namespace cb::bench
