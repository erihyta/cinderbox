#pragma once

#include "../materials/material_stream.h"
#include "../score_stream.h"

namespace cb::rules
{
// Fixed native operations for two experiments. A missing operation is disabled.
// Only the shared award exposes an amount. Only public conditions have a binding.
struct Definitions
{
	std::optional<score_test::Kind> award;
	std::optional<materials::Mode> condition;
	uint32_t points = 0;
	std::optional<materials::Rule> binding;
	bool operator==( const Definitions& ) const = default;
};

std::optional<Definitions> Decode( const std::vector<uint8_t>& bytes );
} // namespace cb::rules
