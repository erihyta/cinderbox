#pragma once

// Version 2 of the sheets (step 6c: docs/sheets2.md), its first line "cbsheet 2". It is read
// into the lowering's lines: version 1's spelling, each line with the line of the sheet it came from,
// so the lowering (sheet_rules.cpp) and the bake are the ones version 1 has, and a sheet means the
// same in both spellings. What version 2 says that today's rules cannot run yet (a query's named
// result, a set kept across abilities, on end, start and stop) is a mistake that says so.
//
//   cbsheet 2
//   item gun.pistol extends gun          its kind and name; the name's first part is its mod
//   from item: use, hit                  what it reads of other mods
//   tuning / assets / state / inputs / events / tags / statuses / define / routine
//   ability Fire                         abilities, then reactions (or controls, in a hud file)
//
// Internal to src/sheet: the public words are sheet_v1.h's (SheetVersion, ParseRules, ...).

#include "sheet_tree.h"

#include <set>
#include <string>

namespace cb::sheet
{

// A version 2 sheet as the lowering's lines, with what it extends and its mod's common file composed
// in (their lines kFromUsed + N and kFromCommon + N). Its mistakes as "line N: why".
Source ReadVersion2( const std::string& text, Strings& errors );

// The names a version 2 sheet declares, as it writes them (rounds, tk.reach) and whole (gun.rounds):
// what the editor colours as a name.
std::set<std::string> Version2Names( const std::string& text );

} // namespace cb::sheet
