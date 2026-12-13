#pragma once

// A package made in code, one chunk of every kind the reader reads (M298): what the tests check
// the reader against, and what the fuzzer starts from (cb_package sample DIR writes it, and smaller ones).
// No scene is cooked yet (M299, M300): these stand in for what the cooker will write.

#include "package_format.h"

namespace cb::package
{

// A small WAV: `milliseconds` of a 16-bit mono tone at 22050 Hz.
std::vector<uint8_t> SampleWav( uint32_t milliseconds );

// A package of every kind of chunk: two text files, a sheet, a mesh (a box, skinned), two materials,
// a look (a node, a mesh part, a bone part), a sound, two textures, a scene (a HUD); `ozz`: an ozz
// archive's bytes to add as an ozz chunk (none: no ozz chunk).
Package SamplePackage( const std::vector<uint8_t>& ozz = {} );

// A scene with a few of its kinds, properties, values and parents changed at random, still of the
// shape the reader takes for the most part: a package somebody made by hand, which the checks build
// by the thousand (check_damaged_packages.gd). `kinds`: the names of kinds to change some to;
// `random`: the state of the numbers drawn (not 0).
void DamageScene( Scene& scene, const std::vector<std::string>& kinds, uint64_t& random );

} // namespace cb::package
