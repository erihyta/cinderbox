#pragma once

// Cooking a package from a mod's project folder (step 6b, M299; docs/step6b-plan.md §6), on the
// modder's machine: what the simulation reads and the sheets, as they are, by the paths they have
// in the project. Plain C++: Publish's cooker (the extension's CbPackageFile.cook) runs it and adds the
// pack; the tests and the server's names cook a mod's folder in memory with it, so everything reads
// cooked chunks. From M300 the cooker in the extension adds what only Godot can read (the looks).

#include "package_format.h"

namespace cb::package
{

// Under `dir` (a client project), as simcfg and ozz chunks: items/*.cfg, motions/*.cfg,
// anim/<pack>/anim.cfg, graph.cfg and *.ozz, characters/<name>/anim.cfg, graph.cfg, hitboxes.cfg and
// *.ozz; and every *.cbsheet (but under bin/, starters/, placeholder/ and a folder whose name starts
// with a dot) as a sheet chunk named res://PATH. What a mod's pack has carried of them (its export
// preset's filters), in the order of their names. `out.mod` is `mod`. False and why when `dir` is
// not a folder, or a file cannot be read.
bool CookFolder( const std::string& dir, const std::string& mod, Package& out, std::string& why );

// The package's file: written (Write), then read back by the reader (Read: the cooker cannot write
// what a game refuses). False and why then; `read`, when given, gets what was read.
bool Cook( const Package& item, std::vector<uint8_t>& out, std::string& why, Package* read = nullptr );

} // namespace cb::package
