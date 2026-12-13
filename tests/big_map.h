#pragma once

// A map as big as one may be: terrain of `fieldSide` points a side (a metre apart, hills and bumps, a few
// holes) and a triangle mesh of `meshSide` points a side (a rocky plateau on it), with balls and boxes
// dropped on both. Made of whole numbers, so every build makes the same.

#include "level.h"
#include "map.h"

#include <algorithm>
#include <cstdint>

namespace cb::test
{

inline uint32_t MixBits( uint32_t x )
{
	x ^= x >> 16;
	x *= 0x7FEB352Du;
	x ^= x >> 15;
	x *= 0x846CA68Bu;
	return x ^ ( x >> 16 );
}

// Smooth ground: what `cell` points apart are given, blended between them; 0 to 1024.
inline int32_t Ground( int32_t x, int32_t z, int32_t cell, uint32_t seed )
{
	const int32_t cx = x / cell, cz = z / cell, fx = x % cell, fz = z % cell;
	auto at = [&]( int32_t i, int32_t k ) { return int32_t( MixBits( seed + uint32_t( i ) * 0x9E3779B9u + uint32_t( k ) * 0x85EBCA6Bu ) & 1023u ); };
	const int32_t near = at( cx, cz ) * ( cell - fx ) + at( cx + 1, cz ) * fx;
	const int32_t far = at( cx, cz + 1 ) * ( cell - fx ) + at( cx + 1, cz + 1 ) * fx;
	return int32_t( ( int64_t( near ) * ( cell - fz ) + int64_t( far ) * fz ) / ( int64_t( cell ) * cell ) );
}

inline LevelLayout BigMap( uint32_t meshSide, uint32_t fieldSide )
{
	LevelLayout map;
	map.name = "big";
	const float half = 0.5f * float( fieldSide - 1 );
	LevelHeightField field;
	field.countX = fieldSide;
	field.countZ = fieldSide;
	field.heights.reserve( size_t( fieldSide ) * fieldSide );
	auto terrain = []( int32_t x, int32_t z ) {
		// (On the map's grid: 1024 to the metre. Hills of 60 m, rises of 8, bumps of 1.)
		return float( Ground( x, z, 256, 1 ) * 60 + Ground( x, z, 32, 2 ) * 8 + Ground( x, z, 5, 3 ) ) / 1024.0f;
	};
	for ( uint32_t z = 0; z < fieldSide; ++z )
	{
		for ( uint32_t x = 0; x < fieldSide; ++x )
		{
			field.heights.push_back( terrain( int32_t( x ), int32_t( z ) ) );
		}
	}
	field.holes.assign( size_t( fieldSide - 1 ) * ( fieldSide - 1 ), 0 );
	for ( uint32_t i = 0; i < 64; ++i )
	{
		field.holes[MixBits( i + 99 ) % field.holes.size()] = 1;
	}
	map.heightFields.push_back( std::move( field ) );
	map.statics.push_back( { { -half, 0.0f, -half }, { 2.0f * half, 70.0f, 2.0f * half }, 0.0f, 0.0f, 0.0f, ShapeKind::HeightField, 0 } );

	// The plateau: 80 m up over the terrain's middle, its points a quarter of a metre apart.
	LevelMesh mesh;
	const float reach = 0.125f * float( meshSide - 1 );
	for ( uint32_t z = 0; z < meshSide; ++z )
	{
		for ( uint32_t x = 0; x < meshSide; ++x )
		{
			const int32_t h = Ground( int32_t( x ), int32_t( z ), 40, 4 ) * 3 + Ground( int32_t( x ), int32_t( z ), 3, 5 ) / 4;
			mesh.vertices.push_back( { 0.25f * float( x ) - reach, float( h ) / 1024.0f, 0.25f * float( z ) - reach } );
		}
	}
	for ( uint32_t z = 0; z + 1 < meshSide; ++z )
	{
		for ( uint32_t x = 0; x + 1 < meshSide; ++x )
		{
			const uint32_t a = z * meshSide + x, b = a + 1, c = a + meshSide, d = c + 1;
			mesh.indices.insert( mesh.indices.end(), { a, c, b, b, c, d } );
		}
	}
	map.meshes.push_back( std::move( mesh ) );
	map.statics.push_back( { { 0.0f, 80.0f, 0.0f }, { reach, 4.0f, reach }, 0.0f, 0.0f, 0.0f, ShapeKind::Mesh, 0 } );

	const float apart = std::min( 4.0f, reach * 0.2f );
	for ( int32_t i = 0; i < 64; ++i )
	{
		const float x = apart * float( i % 8 - 4 ), z = apart * float( i / 8 - 4 );
		const ShapeKind kind = i % 2 == 0 ? ShapeKind::Sphere : ShapeKind::Box;
		const b3Vec3 size = kind == ShapeKind::Sphere ? b3Vec3{ 0.4f, 0.0f, 0.0f } : b3Vec3{ 0.4f, 0.4f, 0.4f };
		map.props.push_back( { kind, { x, 88.0f, z }, size } );
		// (And out on the terrain, beyond the plateau.)
		map.props.push_back( { kind, { x + reach + 20.0f, 75.0f, z }, size } );
	}
	map.spawnCenter = { 0.0f, 86.0f, 0.0f };
	map.spawnRadius = 4.0f;
	QuantizeLayout( map );
	return map;
}

} // namespace cb::test
