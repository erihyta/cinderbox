#pragma once

#include "chains.h"
#include "netsim.h"
#include "protocol.h"
#include "transport.h"

#include <thread>

namespace cb::chain_test
{
using namespace cb::net;

struct Link
{
	Transport host, client;
	NetSimProxy relay;
	PeerId peer = 0;
	bool connected = false;
	Clock::time_point start = Clock::now();

	Link( bool loss, uint64_t seed, uint16_t base = 18724 )
	{
		NetSimConfig config;
		config.seed = seed;
		if ( loss )
		{
			config.latencyMs = 5;
			config.jitterMs = 2;
			config.lossPercent = 5;
			config.duplicatePercent = 3;
		}
		const uint16_t port = uint16_t( base + ( loss ? 2 : 0 ) );
		constexpr auto ip = "127.0.0.1";
		Check( host.Listen( port, 1 ) && relay.Start( uint16_t( port + 1 ), ip, port, config ) &&
			   client.Connect( ip, uint16_t( port + 1 ) ), "loopback connection" );
		Receive( nullptr );
	}

	Bytes Receive( Transport* receiver )
	{
		const auto until = Clock::now() + std::chrono::seconds( 10 );
		while ( Clock::now() < until )
		{
			relay.Update( std::chrono::duration<double>( Clock::now() - start ).count() );
			for ( auto* endpoint : { &host, &client } )
			{
				std::vector<NetEvent> events;
				endpoint->Poll( events );
				for ( const auto& e : events )
				{
					Check( e.type != NetEvent::Type::Disconnected, "unexpected disconnect" );
					if ( e.type == NetEvent::Type::Received )
					{
						Check( endpoint == receiver && e.channel == ChannelReliable, "unexpected endpoint" );
						return e.data;
					}
					if ( endpoint == &host )
					{
						peer = e.peer;
					}
					else
					{
						connected = true;
					}
				}
			}
			if ( !receiver && connected && peer )
			{
				return {};
			}
			std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
		}
		Check( false, "delivery timeout" );
		return {};
	}

	Bytes Down( const Bytes& data )
	{
		host.Send( peer, ChannelReliable, data, true );
		host.Flush();
		return Receive( &client );
	}

	Bytes Up( const Bytes& data )
	{
		client.Send( client.ServerPeer(), ChannelReliable, data, true );
		client.Flush();
		return Receive( &host );
	}
};
} // namespace cb::chain_test
