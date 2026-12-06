#pragma once

// What is inside a package, fed broken: the code that reads a package's sheets, simulation files and ozz
// archives once the package reader has taken its container apart (docs/testing.md, Fuzzing). One entry,
// run by libFuzzer (cb_inside_fuzz, CI's fuzz job) and by the tests' own short run (cb_tests
// inside_mutations, on every machine).
//
// An input's first byte says what the rest is:
//
//   e  an expression: compiled and run, by the game's evaluator and the simulation's
//   s  a sheet: parsed (a sheet it uses given), its declarations read, formatted, its names checked
//   m  a shipped motion set with one file replaced (its parts, or a sheet they name): compiled as
//      the server compiles it
//   c  a motions file, as the server compiles a set's sheets to: compiled
//   g  a state machine (graph.cfg): compiled
//   a  a shipped character or animation pack with one file replaced (anim.cfg, graph.cfg,
//      hitboxes.cfg, an ozz archive): loaded as the server loads it, its clips sampled
//   i  an item's body (items/<kind>.cfg): read
//   o  an ozz archive: checked (ozz_check.h), and when it passes, loaded and sampled at many times
//
// For m and a the next two bytes choose which shipped set and which of its files; the rest is that
// file. What is shipped is read from the repository (CB_SOURCE_DIR) once.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cb::fuzz
{

void Inside( const uint8_t* data, size_t size );

// The inputs made of what ships, each with its first bytes: the corpus a run starts from.
std::vector<std::vector<uint8_t>> InsideSeeds();

} // namespace cb::fuzz
