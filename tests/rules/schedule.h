#pragma once

#include "bytes.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace cb::rules
{
constexpr size_t maxFields = 32, maxJobs = 16, maxTerms = 8;
constexpr uint8_t literal = 255;
enum class Op : uint8_t { Equal, Less, AtLeast, Set, Add, Subtract };

struct Field
{
	std::string name;
	int32_t initial, low, high;
	std::string node;
	bool operator==( const Field& ) const = default;
};

// The right operand is either a field index or a signed literal.
struct Term
{
	Op op;
	uint8_t field, source;
	int32_t value = 0;
	bool operator==( const Term& ) const = default;
};

struct Job
{
	uint32_t period = 0; // zero means an external event
	std::string event;
	std::vector<Term> guards, writes;
	bool operator==( const Job& ) const = default;
};

struct State
{
	uint32_t tick = 0, sequence = 0;
	std::array<int32_t, maxFields> values{};
	bool operator==( const State& ) const = default;
};

enum class Result { Applied, Old, Gap, Invalid, Conflict, Range, Budget };

// Validated once when compiled or decoded. One immutable program can serve
// many instances. Only the values, confirmed tick and event count are durable.
struct Program
{
	// A graph instance packs the fields of its connected nodes in one
	// state. Its stages run in declaration order at the same interval.
	uint32_t copies = 0, interval = 0;
	std::vector<Field> fields;
	std::vector<Job> jobs;
	bool operator==( const Program& ) const = default;
	std::string Finalize();
	std::optional<uint8_t> Find( std::string_view name ) const;
	State Initial() const;
	Result Advance( State& state, uint32_t through ) const;
	// Closed form for a single guarded increment, or exact cycle search
	// for ordered graphs. Other programs keep using Advance.
	bool CanCalculate() const { return m_linear >= 0 || copies != 0; }
	Result Calculate( State& state, uint32_t through, uint32_t* skipped = nullptr ) const;
	Result Event( State& state, uint32_t tick, uint32_t sequence, std::string_view name ) const;
	void Write( ByteWriter& out ) const;
	static std::optional<Program> Read( ByteReader& in, bool graph = false );
	std::vector<uint8_t> Snapshot( const State& state ) const;
	std::optional<State> Restore( const std::vector<uint8_t>& bytes ) const;

private:
	Result CalculateGraph( State& state, uint32_t through, uint32_t* skipped ) const;
	uint32_t m_counters = 0;
	uint64_t m_identity = 0;
	int m_linear = -1;
};
} // namespace cb::rules
