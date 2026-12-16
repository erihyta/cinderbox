#pragma once

#include "../materials/material_stream.h"
#include "../score_stream.h"
#include "reflect.h"
#include "schedule.h"

namespace cb::rules
{
// This fixture has one installed entity kind, one action and one boolean field.
inline constexpr char forceKind[] = "props.thruster";
struct HeldForce
{
	enum class Axis : uint8_t { Facing, Up };
	uint32_t entity = Fnv32( forceKind );
	uint8_t key = 0;
	Axis axis = Axis::Facing;
	uint16_t acceleration = 0;
	bool Valid() const
	{
		return entity == Fnv32( forceKind ) && key >= 'A' && key <= 'Z' && axis <= Axis::Up &&
			   acceleration > 0 && acceleration <= 1000;
	}
	bool operator==( const HeldForce& ) const = default;
};

// A missing operation is disabled.
// Only the shared award exposes an amount. Only public conditions have a binding.
struct Definitions
{
	std::optional<score_test::Kind> award;
	std::optional<materials::Mode> condition;
	uint32_t points = 0;
	std::optional<materials::Rule> binding;
	std::optional<HeldForce> force;
	std::optional<Program> program;
	bool operator==( const Definitions& ) const = default;
};

std::optional<Definitions> Decode( const std::vector<uint8_t>& bytes );
} // namespace cb::rules
