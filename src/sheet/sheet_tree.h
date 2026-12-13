#pragma once

// The sheet compiler's front end (M293, step 6.5: docs/step6.5-plan.md). A version 1 sheet's lines
// become a tree (what is indented under a line is under it), with what it uses composed in, its lets
// and units resolved, and its declarations read. The lowering (sheet_rules.cpp) walks the tree into
// the rules the engine runs; nothing is written as text in another spelling to be read again.
//
// Internal to src/sheet: the public words are sheet_rules.h and sheet_v1.h.

#include "sheet_value.h"
#include "sheet_v1.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace cb::sheet
{

// A word of a line's code: "rgb(1, 0, 0)" and "(1, 2, 3)" are one, and so is "a quoted text" (with
// its quotes).
struct Word
{
	std::string text;
	size_t start = 0;
	size_t end = 0;
};
std::vector<Word> WordsOf( const std::string& code );
// The code from a word on ("" past the last).
std::string From( const std::string& code, const std::vector<Word>& w, size_t k );

// How far in a line starts: a tab is four columns.
int Column( const std::string& line );
// The line without its comment (outside quotes) and the spaces around it.
std::string CodeOf( const std::string& line );
// The lines of a text (without the newline that ends it).
std::vector<std::string> LinesOf( const std::string& text );

// A sheet as the lowering reads it (sheet_v2.h): its lines in the lowering's spelling, each with
// the number of the line it came from: this sheet's (from 1), kFromUsed + the sheet it extends', or
// kFromCommon + its mod's common file's.
struct Source
{
	std::vector<std::pair<std::string, int>> lines;
	std::string used; // the sheet it extends ("": none)
	int usesLine = 0;
	std::string common; // (version 2) its mod's common file ("": none)
	int commonLine = 0;
	// "line N: why" for one of its lines (another file's: "line KIND: in PATH line N: why").
	std::string Mistake( int line, const std::string& why ) const;
	// The line of this sheet a line is said at: its own, or its kind line (the other file's).
	int Own( int line ) const;
};

// The declarations among a source's lines (at a line's start; units checked and dropped).
std::vector<Declaration> DeclarationsOf( const Source& source, Strings& errors );

// A line of the sheet, as the lowering reads it.
struct Line
{
	int number = 0;	  // this sheet's line (from 1), or kFromUsed + the used sheet's
	int column = 0;	  // how far in it starts
	std::string code; // without its comment and the spaces around it; lets and units resolved
};

// A line and the lines under it.
// How many lines a block may have inside one another (an if in an if ...): what reads a block calls
// itself for each, so one deeper is a mistake, not read (the fuzzer's: a thousand nested ifs overflowed
// the stack).
inline constexpr size_t kMaxBlockNesting = 32;

struct Node
{
	Line line;
	std::vector<Node> under;
	// Its first word ("" for none).
	std::string Verb() const;
};

struct Tree
{
	Source source;
	std::vector<Node> blocks;				   // the lines at a line's start, each with what is under it
	std::map<std::string, std::string> params; // a param's name, and its number as text
	std::set<std::string> itemFields;		   // the names of the fields "on item"
	std::set<std::string> tags, statuses, motions; // (M296) what blocked by and cancels may name
	size_t read = 0; // how many of its mistakes the sheet's reader said (sheet_v2.h); the rest are the lowering's
	std::string Mistake( int line, const std::string& why ) const
	{
		return source.Mistake( line, why );
	}
};

// A sheet as a tree of the lowering's lines. Its mistakes (of reading it, declaring, units, indenting)
// as "line N: why".
Tree ReadTree( const std::string& text, Strings& errors );

// An expression in the engine's spelling (src/expr): `combat.dead of holder` is ^^:combat.dead,
// `known x` ?x, `active M` motion.M, `ready M` ready.M, `local` is_local, a param its number, and in
// a motion an item's own field item:FIELD. What is quoted stays as it is.
std::string EngineExpression( const Tree& tree, const std::string& text, bool inMotion );

// A path whose head is an anchor (holder, me, actor, target, local, world), in the engine's
// spelling: holder/Head is ^^/Head.
std::string EnginePath( const std::string& path );

// Short names for the sheet's project's files: a sound NAME is res://assets/sfx/NAME.wav, an effect
// NAME res://scenes/vfx/NAME.tscn; a full res:// path stays.
std::string SoundPath( const std::string& name );
std::string EffectPath( const std::string& name );

bool IsDeclaration( const std::string& verb );

} // namespace cb::sheet
