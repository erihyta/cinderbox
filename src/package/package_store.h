#pragma once

// The store's check (step 6b, M305.2; docs/step6b-plan.md §11): what may enter a store, where players
// fetch the packages servers name. A store is a folder (until its hosting is decided, E10) of
// <mod>/<sha256>.cbpackage, the layout workshop.gd fetches from. A package enters only when the reader
// reads it (every check the game makes) and what it uses is within the store's limits, so no one can
// download one the game would refuse, or one past what a store takes.

#include "package_format.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cb::package
{

// What one package may use, past the reader's own caps (package_format.h). Generous for what ships: the
// largest package today (the gun, with the local rifle) is 300 KB, 1070 triangles, 46 parts, 2.7 s of
// sound; the brawl's 4284 triangles are the most.
struct StoreLimits
{
	uint64_t bytes = 16u << 20;
	uint32_t triangles = 100000;
	uint32_t vertices = 200000;
	uint32_t textureBytes = 32u << 20;
	uint32_t soundMilliseconds = 120000;
	uint32_t parts = 4096;
	// One with a map in it, instead: a level is many meshes and pictures (about 30 materials at 1024 x 1024).
	uint64_t mapBytes = 128u << 20;
	uint32_t mapTriangles = 2000000;
	uint32_t mapVertices = 2000000;
	uint32_t mapTextureBytes = 256u << 20;
	uint32_t mapParts = 40000;
};

// Why a file may not enter a store ("" when it may): read by the package reader, its budgets within
// `limits`. `read`, when given, gets the package.
std::string StoreRefusal( const std::vector<uint8_t>& bytes, const StoreLimits& limits, Package* read = nullptr );

// Adds a file to the store folder `store`: at <mod>/<sha256>.cbpackage (the package's own mod, the file's
// hash), when StoreRefusal accepts it; written under a temporary name and renamed, so whoever reads
// the store never sees half of one. True and where it is (already there: the same), or false and why
// (nothing written then).
bool AddToStore( const std::string& store, const std::vector<uint8_t>& bytes, const StoreLimits& limits, std::string& path, std::string& why );

// Every file of a store folder, checked again: each a .cbpackage at its own place (its mod's folder, its
// hash's name) that StoreRefusal accepts. What is wrong, one a line ("<mod>/<file>: why"); `packages`
// gets how many files were looked at.
std::vector<std::string> CheckStore( const std::string& store, const StoreLimits& limits, size_t& packages );

} // namespace cb::package
