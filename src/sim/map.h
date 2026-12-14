#pragma once

// Map files (.cbmap): the collision and spawn data of a level, baked from an authored scene.
//
// Maps are authored in the Godot editor and baked when saved (CbMap), into the mod's package. The server
// never reads a Godot scene: it loads the baked map, and every client has the same bytes (from the package,
// or sent), so both sides build the level from exactly them.
//
// Everything is stored as little-endian fixed-point integers, because a map has to produce
// bit-identical floats on every platform and toolchain:
//   positions and extents: 1/1024 m     angles: 1/4096 rad
// Both grids are powers of two, so quantizing (v * grid, rounded) and dequantizing (i / grid) are
// exact operations, not approximations that a different libm could round differently.
//
// Layout:
//   "CBMP", u32 version, u32 flags, u32 nameLength, name bytes (no terminator),
//   i32 spawnCenter[3], i32 spawnRadius,
//   u32 hullCount,    per hull:   u32 pointCount, i32 point[3] each          (version 5 on)
//   u32 meshCount,    per mesh:   u32 vertexCount, i32 vertex[3] each, u32 triangleCount,
//                                 u32 index[3] each (counter-clockwise)          (version 7 on)
//   u32 fieldCount,   per height field: u32 countX, u32 countZ, i32 scale[3],
//                                 i32 height each (countX * countZ, row by row along z),
//                                 u32 holeCount, u32 cell each (a hole)         (version 7 on)
//     (version 17 on: a mesh's vertices, all x, all y, all z; its indices; a height field's heights
//      each as how far it is from what its neighbours say, near 0 for most: every lowest byte, then
//      every next one. As large as before, and deflated a third.)
//   u32 staticCount,  per static: a piece
//   u32 setCount,     per set:    u32 pieceCount, each a piece (in the body's frame)  (version 6 on)
//     a piece: u8 kind, u8 pad[3], i32 center[3], i32 halfExtents[3], i32 pitch, i32 yaw, i32 roll,
//              u32 hull
//              (version 4: no hull; version 3: i32 center[3], i32 halfExtents[3], i32 pitch,
//               i32 yaw: a box)
//   u32 propCount,    per prop:   u8 kind, u8 pad[3], i32 position[3], i32 halfExtents[3],
//                                 i32 mass, density, friction, bounce, [rolling, drag (version 8 on)]
//   u32 templateCount, per template: name, visual, u32 componentCount,
//                        per component: u32 componentId, u32 fieldCount,
//                          per field: u32 fieldId, i32 value[3]
//                        u32 shapes, u32 look                                    (version 6 on)
//                        u32 pieceCount, per piece: u32 template, i32 position[3],
//                          i32 pitch, i32 yaw, i32 roll                          (version 9 on)
//                          u32 held                                              (version 10 on)
//                        u32 linkCount, per link: u32 a, u32 b (pieces that touch)  (version 10 on)
//                        u32 glue (newtons)                                    (version 11 on)
//   u32 instanceCount, per instance: u32 templateIndex, i32 position[3], i32 pitch, i32 yaw,
//                        i32 roll                                                (version 6 on)
//   u32 spawnTemplate (kNoTemplate for none)
//   u32 bodyCount,    per body:   name, i32 feet[3], i32 yaw                     (version 12 on)
//   u32 placeCount,   per place:  tag, i32 at[3], i32 yaw, i32 radius            (version 13 on)
//   u32 jointCount,   per joint:  u8 kind, u8 aKind, u8 bKind, u8 pad, u32 aIndex, u32 bIndex,
//                                 i32 at[3], i32 to[3], i32 axis[3] (1/4096), i32 length, i32 stiffness
//                                 (thousandths)                                   (version 14 on)
//
// Component and field ids are name hashes (see reflect.h), so the registry can grow and be
// reordered without invalidating baked maps: unknown entries are dropped when the map is read.
//
// (A map a mod brings is named by the mod, or MOD.MAP: night, arena.night.)
//
// Names (of the map, of templates, and of the prefab a template draws as) are the only text in the
// file and the only parts the simulation ignores: they tell a client what to draw. Everything else
// is collision and initial state the server and clients must agree on.
//
// The order of the entries is the order in which entities are created, which decides flecs ids,
// Box3D body order and therefore every state hash. It is part of the format: never reorder a
// baked map without rebaking every client and the reference hashes.

