#pragma once

// Test-only presentation stream. Each observer has its own visible set and
// revision. Material IDs resolve to resources installed with the fixture.
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace cb::materials
{
using Id = uint32_t;
using Packet = std::vector<uint8_t>;
using Conditions = std::map<Id, uint8_t>;
enum class Material : uint8_t { Steel = 1, Rust = 2 };
using Looks = std::map<Id, Material>;
enum class Mode : uint8_t { Results, Shared, Appearance };
enum class Status { Applied, Old, Gap, Invalid };

struct Rule
{
	uint8_t below = 30;
	uint8_t wear = 1;
	Material normal = Material::Steel, worn = Material::Rust;

	bool Valid() const;
	Material Bind( uint8_t value ) const { return value < below ? worn : normal; }
	bool Contact( Conditions& items, Id first, Id second ) const;
	bool operator==( const Rule& ) const = default;
};

struct World
{
	Rule rule;
	Conditions items;
};

enum class RuleSource { Inline, Declaration };

// Replace the visible set on entry, exit, a permission change or repair.
// The caller supplies only IDs visible to this observer. After a contact
// the authoritative world already contains the resulting values.
class Publisher
{
public:
	Packet Baseline( const World& world, Mode mode, const std::set<Id>& visible, RuleSource source = RuleSource::Inline );
	Packet AfterContact( const World& world, Id first, Id second );

private:
	Mode m_mode = Mode::Appearance;
	uint32_t m_revision = 0;
	Looks m_visible;
};

struct View
{
	uint32_t revision = 0;
	Mode mode = Mode::Appearance;
	std::optional<Rule> rule;
	Conditions known;
	Looks looks;

	Status Receive( const Packet& packet, const std::optional<Rule>& declared = {} );
	bool operator==( const View& ) const = default;
};
} // namespace cb::materials
