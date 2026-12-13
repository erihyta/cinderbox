#pragma once

// A level's triangle meshes and height fields as Box3D keeps them: each one block of bytes, built once
// however many worlds have it (a server's, a game's, its camera's), read by all of them and changed by
// none. So a world's memory holds none of it: a snapshot does not copy it, and an image of a world sent
// to a joining game names it (its hash) instead of carrying it.

#include "level.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace cb
{

struct LevelSurface
{
	ShapeKind kind = ShapeKind::Mesh;
	uint64_t hash = 0; // Box3D's, of the bytes
	size_t byteCount = 0;
	const void* Data() const
	{
		return bytes.get();
	}

	struct Freed
	{
		void operator()( uint8_t* p ) const;
	};
	std::unique_ptr<uint8_t[], Freed> bytes;
};

// Built the first time it is asked for (any thread); null: Box3D made none of it.
std::shared_ptr<const LevelSurface> SurfaceOf( const LevelPart<LevelMesh>& mesh );
std::shared_ptr<const LevelSurface> SurfaceOf( const LevelPart<LevelHeightField>& field );

} // namespace cb