#include "level.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cb
{

// 17: meshes and heights as differences. 16: a wheel's joint (a CbWheel). 15: a template's parts and the joints between them (a kind of several bodies). 14: joints between its bodies (a CbJoint). 13: places mods name (a CbSpawn's tag). 12: characters' bodies the map places. 11: a breakable's glue. 10: which pieces of a breakable hold it up, and which touch (holes). 9: breakable templates (their pieces). 8: a prop's rolling and drag. 7: triangle meshes and height fields. 6: bodies of several shapes, a template's look, an
// instance's roll. 5: hulls. 4: a static's shape and roll. 3: a prop's body.
inline constexpr uint32_t kMapVersion = 17;
// A kind of several bodies: its parts and joints at most.
inline constexpr uint32_t kMaxTemplateParts = 32;
inline constexpr uint32_t kMaxTemplateJoints = 64;
// Characters' bodies a map may place.
inline constexpr uint32_t kMapBodyLimit = 256;
// Places a map may name.
inline constexpr uint32_t kMapPlaceLimit = 256;
// Joints a map may make.
inline constexpr uint32_t kMapJointLimit = 1024;
// Pieces a breakable may come apart into, and pairs of them that touch.
inline constexpr uint32_t kMapPieceLimit = 256;
inline constexpr uint32_t kMapPieceLinkLimit = 4096;
// The oldest version still read (what it lacks takes its old meaning).
inline constexpr uint32_t kMapOldestVersion = 3;

// Fixed-point grids. Powers of two, see above.
inline constexpr float kMapPositionScale = 1024.0f;
inline constexpr float kMapAngleScale = 4096.0f;
// A body's numbers (kilograms, friction, bounce), in thousandths.
inline constexpr float kMapBodyScale = 1000.0f;

inline constexpr uint32_t kMapNameLimit = 64;

// Points a hull may be given (Box3D keeps at most 128 of them as its corners).
inline constexpr uint32_t kMapHullPointLimit = 1024;
// Shapes one body may have.
inline constexpr uint32_t kMapSetPieceLimit = 64;
// A triangle mesh's vertices and triangles, and a height field's points along a side.
inline constexpr uint32_t kMapMeshVertexLimit = 262144;
inline constexpr uint32_t kMapMeshTriangleLimit = 524288;
inline constexpr uint32_t kMapHeightFieldSideLimit = 2049;
// What a map may come to: what moves and what stands (pieces of the level, props, placed entities, each
// piece of a breakable: every one is a body in the physics world, which the server sends to who joins),
// and its file.
inline constexpr uint32_t kMapThingLimit = 16384;
inline constexpr size_t kMapByteLimit = size_t( 64 ) << 20;

// Largest magnitude a quantized value can hold (int -> float stays exact below 2^24).
inline constexpr float kMapPositionLimit = 16000.0f;

// The grid conversions. Both are exact: the scales are powers of two, roundf is a specified exact
// operation, and int -> float is exact below 2^24. Authored component values use them too.
int32_t MapQuantize( float value, float scale );
float MapDequantize( int32_t value, float scale );

// Whether Box3D makes a hull of these points: not when they all lie in a plane or on a line. A
// map's are checked when it is read, so the simulation can build every one.
bool MapHullBuilds( const std::vector<b3Vec3>& points );

// Rounds every value in the layout onto the storage grid, so that serializing and reading it back
// yields exactly the same floats. Call this on any layout built in code.
void QuantizeLayout( LevelLayout& layout );

// The bodies a world of this map starts with.
size_t MapThings( const LevelLayout& layout );

// Whether a map of `bytes` bytes is one a server can run and send; else `error` says why, and what to do.
bool MapFits( const LevelLayout& layout, size_t bytes, std::string& error );

// `layout` must already be quantized; values off the grid are rounded (and large ones clamped).
void SerializeMap( const LevelLayout& layout, std::vector<uint8_t>& out );

// Returns false and sets `error` when the data is not a readable map.
bool DeserializeMap( const uint8_t* data, size_t size, LevelLayout& out, std::string& error );

// Identity of a map, for the join handshake and logs.
uint64_t MapHash( const uint8_t* data, size_t size );

// Reads a .cbmap file, keeping the raw bytes (the server forwards them to clients unchanged).
bool LoadMapFile( const std::string& path, LevelLayout& out, std::vector<uint8_t>& bytes, std::string& error );

bool WriteMapFile( const std::string& path, const std::vector<uint8_t>& bytes, std::string& error );

} // namespace cb
