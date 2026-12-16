#pragma once

#include "rules.h"

#include <string>

namespace cb::rules
{
struct Plan
{
	std::optional<score_test::Kind> award;
	uint32_t points = 0;
	std::optional<materials::Mode> condition;
	materials::Rule binding;
	std::optional<HeldForce> force;
	std::optional<Program> program;

	// Only the projection is published. The server keeps the original plan.
	std::vector<uint8_t> Publish() const;
};

constexpr size_t maxSource = 64 * 1024;
std::optional<Plan> Compile( const std::string& source, std::string& error );
} // namespace cb::rules
