#pragma once

// The names a server's mods declare, and what a sheet's expressions get wrong.
//
// A sheet is written against names a server mod declares ("combat.health", "melee.hit", "frag.push"),
// typed by hand: one typed wrong reads as 0, never fires, and says nothing. The server's build writes
// what every mod compiled into it declares to cinderbox_names.cfg (cb_server --dump-names), in every
// mod's project. A sheet is checked against that file and the names it declares itself, here, so the
// editor (cue_names.h, as it is typed), `cb_sheet check` and the cook (check_names.gd) say the same.
//
// Every expression of a sheet is compiled too, names file or not: one that is not an expression, and
// one that reads a curve (a sheet has none yet), is said at its line.

#include "sheet_value.h"

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace cb::sheet
{

struct Names
{
	bool known = false; // a names file was read
	std::map<std::string, std::set<std::string>> byKind; // "field" -> its names; event, action, item, intent, status, ...
	std::set<std::string> declared;						  // what an expression may name: fields, events, item kinds, statuses, rows

	bool Has( const char* kind, const std::string& name ) const;
};

// cinderbox_names.cfg's text: false, and nothing known, when it is not one. The engine's own cues
// (spawned, footstep, ...) are among its events.
bool ReadNames( const std::string& text, Names& out );

// The names with what a sheet declares itself (field, event, action, status, tag).
Names WithSheet( const Names& names, const std::string& text );

// " (did you mean NAME?)" for the closest of `among`, when one is close enough to be what was meant;
// empty otherwise.
std::string DidYouMean( const std::string& name, const std::set<std::string>& among );

// What a property of a node (or of a rule a sheet becomes) holds.
enum class Holds
{
	Event,
	Action,
	Item,
	Intent,
	Status,
	Expression,
	Expressions, // a list of them
	Format,		 // "{pistol.ammo} / 12": expressions between braces
	Sets,		 // a list of "ui.x = expression"
	Changes,	 // a list of "field op value"
};

struct NameEntry
{
	const char* cls;
	const char* property;
	Holds holds;
};

// Which properties of which nodes hold names, by class name.
const std::vector<NameEntry>& NameTable();

// The kind of name a property that holds one names ("event", "action", "item", "intent", "status"),
// or null.
const char* KindOf( Holds holds );

// A property's value, of what it holds (a list for Expressions, Sets and Changes; one text for the
// rest): what it names that nobody declares, each as "PROPERTY: why", into `out`. Nothing when the
// names are not known. Expressions that do not compile are left to whoever reads them.
void CheckValue( const Names& names, Holds holds, const Strings& values, const std::string& property, Strings& out );

// A sheet's mistakes by line (from 1; a used sheet's are said at its uses line): what cannot be read,
// expressions that are not ones or read a curve, and, when the names are known, what they name that
// neither a mod nor the sheet declares (with the closest name that is, when one is close). In the
// order of their lines.
std::vector<std::pair<int, std::string>> SheetProblems( const std::string& text, const Names& names );

// The same as "line N: why", as the sheet's other mistakes are said.
void SheetMistakes( const std::string& text, const Names& names, Strings& mistakes );

} // namespace cb::sheet
