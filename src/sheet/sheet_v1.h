#pragma once

// What every sheet shares, whatever reads it: its version, its declarations, the files it reads
// besides itself. A sheet is version 2 (docs/sheets.md, sheet_v2.h), its first line "cbsheet 2";
// version 1's spelling is no longer a sheet's, only the lines version 2 is read
// into: the lowering's (sheet_rules.h), each said at the line it came from.

#include "sheet_rules.h"

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace cb::sheet
{

// The version a sheet's first line says ("cbsheet N"): 0 without one, -1 for a word that is no number.
int SheetVersion( const std::string& text );
// What is said of a sheet this compiler does not read (the server reading a mod's sheets, publishing,
// cb_sheet check, the editor): one of version 1, or of none; empty for a version 2 sheet, or one with
// nothing in it.
std::string NotReadable( const std::string& text );

// A sheet in the one style: indented with tabs (four columns each), no spaces at the ends of lines,
// at most one blank line in a row, one newline at the end. False, with why, when the result would
// not parse to what the sheet did.
bool FormatSheet( const std::string& text, std::string& formatted, std::string& why );

// What a sheet means, for comparing two spellings of it: its rules and its mistakes as Dump writes
// them, without line numbers and with every dictionary's keys in order.
std::string Meaning( const std::string& text );

// --- Declarations: the names a sheet brings, as its lowering's lines say them, one each ---------
//
// (Version 2's sections say them: tuning, state, inputs, events, tags, statuses: sheet_v2.h.)
//
//   field gun.ammo int                      a field of the player (the default), sent to its player
//   field team.id int shared                ... sent to every player
//   field shop.coins int private            ... its player's alone, never shown on others
//   field deathmatch.round int on world     the game's, one for everyone
//   field gun.rounds int on item = 12       a field of each copy of the item, what a new one starts with
//   event brawl.jab.hit                     an event (said at a character: heard by who sees it)
//   event deathmatch.kill everyone          ... heard by every player
//   action reload key R                     a key a player presses (R by default)
//   param gun.damage 25                     a number of the item whose scene holds the sheet: the
//   param gun.reload_seconds 1.5 s          server's item property, and this sheet's word for it
//   status stunned                          a timed flag on a player (M288): applied, read, blocking
//
// The server declares a sheet's fields, events and actions for the mod whose item has it (after
// the mod's C++: a name the C++ declares with another type is a mistake when the server starts);
// the item's bake writes its params and its item fields into items/<kind>.cfg. In the sheet, a
// param is its number wherever an expression names it. Units (s, m, m/s, deg) may follow a number
// anywhere; they are checked against the word they are for, and dropped.
struct Declaration
{
	enum class Kind
	{
		Field,
		Event,
		Action,
		Param,
		Status, // (M288) a timed flag on a player: stunned
		Tag, // (M296) a name motions carry (tags NAME) and are blocked by or cancel: attack
	};
	Kind kind = Kind::Field;
	int line = 0;
	std::string name;
	std::string type = "int";	// a field's: int, float, bool, timer (a float that counts down to 0, a second a second)
	std::string on = "player";	// a field's: player, world, item
	bool shared = false;		// a field's: sent to every player
	bool privately = false;		// a field's: its player's alone
	bool everyone = false;		// an event's
	std::string key;			// an action's
	double value = 0.0;			// a param's; an item field's start
};
std::vector<Declaration> ReadDeclarations( const std::string& text, Strings& errors );
// The names a sheet declares as its expressions may write them: whole (gun.rounds), and in a
// version 2 sheet as written too (rounds, tk.reach): what the editor colours as a name.
std::set<std::string> DeclaredNames( const std::string& text );
// The words of the language (what starts a line, a section or a block, the small words, the options):
// what the editor colours and completes as a word.
const std::set<std::string>& SheetWords();

// --- The files a sheet reads besides itself ------------------------------------------------------
//
// A version 2 sheet reads the file it extends (item gun.pistol extends gun) and its mod's common
// file (common brawl), each found among the host's sheets by its kind line. Their lines are
// kFromUsed + N and kFromCommon + N, said at this sheet's kind line.

// How a sheet reads another, by its res:// path: each host's (the editor's files, a workshop item's,
// the command line's folder).
using SheetLoader = std::function<bool( const std::string& path, std::string& text )>;
void SetSheetLoader( SheetLoader loader );
const SheetLoader& TheSheetLoader();

// The res:// paths of the sheets a loader reads: what a version 2 sheet finds the file it
// extends and its mod's common file among, each by its kind line ("item gun", "common brawl"). Each
// host's, with its loader. None: neither is found.
using SheetLister = std::function<Strings()>;
void SetSheetLister( SheetLister lister );
const SheetLister& TheSheetLister();
// The sheets of a project's folder as res:// paths, as the cook takes them (not under bin/, starters/,
// placeholder/ or a folder whose name starts with a dot): cb_sheet's and the tests' lister.
Strings SheetsInFolder( const std::string& folder );

inline constexpr int kFromUsed = 100000; // the lines of the sheet it extends
inline constexpr int kFromCommon = 200000; // a version 2 sheet's mod's common file's lines

} // namespace cb::sheet
