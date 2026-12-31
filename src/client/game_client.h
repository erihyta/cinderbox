#pragma once

// Networked client without any rendering: connection, join/reconnect, clock sync, prediction,
// input upload. Either network model the server chose (net::NetModel): the inputs model's rollback
// and desync detection (RollbackSession), or the hybrid's physics from the server's events and its
// characters' states (HybridSession).
// The Godot peer and headless bots both use it.

#include "result_repair.h"
#include "protocol.h"
#include "map.h"
#include "mod_schema.h"
#include "rollback.h"
#include "state_codec.h"
#include "hybrid_session.h"
#include "packaged_map.h"
#include "transport.h"

#include <deque>
#include <functional>
#include <memory>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cb
{

struct ClientOptions
{
	std::string host = "127.0.0.1";
	uint16_t port = net::kDefaultPort;
	// The prediction window follows the measured latency within [min, max]. Equal values fix it.
	uint32_t minRollbackTicks = 8;
	uint32_t maxRollbackTicks = 20;
	// How many packets in a row each input goes in (M261): by the loss the connection measures
	// (net::InputRepeats: 4 with little, more as it grows), at most `mostInputRepeats`; or always
	// `inputRepeats` when it is not 0. A packet then carries that many packets' worth of ticks (two
	// ticks a packet at 30 frames a second carry 8 ticks).
	uint32_t inputRepeats = 0;
	uint32_t mostInputRepeats = 12;
	uint32_t leadMarginTicks = 2;  // extra lead over the server beyond the measured latency
	// A misprediction is fixed at once (1), or every this many ticks: less re-simulation, and what
	// other players do is seen that much later (RollbackSession::SetReconcileEvery).
	uint32_t reconcileEveryTicks = 1;
	// The physics step's tasks go to the process's physics threads (PhysicsThreads::Start).
	bool physicsThreaded = false;
	double reconnectIntervalSeconds = 1.0;
	bool verbose = true;
	std::string logName = "client";
	// The name to ask the server for (it may be cleaned up or made unique).
	std::string playerName;
	// Where a mod's map is found, when the server names one (unset, or none there: the server sends the
	// whole of it).
	PackagedMapFinder packagedMap;
	// false: "lite" client that keeps pace with the server and sends input without simulating
	// (cheap load for stress tests).
	bool simulate = true;
	// Tests: changes each input after the game filled it in, as a modified game would send it
	// (net_seen_back_capped: one saying it saw the others further back than it did).
	std::function<void( PlayerInput& )> tamperInput;
};

enum class ClientState
{
	Idle,
	Connecting,
	AwaitingWelcome, // connected, waiting for the server state (also while resuming)
	Playing,
	Reconnecting, // time is frozen until the server takes us back
	Rejected,
};

const char* ToString( ClientState state );

class GameClient
{
public:
	// Called once per simulated tick to sample the local player's input.
	using InputSampler = std::function<PlayerInput( uint32_t tick )>;

	struct Stats
	{
		uint64_t welcomes = 0;
		uint64_t connectFailures = 0; // attempts whose address named nothing
		uint64_t disconnects = 0;
		uint64_t checksumsVerified = 0;
		uint64_t desyncs = 0;
		uint64_t resultChecks = 0;
		uint64_t resultMismatches = 0;
		uint64_t resultRequests = 0;
		uint64_t resultRepairs = 0;
		uint64_t resultOperations = 0;
		uint64_t operationFailures = 0;
		uint32_t rttMs = 0;
		uint32_t ticksLastFrame = 0;
		bool rolledBackLastFrame = false;
		double tickError = 0.0; // target tick - current tick
		double rateScale = 1.0;
		double simMsLastFrame = 0.0; // reconcile + predicted ticks this frame
		double simMsMax = 0.0;
		uint64_t bytesSent = 0;
		uint64_t bytesReceived = 0;
		uint64_t mapBytesReceived = 0; // encoded map messages, including patches and full-map fallbacks
		// The uplink (M261): how many packets each input goes in now, the loss it is sized by, and
		// the input packets sent.
		uint32_t inputRepeats = 0;
		uint32_t lossPerMille = 0;
		uint64_t inputPackets = 0;
		uint32_t rollbackWindow = 0;
		uint64_t batchesReceived = 0;
		uint64_t batchesIgnored = 0; // stale, or older than the frames we still know
		double stalledSeconds = 0.0; // time the prediction window was full and the clock was held
		double playingSeconds = 0.0;
		// The hybrid.
		uint64_t statesReceived = 0;
		uint64_t statesIgnored = 0; // older than the newest, against a base no longer kept, or corrupt
		uint64_t statesCorrupt = 0; // of them, corrupt (or not what we have: a carried record we lack)
		int64_t physicsBehind = 0;	// how far the physics is behind the server's newest tick heard of
	};

	GameClient();
	~GameClient();

	bool Start( const ClientOptions& options, double now );
	void Update( double now, const InputSampler& sampleInput );

	ClientState State() const
	{
		return m_state;
	}
	const std::string& RejectReason() const
	{
		return m_rejectReason;
	}

	// Tick the next Update will simulate (or, for a lite client, send input for).
	uint32_t CurrentTick() const
	{
		return m_session ? m_session->CurrentTick() : m_hybrid ? m_hybrid->PredictedTick() : m_liteTick;
	}

	void ResetMaxStats()
	{
		m_stats.simMsMax = 0.0;
	}

	// The model the server chose (known from its Welcome).
	net::NetModel Model() const
	{
		return m_model;
	}
	// The inputs model's session: null until the first Welcome, in the hybrid, and for a lite
	// client.
	RollbackSession* Session()
	{
		return m_session.get();
	}
	// The hybrid's: null until the first Welcome, in the inputs model, and for a lite client.
	HybridSession* Hybrid()
	{
		return m_hybrid.get();
	}
	const HybridSession* Hybrid() const
	{
		return m_hybrid.get();
	}
	// The hybrid: the first physics tick this client's physics was not the server's (UINT32_MAX:
	// none), and its bodies then (tests say what differed; a new welcome keeps them).
	uint32_t FirstDesyncTick() const
	{
		return m_firstDesyncTick;
	}
	const std::vector<HybridSession::BodyAt>& FirstDesyncBodies() const
	{
		return m_firstDesyncBodies;
	}
	// Either session's simulation (null: none).
	Simulation* Sim()
	{
		return m_session ? &m_session->Sim() : m_hybrid ? &m_hybrid->Sim() : nullptr;
	}
	// The frame the newest tick was simulated with, either session's.
	const InputFrame* LastSimulatedFrame() const
	{
		return m_session ? m_session->LastSimulatedFrame() : m_hybrid ? m_hybrid->LastSimulatedFrame() : nullptr;
	}
	// What the server has confirmed: the inputs model's confirmed frames, the hybrid's physics tick
	// (the tick its physics world is at).
	uint32_t ConfirmedTick() const
	{
		return m_session ? m_session->ConfirmedTick() : m_hybrid ? m_hybrid->PhysicsTick() : 0;
	}

	// The map the server sent. Presentation uses its name to find the map's visuals.
	const LevelLayout& Map() const
	{
		return m_map;
	}
	uint64_t MapHash() const
	{
		return m_mapHash;
	}
	// Public presentation values at the latest accepted frame boundary.
	const IntegerResults& Results() const
	{
		return m_results;
	}
	// What the server's mods declared: field, event and action names. Empty until joined.
	const ModSchema& Schema() const
	{
		return m_schema;
	}
	// Changes whenever a new schema arrives (a different server), so users can rebind.
	uint64_t SchemaGeneration() const
	{
		return m_schemaGeneration;
	}
	// Players' names by slot, as the server last sent them ("" for an empty slot).
	const std::array<std::string, kMaxPlayers>& Names() const
	{
		return m_names;
	}
	uint64_t NamesGeneration() const
	{
		return m_namesGeneration;
	}
	// Typed text: send words into a channel; the lines mods said, newest last (at most 32 kept),
	// and how many came in all.
	void SendText( const std::string& channel, const std::string& text );
	const std::vector<net::MsgText>& Texts() const
	{
		return m_texts;
	}
	uint64_t TextCount() const
	{
		return m_textCount;
	}
	// The lists' rows the mods published (M292: a shop's offers), by list, and how often any came.
	using Rows = std::vector<std::vector<std::pair<std::string, std::string>>>;
	const std::map<std::string, Rows>& PublishedRows() const
	{
		return m_rows;
	}
	uint64_t RowsGeneration() const
	{
		return m_rowsGeneration;
	}
	// This player's private fields, as the server last sent them (all 0 until it does).
	const Blackboard& Privates() const
	{
		return m_privates;
	}
	PlayerSlot Slot() const
	{
		return m_slot;
	}
	// True once we have been in the game; reconnects resume the same player.
	bool HasJoined() const
	{
		return m_token != 0;
	}

	// Fraction of the way to the next tick, for render interpolation.
	float TickAlpha() const;

	// Increments whenever the world was replaced wholesale (welcome / resync), so presentation can
	// snap instead of smoothing.
	uint64_t ResetGeneration() const
	{
		return m_resetGeneration;
	}

	const Stats& GetStats() const
	{
		return m_stats;
	}

	// Test hook: lose the connection without telling the server.
	void DropConnectionHard();

private:
	void HandleEvent( const net::NetEvent& ev, double now );
	void HandleMap( net::MsgMap& msg, net::PeerId peer );
	void HandleWelcome( net::MsgWelcome& msg, double now );
	void Advance( double now, const InputSampler& sampleInput );
	void OnServerTick( uint32_t tickAfter, double now );
	void HandleFrameBatch( ByteReader& r, double now );
	void HandleState( ByteReader& r, double now );
	bool ApplyResults( InputFrame& frame );
	bool UseFrameBatch( uint32_t firstTick, uint32_t count, const uint8_t* body, size_t size );
	void UpdateRollbackWindow( double rttTicks, double frameDt );
	uint32_t AckTick() const;
	void SendInputs();
	void VerifyChecksums();
	void BeginReconnect( double now );
	void Log( const char* fmt, ... ) const;

	ClientOptions m_options;
	net::Transport m_transport;
	// Inputs of recent authoritative frames (delta bases for batches), indexed by tick % size.
	struct KnownInputs
	{
		uint32_t tick = UINT32_MAX;
		net::InputArray inputs{};
	};
	std::vector<KnownInputs> m_knownInputs;
	// The hybrid's: the pushers' places of recent frames, by tick % size (a batch's first frame codes
	// its against the frame before: M256), and the tick its frames began (its snapshot's: it has no
	// frame before that one).
	struct KnownPushers
	{
		uint32_t tick = UINT32_MAX;
		std::vector<PusherPlace> pushers;
	};
	std::vector<KnownPushers> m_knownPushers;
	uint32_t m_framesFrom = 0;
	std::vector<InputFrame> m_batchScratch;
	// Batches that begin after the frames we have: packets overtake one another, and since a batch
	// no longer starts at our acknowledgement, the one that fills the hole may be the next to come.
	struct WaitingBatch
	{
		uint32_t firstTick = 0;
		uint32_t count = 0;
		std::vector<uint8_t> body;
	};
	std::vector<WaitingBatch> m_waitingBatches;
	uint32_t m_liteConfirmed = 0;
	double m_windowShrinkTimer = 0.0;
	std::unique_ptr<RollbackSession> m_session;
	// The hybrid: its session, the frames it has (every one before this tick), the characters'
	// states kept as bases (decoded, the newest last), and the newest one, acknowledged.
	net::NetModel m_model = net::NetModel::Inputs;
	uint32_t m_stateEvery = 2;
	std::unique_ptr<HybridSession> m_hybrid;
	uint32_t m_hybridFrames = 0;
	double m_hybridDesyncAskedAt = -1.0; // (the hybrid: when it last asked for the world again; < 0: not)
	uint32_t m_firstDesyncTick = UINT32_MAX;
	std::vector<HybridSession::BodyAt> m_firstDesyncBodies;
	std::vector<uint64_t> m_checksumScratch;
	std::deque<net::StateFrame> m_stateFrames;
	uint32_t m_stateAck = 0;
	// M257: the server's events at characters heard lately, by serial (one sent again, a state that
	// had it lost or late, is not heard twice), and when (forgotten once none could come again).
	std::unordered_set<uint32_t> m_heardSerials;
	std::deque<std::pair<uint32_t, uint32_t>> m_heardAt; // (tick, serial), oldest first
	SimConfig m_config;
	// The map the server sent on join. The session is rebuilt when it changes.
	LevelLayout m_map;
	uint64_t m_mapHash = 0;		   // the level it has (MsgMap), 0: none yet
	uint64_t m_sessionMapHash = 0; // the one its session was made for
	IntegerResults m_results;
	bool m_selectiveRepair = false;
	ResultRepair m_resultRepair;
	ModSchema m_schema;
	uint64_t m_schemaGeneration = 0;
	std::array<std::string, kMaxPlayers> m_names;
	uint64_t m_namesGeneration = 0;
	Blackboard m_privates;
	std::vector<net::MsgText> m_texts;
	uint64_t m_textCount = 0;
	std::map<std::string, Rows> m_rows;
	uint64_t m_rowsGeneration = 0;

	ClientState m_state = ClientState::Idle;
	std::string m_rejectReason;
	PlayerSlot m_slot = 0;
	uint64_t m_token = 0;
	bool m_connectPending = false;
	double m_nextConnectAttempt = 0.0;
	double m_lastNow = 0.0;

	// Clock sync
	uint32_t m_latestServerTick = 0;
	uint32_t m_liteTick = 0;
	double m_clockOffset = 0.0; // server tick ~= now * rate + offset, at the moment a message arrives
	bool m_haveClock = false;
	double m_latestFrameTime = 0.0;
	double m_accumulator = 0.0;
	double m_lastUpdate = -1.0;

	// Sent-input history, indexed by tick % size.
	struct SentInput
	{
		uint32_t tick = UINT32_MAX;
		PlayerInput input{};
	};
	std::vector<SentInput> m_inputHistory;
	uint32_t m_newestInputTick = 0;
	bool m_haveInput = false;
	// The newest tick each of the last packets carried: how many ticks a packet goes for (M261).
	uint32_t m_sentThrough[8] = {};
	uint32_t m_sends = 0;
	uint8_t m_inputSequence = 0;
	// The server's count of this client's input packets lost (MsgInputLoss); -1 until it says.
	int32_t m_inputLoss = -1;

	std::vector<net::MsgChecksum> m_pendingChecksums;
	uint64_t m_resetGeneration = 0;
	Stats m_stats;

	std::vector<net::NetEvent> m_events;
	std::vector<uint8_t> m_buffer;
};

} // namespace cb
