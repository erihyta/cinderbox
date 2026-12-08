#include "sheet_v2.h"

#include "sheet_names.h"
#include "sheet_text.h"
#include "sheet_v1.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <iterator>
#include <map>

namespace cb::sheet
{

namespace
{

std::string Number( int n )
{
	return std::to_string( n );
}

// --- Words ----------------------------------------------------------------------------------------

bool Letter( char c )
{
	return ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || c == '_';
}

bool Digit( char c )
{
	return c >= '0' && c <= '9';
}

bool NameChar( char c )
{
	return Letter( c ) || Digit( c );
}

// One name, no dots: rounds, Fire, tk.
bool IsName( const std::string& s )
{
	if ( s.empty() || Letter( s[0] ) == false )
	{
		return false;
	}
	return std::all_of( s.begin(), s.end(), NameChar );
}

// Names with dots between them: gun.rounds, brawl.uppercut.Rise.
bool IsDotted( const std::string& s )
{
	const Strings parts = Split( s, "." );
	return std::all_of( parts.begin(), parts.end(), IsName );
}

// A mod's name: lower case letters, digits and _ (tools/sdk.ps1: its folder, and the start of its names).
bool IsModName( const std::string& s )
{
	return IsName( s ) && std::none_of( s.begin(), s.end(), []( char c ) { return c >= 'A' && c <= 'Z'; } );
}

bool Capital( const std::string& s )
{
	return s.empty() == false && s[0] >= 'A' && s[0] <= 'Z';
}

// The words a name may not be: what starts a line, a section or a block, and the small words.
const std::set<std::string>& NameWords()
{
	static const std::set<std::string> words = {
		// files and sections
		"cbsheet", "item", "player", "common", "reactions", "hud", "extends", "from", "tuning", "assets", "state", "inputs", "events", "event", "tags",
		"statuses", "define", "routine", "ability", "replace", "control",
		// abilities
		"starts", "runs", "as", "blocked", "cancels", "cooldown", "group", "charges", "refill", "lasts", "ends", "do", "every", "tick", "start", "stop",
		"end", "wait", "until", "if", "else", "for", "each", "let", "emit", "push", "force", "steer", "movement", "launch", "throw", "break", "link",
		"give", "status", "remove", "release", "follow", "freeze", "unfreeze", "turn", "move", "captures", "mouse", "wheel", "weld", "rope",
		"spring", "hinge", "pivot", "nocollide", "unjoin", "despawn", "spawn", "press", "release", "motor", "seat",
		// reactions and huds
		"at", "beam", "after", "chance", "sound", "effect", "play", "set", "call", "shake", "flash", "predict", "seen", "server", "show", "text", "bind",
		// small words
		"on", "when", "while", "and", "or", "not", "is", "of", "to", "by", "in", "with", "none", "true", "false", "pressed", "held", "released", "key",
		// who
		"owner", "holder", "actor", "target", "local", "world",
		// built in: clamp(v, lo, hi)
		"clamp" };
	return words;
}

bool IsWord( const std::string& w )
{
	return NameWords().count( w ) != 0;
}

const std::set<std::string>& AllWords()
{
	static const std::set<std::string> words = [] {
		std::set<std::string> out = NameWords();
		// (and the words a line takes after its first: the options)
		for ( const char* one : {
				"along", "aim", "facing", "camera", "ground", "toward", "away", "up", "down", "ahead", "across", "between", "speed",
				"accel", "ramp", "lift", "lives", "sphere", "box", "capsule", "within", "first", "line", "holds", "level", "bodies",
				"body", "characters", "character", "players", "player", "entities", "entity", "max", "turned", "sight", "attached", "end_point", "point", "pitch",
				"jitter", "range", "bus", "volume", "blend", "momentum", "horizontal", "vertical", "alone", "reel", "length", "marking",
				"gone", "new", "carried", "empty", "full", "everyone", "shared", "private", "int", "float", "bool", "timer", "active", "ready",
				"cooldown", "only", "walk", "sprint", "jump", "air", "friction", "gravity", "per", "second", "fall", "rgba", "carrier",
				"item", "around", "static", "scale", "stiffness" } )
		{
			out.insert( one );
		}
		return out;
	}();
	return words;
}

bool IsRole( const std::string& w )
{
	return w == "owner" || w == "holder" || w == "actor" || w == "target" || w == "local" || w == "world" || w == "item";
}

// What the engine gives every expression (motions.md: what conditions read), never declared.
bool IsEngineValue( const std::string& w )
{
	static const std::set<std::string> words = { "grounded", "speed",	  "forward_speed", "vertical_speed", "airborne_time", "jumped",		 "aiming",
												 "backward", "state_time", "move_forward",	"move_right",	  "linked",		   "link_distance", "time",
												 "local",	 "first_person", "driven", "drive_forward", "drive_right", "wheel_ahead", "wheel_side" };
	return words.count( w ) != 0;
}

// The engine's own events (cue names a reaction hears without an import), and an item's own.
bool IsEngineEvent( const std::string& w )
{
	static const std::set<std::string> words = { "spawned", "destroying", "jumped", "landed", "footstep", "impact", "expired" };
	return words.count( w ) != 0;
}

bool IsEngineInput( const std::string& w )
{
	return w == "use" || w == "jump" || w == "sprint" || w == "crouch";
}

// The parts of a line between its commas (outside quotes and brackets), each without its spaces.
Strings CommaParts( const std::string& code )
{
	Strings out;
	std::string part;
	int depth = 0;
	bool quoted = false;
	for ( char c : code )
	{
		if ( c == '"' )
		{
			quoted = quoted == false;
		}
		else if ( quoted == false && c == '(' )
		{
			++depth;
		}
		else if ( quoted == false && c == ')' )
		{
			--depth;
		}
		if ( c == ',' && quoted == false && depth == 0 )
		{
			out.push_back( Strip( part ) );
			part.clear();
			continue;
		}
		part += c;
	}
	out.push_back( Strip( part ) );
	return out;
}

// A line's (or a part's) first word; none, for a part with nothing in it (a stray comma).
const std::string& First( const std::vector<Word>& w )
{
	static const std::string kNone;
	return w.empty() ? kNone : w[0].text;
}

// An expression's parts joined by "and" (outside brackets and quotes), each as written.
Strings Conjuncts( const std::string& text )
{
	const std::vector<Word> w = WordsOf( text );
	Strings out;
	size_t first = 0;
	for ( size_t k = 0; k <= w.size(); ++k )
	{
		if ( k == w.size() || w[k].text == "and" )
		{
			if ( k > first )
			{
				out.push_back( text.substr( w[first].start, w[k - 1].end - w[first].start ) );
			}
			first = k + 1;
		}
	}
	return out;
}

std::string JoinAnd( const Strings& parts )
{
	std::string out;
	for ( const std::string& p : parts )
	{
		out += ( out.empty() ? "" : " and " ) + p;
	}
	return out;
}

// Where 2 spaces or more first stand (outside quotes and brackets): an "on" or a "while" with its one
// line after them. npos with none.
size_t InlineAt( const std::string& code )
{
	int depth = 0;
	bool quoted = false;
	for ( size_t i = 0; i + 1 < code.size(); ++i )
	{
		const char c = code[i];
		if ( c == '"' )
		{
			quoted = quoted == false;
		}
		else if ( quoted == false && c == '(' )
		{
			++depth;
		}
		else if ( quoted == false && c == ')' )
		{
			--depth;
		}
		else if ( quoted == false && depth == 0 && ( c == ' ' || c == '\t' ) && ( code[i + 1] == ' ' || code[i + 1] == '\t' ) )
		{
			return i;
		}
	}
	return std::string::npos;
}

// --- Units ----------------------------------------------------------------------------------------

enum class Q
{
	None,
	Time,
	Distance,
	Speed,
	Accel,
	Angle,
	Turn,
	Mass,
	Momentum,
	Loudness,
	Damage,
	Torque,
};

struct UnitWord
{
	const char* text;
	Q q;
};

// Longest first: the first that matches is the unit.
const UnitWord kUnits[] = { { "N\xC2\xB7m", Q::Torque }, { "kg\xC2\xB7m/s", Q::Momentum }, { "m/s\xC2\xB2", Q::Accel }, { "\xC2\xB0/s", Q::Turn }, { "m/s", Q::Speed },
							{ "deg", Q::Angle },				{ "kg", Q::Mass },			  { "dB", Q::Loudness },	   { "hp", Q::Damage },
							{ "\xC2\xB0", Q::Angle },			{ "m", Q::Distance },		  { "s", Q::Time } };

bool UnitOf( const std::string& word, Q& q )
{
	for ( const UnitWord& u : kUnits )
	{
		if ( word == u.text )
		{
			q = u.q;
			return true;
		}
	}
	return false;
}

const char* QName( Q q )
{
	switch ( q )
	{
		case Q::Time:
			return "a time (s)";
		case Q::Distance:
			return "a distance (m)";
		case Q::Speed:
			return "a speed (m/s)";
		case Q::Accel:
			return "an acceleration (m/s\xC2\xB2)";
		case Q::Angle:
			return "an angle (\xC2\xB0)";
		case Q::Turn:
			return "a turning speed (\xC2\xB0/s)";
		case Q::Mass:
			return "a mass (kg)";
		case Q::Momentum:
			return "a momentum (kg\xC2\xB7m/s)";
		case Q::Loudness:
			return "a loudness (dB)";
		case Q::Damage:
			return "damage (hp)";
		case Q::Torque:
			return "a torque (N\xC2\xB7m)";
		case Q::None:
			break;
	}
	return "a count, a share or a multiplier (no unit)";
}

const char* QExample( Q q )
{
	switch ( q )
	{
		case Q::Time:
			return "s";
		case Q::Distance:
			return "m";
		case Q::Speed:
			return "m/s";
		case Q::Accel:
			return "m/s\xC2\xB2";
		case Q::Angle:
			return "\xC2\xB0";
		case Q::Turn:
			return "\xC2\xB0/s";
		case Q::Mass:
			return "kg";
		case Q::Momentum:
			return "kg\xC2\xB7m/s";
		case Q::Loudness:
			return "dB";
		case Q::Damage:
			return "hp";
		case Q::Torque:
			return "N\xC2\xB7m";
		case Q::None:
			break;
	}
	return "";
}

// The text without the units that follow its numbers ("6 kg * push" is "6 * push"); quoted text stays.
std::string DropUnits( const std::string& text )
{
	std::string out;
	const size_t n = text.size();
	size_t i = 0;
	while ( i < n )
	{
		const char c = text[i];
		if ( c == '"' )
		{
			size_t close = text.find( '"', i + 1 );
			close = close == std::string::npos ? n : close + 1;
			out += text.substr( i, close - i );
			i = close;
			continue;
		}
		if ( Letter( c ) )
		{
			size_t end = i;
			while ( end < n && ( NameChar( text[end] ) || text[end] == '.' ) )
			{
				++end;
			}
			out += text.substr( i, end - i );
			i = end;
			continue;
		}
		if ( Digit( c ) )
		{
			size_t end = i;
			while ( end < n && ( Digit( text[end] ) || text[end] == '.' ) )
			{
				++end;
			}
			out += text.substr( i, end - i );
			i = end;
			size_t k = end;
			while ( k < n && text[k] == ' ' )
			{
				++k;
			}
			for ( const UnitWord& u : kUnits )
			{
				const size_t len = std::strlen( u.text );
				if ( text.compare( k, len, u.text ) != 0 )
				{
					continue;
				}
				const size_t after = k + len;
				const bool ends = after >= n || ( NameChar( text[after] ) == false && text[after] != '.' && text[after] != '/' &&
												  static_cast<unsigned char>( text[after] ) < 0x80 );
				if ( ends )
				{
					i = after;
					break;
				}
			}
			continue;
		}
		out += c;
		++i;
	}
	return out;
}

// --- A file's lines as a tree ---------------------------------------------------------------------

// (`tooDeep`: the first line deeper than kMaxBlockNesting blocks, left out; 0: none.)
std::vector<Node> ForestOf( const std::vector<Line>& lines, int& tooDeep )
{
	std::vector<Node> out;
	std::vector<Node*> open;
	for ( const Line& line : lines )
	{
		while ( open.empty() == false && open.back()->line.column >= line.column )
		{
			open.pop_back();
		}
		if ( open.size() > kMaxBlockNesting )
		{
			tooDeep = tooDeep != 0 ? tooDeep : line.number;
			continue;
		}
		Node one;
		one.line = line;
		if ( open.empty() )
		{
			out.push_back( one );
			open.push_back( &out.back() );
		}
		else
		{
			open.back()->under.push_back( one );
			open.push_back( &open.back()->under.back() );
		}
	}
	return out;
}

struct File
{
	std::string path; // its res:// path ("" for the sheet read)
	int offset = 0;	  // its lines are offset + N
	std::string kind, name, extends;
	int kindLine = 0;
	std::vector<Node> top; // what comes after its kind line
};

// What a file's first two lines say: its kind, its name and what it extends. False when it is not a
// version 2 sheet that says them.
bool HeaderOf( const std::string& text, std::string& kind, std::string& name, std::string& extends )
{
	int seen = 0;
	for ( const std::string& line : LinesOf( text ) )
	{
		const std::string code = CodeOf( line );
		if ( code.empty() )
		{
			continue;
		}
		const std::vector<Word> w = WordsOf( code );
		if ( seen == 0 )
		{
			if ( w.size() != 2 || w[0].text != "cbsheet" || w[1].text != "2" )
			{
				return false;
			}
			seen = 1;
			continue;
		}
		if ( w.size() < 2 )
		{
			return false;
		}
		kind = w[0].text;
		name = w[1].text;
		extends = w.size() == 4 && w[2].text == "extends" ? w[3].text : std::string();
		return true;
	}
	return false;
}

// --- The sheet: its files' sections, merged -------------------------------------------------------

struct Tuned
{
	std::string name, whole, number;
	Q q = Q::None;
	bool unit = false;
	int line = 0;
};

struct Asset
{
	std::string name, text;
	int line = 0;
};

struct FieldDecl
{
	std::string name, whole, type, where, start;
	bool shared = false, privately = false;
	int line = 0;
	// An entity (character?, player?, body?, entity?: one, or none), or a set of them (characters, players, bodies, entities,
	// max N: its fields WHOLE.1 to WHOLE.N), each a whole number holding a NetId.
	std::string holds; // player, body, entity; "": a value
	int count = 0;	   // a set's most; 0: one, or none
};

struct Input
{
	std::string name, key, alias;
	int line = 0;
};

struct EventDecl
{
	std::string name, whole;
	std::vector<std::pair<std::string, std::string>> fields; // its fields' names and kinds
	bool everyone = false;
	int line = 0;
};

struct Define
{
	std::string name;
	Strings params;
	std::string body;
	int line = 0;
};

struct AbilityRef
{
	std::string name;
	const Node* node = nullptr;
	bool replaces = false;
};

// Where an expression stands, for what its names mean.
struct Ctx
{
	enum class In
	{
		Ability,
		Find,
		Reaction,
		Predict,
		Hud,
		Cast, // under a let's if (or while): what its line holds is `loop`
	};
	In in = In::Ability;
	std::string loop;		// in a for each: its name
	std::string subject;	// in a reaction: whom it is about (holder, actor, target, local, me)
	bool onEvent = false;	// a reaction on an event: its places are read by name
	bool whileAbility = false;
	bool onStart = false; // a runs while ability's on start: its lines happen once
};

class Reader
{
public:
	explicit Reader( Strings& errors )
		: m_errors( errors )
	{
	}

	Source Read( const std::string& text );

private:
	Strings& m_errors;
	Source m_out;
	std::deque<File> m_files;

	// The sheet, merged from its mod's common file, what it extends and itself.
	std::string m_kind, m_name, m_mod;
	int m_kindLine = 0;
	bool m_extends = false;		  // it extends a file (read): its tuning replaces that file's
	std::set<std::string> m_mods; // its own mod's, and those a from line names
	std::map<std::string, std::string> m_imports;
	std::vector<Tuned> m_tuning;
	std::vector<Asset> m_assets;
	std::vector<FieldDecl> m_fields;
	std::vector<Input> m_inputs;
	std::vector<EventDecl> m_events;
	std::vector<std::pair<std::string, int>> m_tags, m_statuses;
	std::map<std::string, Define> m_defines;
	std::map<std::string, const Node*> m_routines;
	std::vector<AbilityRef> m_abilities;
	std::vector<const Node*> m_reactions, m_controls;
	std::map<std::string, std::string> m_own; // a declared name as written -> whole

	void Fail( int line, const std::string& why )
	{
		m_errors.push_back( m_out.Mistake( line, why ) );
	}

	void Emit( int depth, const std::string& text, int line )
	{
		m_out.lines.push_back( { std::string( size_t( depth ), '\t' ) + text, line } );
	}

	bool ReadFile( const std::string& text, File& file );
	bool Find( const std::string& kind, const std::string& name, std::string& path, std::string& text );
	void Sections( const File& file );
	void Section( const File& file, const Node& node );
	void Ability( const AbilityRef& a );
	void Steps( const std::vector<Node>& nodes, int depth, const Ctx& ctx );
	void ForEach( const Node& node, int depth, const Ctx& ctx );
	bool QueryFind( std::string query, int at, std::string& find );
	void Let( const std::vector<Node>& nodes, size_t& k, int depth, const Ctx& ctx );
	const FieldDecl* SetOf( const std::string& name ) const;
	const FieldDecl* EntityFieldOf( const std::string& name ) const;
	std::string EntitiesLine() const;
	int PartOf( const Node& node ) const;
	int m_part = 0; // in a runs while ability's every tick: 1 its lasting lines, 2 its once lines; 0 all
	// The fields a line of this step has changed so far (their lines): an if decided when the step
	// starts does not see it.
	std::map<std::string, int> m_changed;
	void Act( const Node& node, int depth, const Ctx& ctx );
	void Reaction( const Node& node );
	void Predict( const Node& node, const std::string& head, const Strings& parts );
	void Body( const std::vector<Node>& nodes, int depth, const std::string& subject );
	void BodyLine( const std::string& code, int line, const std::vector<Node>& under, int depth, const std::string& subject );
	bool ActionLine( const std::string& code, int line, int depth );
	void AssetLines( const std::string& name, int line, int depth );
	void Control( const Node& node );

	// Names.
	std::string DeclaredWhole( const std::string& name ) const;
	std::string Whole( const std::string& name, int line, bool check );
	std::string FieldWhole( const std::string& name, int line );
	bool IsItemField( const std::string& whole ) const;
	const Input* InputOf( const std::string& name ) const;
	bool IsAbility( const std::string& name ) const;
	bool IsStatus( const std::string& name ) const;
	bool IsTag( const std::string& name ) const;
	const Tuned* TunedOf( const std::string& name ) const;
	const Define* DefineOf( const std::string& name ) const;
	const Asset* AssetOf( const std::string& name ) const;
	const EventDecl* EventOf( const std::string& whole ) const;

	// Expressions, amounts and places.
	std::string Defines( const std::string& text, int line, int depth = 0 );
	std::string Conditionals( const std::string& text, int line, int depth = 0 );
	std::string Expr( const std::string& text, const Ctx& ctx, int line );
	std::string NameIn( const std::string& id, const Ctx& ctx, int line );
	bool Amount( const std::string& text, Q want, const Ctx& ctx, int line, std::string& out );
	bool Seconds( const std::string& text, int line, std::string& out )
	{
		return Amount( text, Q::Time, Ctx(), line, out );
	}
	bool Direction( const std::vector<Word>& w, size_t from, size_t to, const std::string& code, const Ctx& ctx, int line, std::string& out );
	bool Toward( const std::string& place, const Ctx& ctx, int line, std::string& out );
	bool Who( const std::string& who, const Ctx& ctx, int line, std::string& out );
	bool PlaceAt( const std::string& place, int line, std::string& out );
	std::string ReactionPlace( const std::string& place, int line );
};

// --- Reading a file -------------------------------------------------------------------------------

bool Reader::ReadFile( const std::string& text, File& file )
{
	std::vector<Line> lines;
	const std::vector<std::string> raw = LinesOf( text );
	for ( size_t k = 0; k < raw.size(); ++k )
	{
		const std::string code = CodeOf( raw[k] );
		if ( code.empty() == false )
		{
			lines.push_back( Line{ file.offset + int( k + 1 ), Column( raw[k] ), code } );
		}
	}
	int tooDeep = 0;
	std::vector<Node> forest = ForestOf( lines, tooDeep );
	if ( tooDeep != 0 )
	{
		Fail( tooDeep, "nested too deeply (more than " + std::to_string( kMaxBlockNesting ) + " blocks inside one another)" );
		return false;
	}
	if ( forest.empty() )
	{
		return false;
	}
	const Node& version = forest[0];
	if ( version.line.code != "cbsheet 2" )
	{
		Fail( version.line.number, "a version 2 sheet's first line is cbsheet 2" );
		return false;
	}
	if ( forest.size() < 2 )
	{
		Fail( version.line.number, "after cbsheet 2: what the file is (item MOD.NAME, player MOD.NAME, entity MOD.NAME, common MOD, reactions MOD.NAME, hud MOD.NAME)" );
		return false;
	}
	const Node& head = forest[1];
	const std::vector<Word> w = WordsOf( head.line.code );
	file.kindLine = head.line.number;
	file.kind = First( w );
	const bool known = file.kind == "item" || file.kind == "player" || file.kind == "entity" || file.kind == "common" || file.kind == "reactions" ||
					   file.kind == "hud";
	if ( known == false || ( w.size() != 2 && ( w.size() != 4 || w[2].text != "extends" ) ) )
	{
		Fail( head.line.number, "what the file is: item MOD.NAME [extends NAME], player MOD.NAME, entity MOD.NAME, common MOD, reactions MOD.NAME or "
								"hud MOD.NAME" );
		return false;
	}
	file.name = w[1].text;
	file.extends = w.size() == 4 ? w[3].text : std::string();
	const Strings parts = Split( file.name, "." );
	if ( IsDotted( file.name ) == false || IsModName( parts[0] ) == false || ( file.kind == "common" && parts.size() != 1 ) )
	{
		Fail( head.line.number, file.kind == "common" ? std::string( "common MOD: the mod's name (lower case letters, digits and _)" )
													  : "\"" + file.name + "\": its name's first part is its mod (gun.pistol, brawl.fist, flight.moves)" );
		return false;
	}
	if ( file.extends.empty() == false && ( file.kind == "common" || file.kind == "reactions" || IsDotted( file.extends ) == false ) )
	{
		Fail( head.line.number, file.kind == "common" || file.kind == "reactions" ? file.kind + " files extend nothing" : "extends NAME: another file's name" );
		return false;
	}
	if ( head.under.empty() == false )
	{
		Fail( head.under[0].line.number, "nothing goes under the line that says what the file is: its sections start at the line's start" );
	}
	for ( size_t k = 2; k < forest.size(); ++k )
	{
		file.top.push_back( forest[k] );
	}
	return true;
}

// Another file of the project by its kind line ("item gun", "common brawl"): its path and text.
bool Reader::Find( const std::string& kind, const std::string& name, std::string& path, std::string& text )
{
	if ( TheSheetLister() == nullptr || TheSheetLoader() == nullptr )
	{
		return false;
	}
	for ( const std::string& one : TheSheetLister()() )
	{
		std::string its, k, n, e;
		if ( TheSheetLoader()( one, its ) && HeaderOf( its, k, n, e ) && k == kind && n == name )
		{
			path = one;
			text = its;
			return true;
		}
	}
	return false;
}

// --- Sections -------------------------------------------------------------------------------------

int RankOf( const std::string& verb )
{
	static const char* const order[] = { "from",   "tuning", "assets", "state",	  "inputs",	   "events",
										 "tags",   "statuses", "define", "routine", "ability", "reactions" };
	for ( int i = 0; i < int( std::size( order ) ); ++i )
	{
		if ( verb == order[i] )
		{
			return verb == "routine" ? 8 : verb == "ability" ? 9 : verb == "reactions" ? 10 : i;
		}
	}
	if ( verb == "replace" )
	{
		return 9;
	}
	if ( verb == "on" || verb == "while" || verb == "predict" || verb == "control" )
	{
		return 10;
	}
	return -1;
}

void Reader::Sections( const File& file )
{
	int rank = 0;
	std::string last = "the kind line";
	for ( const Node& node : file.top )
	{
		const std::string verb = node.Verb();
		const int r = RankOf( verb );
		if ( r < 0 )
		{
			Fail( node.line.number, "\"" + verb + "\" starts no section: a file has from, tuning, assets, state, inputs, events, tags, statuses, define, routine, "
															 "ability, reactions (in this order)" );
			continue;
		}
		if ( r < rank )
		{
			Fail( node.line.number, verb + " comes before " + last + ": a file's sections are in this order: from, tuning, assets, state, inputs, events, tags, "
																	 "statuses, defines and routines, abilities, reactions" );
		}
		rank = std::max( rank, r );
		last = verb;
		Section( file, node );
	}
}

void Reader::Section( const File& file, const Node& node )
{
	const int number = node.line.number;
	const std::string& code = node.line.code;
	const std::vector<Word> w = WordsOf( code );
	const std::string verb = First( w );
	const std::string& kind = file.kind;
	auto refuse = [&]( const std::string& why ) { Fail( number, why ); };
	auto oneLine = [&]() {
		if ( node.under.empty() == false )
		{
			Fail( node.under[0].line.number, "nothing goes under " + verb + ": it is one line" );
		}
	};
	if ( ( kind == "reactions" || kind == "hud" ) && verb != "from" && verb != "define" && RankOf( verb ) != 10 )
	{
		refuse( "a " + kind + " file has its " + ( kind == "hud" ? std::string( "controls" ) : std::string( "reactions" ) ) + " alone (and from lines, defines)" );
		return;
	}
	if ( kind == "common" && ( verb == "tuning" || verb == "ability" || verb == "replace" || RankOf( verb ) == 10 ) )
	{
		refuse( "a common file holds what several files of its mod share: never an ability, tuning or reactions" );
		return;
	}
	if ( kind == "hud" && verb != "control" && verb != "from" && verb != "define" )
	{
		refuse( "a hud file's lines are control PATH, each with its lines under it" );
		return;
	}
	if ( kind != "hud" && verb == "control" )
	{
		refuse( "control is a hud file's" );
		return;
	}
	if ( kind != "reactions" && ( verb == "on" || verb == "while" || verb == "predict" ) )
	{
		refuse( "a reaction goes under reactions (a reactions file has them at the line's start)" );
		return;
	}
	if ( verb == "from" )
	{
		oneLine();
		const size_t colon = code.find( ':' );
		const std::string mod = colon == std::string::npos ? std::string() : Strip( code.substr( 4, colon - 4 ) );
		if ( colon == std::string::npos || IsModName( mod ) == false )
		{
			refuse( "from MOD: NAME, NAME ...: what this file reads of another mod" );
			return;
		}
		m_mods.insert( mod );
		for ( const std::string& one : CommaParts( code.substr( colon + 1 ) ) )
		{
			if ( IsDotted( one ) == false )
			{
				refuse( "from " + mod + ": \"" + one + "\" is no name" );
				continue;
			}
			if ( IsWord( one ) )
			{
				refuse( "\"" + one + "\" is a word of the language: write it whole where it is read (" + mod + "." + one + ")" );
				continue;
			}
			auto it = m_imports.find( one );
			if ( it != m_imports.end() && it->second != mod + "." + one )
			{
				refuse( "\"" + one + "\" is " + it->second + " already: write one of them whole" );
				continue;
			}
			m_imports[one] = mod + "." + one;
		}
		return;
	}
	if ( verb == "tags" || verb == "statuses" )
	{
		oneLine();
		auto& into = verb == "tags" ? m_tags : m_statuses;
		const Strings names = CommaParts( From( code, w, 1 ) );
		for ( const std::string& one : names )
		{
			if ( IsName( one ) == false || IsWord( one ) )
			{
				refuse( verb + " NAME, NAME ...: \"" + one + "\" is not a name of its own" );
				continue;
			}
			if ( std::none_of( into.begin(), into.end(), [&]( const auto& t ) { return t.first == one; } ) )
			{
				into.push_back( { one, number } );
			}
		}
		return;
	}
	if ( verb == "define" )
	{
		oneLine();
		// define NAME = BODY, define NAME(A, B) = BODY
		const size_t equals = code.find( '=' );
		std::string head = equals == std::string::npos ? std::string() : Strip( code.substr( 6, equals - 6 ) );
		Define d;
		d.line = number;
		d.body = equals == std::string::npos ? std::string() : Strip( code.substr( equals + 1 ) );
		const size_t open = head.find( '(' );
		if ( open != std::string::npos && EndsWith( head, ")" ) )
		{
			for ( const std::string& p : CommaParts( head.substr( open + 1, head.size() - open - 2 ) ) )
			{
				d.params.push_back( p );
			}
			head = Strip( head.substr( 0, open ) );
		}
		d.name = head;
		const bool params = std::all_of( d.params.begin(), d.params.end(), []( const std::string& p ) { return IsName( p ) && IsWord( p ) == false; } );
		if ( IsName( d.name ) == false || d.body.empty() || params == false )
		{
			refuse( "define NAME = WORDS, or define NAME(A, B) = WORDS" );
			return;
		}
		if ( IsWord( d.name ) || IsEngineValue( d.name ) )
		{
			refuse( "\"" + d.name + "\" is a word of the language: a define needs a name of its own" );
			return;
		}
		m_defines[d.name] = d;
		return;
	}
	if ( node.under.empty() && verb != "ability" && verb != "replace" && verb != "routine" && verb != "control" && verb != "on" && verb != "while" &&
		 verb != "predict" )
	{
		refuse( verb + ": nothing is under it (its lines go further in)" );
		return;
	}
	if ( verb == "tuning" )
	{
		if ( w.size() != 1 )
		{
			refuse( "tuning (its numbers on the lines under it)" );
		}
		for ( const Node& line : node.under )
		{
			const std::vector<Word> t = WordsOf( line.line.code );
			for ( size_t k = 0; k < t.size(); )
			{
				Tuned one;
				one.line = line.line.number;
				one.name = t[k].text;
				if ( IsDotted( one.name ) == false || k + 1 >= t.size() || IsValidFloat( t[k + 1].text ) == false )
				{
					Fail( one.line, "tuning: NAME NUMBER [UNIT], as many on a line as you like (capacity 10   fire_interval 0.2 s)" );
					break;
				}
				if ( IsWord( one.name ) )
				{
					Fail( one.line, "\"" + one.name + "\" is a word of the language: write it whole (" + m_mod + "." + one.name + ")" );
				}
				one.number = t[k + 1].text;
				k += 2;
				if ( k < t.size() && UnitOf( t[k].text, one.q ) )
				{
					one.unit = true;
					k += 1;
				}
				one.whole = DeclaredWhole( one.name );
				auto it = std::find_if( m_tuning.begin(), m_tuning.end(), [&]( const Tuned& x ) { return x.whole == one.whole; } );
				if ( it != m_tuning.end() && it->line / kFromUsed == one.line / kFromUsed )
				{
					Fail( one.line, one.name + " is tuned at line " + Number( it->line % kFromUsed ) + " already" );
				}
				else if ( it != m_tuning.end() )
				{
					*it = one;
				}
				else if ( m_extends && one.line < kFromUsed && BeginsWith( one.whole, m_mod + "." ) )
				{
					// A variant's number replaces its base's: one its base lacks is a misspelling (capacty 30
					// would tune nothing). Another mod's (pickup.hold_seconds, imported) is that mod's.
					std::set<std::string> base;
					for ( const Tuned& t : m_tuning )
					{
						base.insert( t.name );
					}
					Fail( one.line, one.name + ": what this file extends has no " + one.name + " to tune" + DidYouMean( one.name, base ) );
				}
				else
				{
					m_tuning.push_back( one );
				}
			}
			if ( line.under.empty() == false )
			{
				Fail( line.under[0].line.number, "nothing goes under a tuning line" );
			}
		}
		return;
	}
	if ( verb == "assets" )
	{
		for ( const Node& line : node.under )
		{
			const std::vector<Word> a = WordsOf( line.line.code );
			Asset one;
			one.line = line.line.number;
			one.name = First( a );
			one.text = From( line.line.code, a, 1 );
			if ( IsName( one.name ) == false || IsWord( one.name ) || a.size() < 3 || ( a[1].text != "sound" && a[1].text != "effect" ) )
			{
				Fail( one.line, IsWord( one.name ) ? "\"" + one.name + "\" is a word of the language: an asset needs a name of its own"
												   : "assets: NAME sound FILE [-5 dB, pitch P, jitter J, range R m, bus BUS], NAME effect FILE [for T], "
													 "or both with and between" );
				continue;
			}
			auto it = std::find_if( m_assets.begin(), m_assets.end(), [&]( const Asset& x ) { return x.name == one.name; } );
			if ( it != m_assets.end() )
			{
				*it = one;
			}
			else
			{
				m_assets.push_back( one );
			}
		}
		return;
	}
	if ( verb == "state" )
	{
		std::string where = "item";
		if ( w.size() == 3 && w[1].text == "of" && ( w[2].text == "owner" || w[2].text == "world" ) )
		{
			where = w[2].text == "owner" ? "player" : "world";
		}
		else if ( w.size() != 1 )
		{
			refuse( "state (the item's), state of owner (its player's) or state of world (the game's)" );
			return;
		}
		if ( kind == "entity" )
		{
			// An entity's sheet runs on the entity: its own fields, on its own board (as a player's
			// on the player's). Its owner's and the game's are not the physics world's to read.
			if ( where != "item" )
			{
				refuse( "an entity's sheet has its own state only (state): its owner's and the game's are not read where it runs" );
				return;
			}
			where = "player";
		}
		if ( where == "item" && kind != "item" )
		{
			refuse( "state alone is an item's own: here state of owner or state of world" );
			return;
		}
		for ( const Node& line : node.under )
		{
			const std::vector<Word> f = WordsOf( DropUnits( line.line.code ) );
			FieldDecl one;
			one.line = line.line.number;
			one.where = where;
			one.name = First( f );
			bool ok = f.size() >= 2 && IsDotted( one.name );
			const std::string type = f.size() >= 2 ? f[1].text : std::string();
			if ( ok && ( type == "character" || type == "player" || type == "body" || type == "entity" ) )
			{
				Fail( one.line, "one entity, or none, is " + type + "? (it starts none: nothing can be in it then)" );
				continue;
			}
			if ( ok && ( EndsWith( type, "?" ) || type == "characters" || type == "players" || type == "bodies" || type == "entities" || type == "characters," ||
						 type == "players," || type == "bodies," || type == "entities," ) )
			{
				// NAME character?|player?|body?|entity?, or NAME characters|players|bodies|entities, max N
				const std::string what = EndsWith( type, "," ) ? type.substr( 0, type.size() - 1 ) : type;
				one.holds = EndsWith( what, "?" )		 ? what.substr( 0, what.size() - 1 )
							: what == "characters" ? "character"
							: what == "players"	   ? "player"
							: what == "bodies"	   ? "body"
												   : "entity";
				one.type = "int";
				const Strings parts = CommaParts( From( line.line.code, WordsOf( line.line.code ), 1 ) );
				const bool set = EndsWith( what, "?" ) == false;
				const bool holdsOk = one.holds == "character" || one.holds == "player" || one.holds == "body" || one.holds == "entity";
				if ( set && parts.size() == 2 && BeginsWith( parts[1], "max " ) )
				{
					const std::string most = Strip( parts[1].substr( 4 ) );
					const Tuned* t = TunedOf( most );
					const std::string number = t != nullptr ? t->number : most;
					one.count = IsValidInt( number ) ? int( ToInt( number ) ) : 0;
				}
				if ( holdsOk == false || ( set && ( one.count < 1 || one.count > 16 ) ) || ( set == false && parts.size() != 1 ) )
				{
					Fail( one.line, set ? "NAME characters|players|bodies|entities, max N: a set, at most N (1 to 16; a number, or a tuning name)"
										: "NAME character?|player?|body?|entity?: one, or none" );
					continue;
				}
				if ( where != "player" )
				{
					Fail( one.line, "an entity, or a set of them, is its owner's for now (state of owner)" );
					continue;
				}
				if ( IsWord( one.name ) )
				{
					Fail( one.line, "\"" + one.name + "\" is a word of the language: write it whole (" + m_mod + "." + one.name + ")" );
					continue;
				}
				one.whole = DeclaredWhole( one.name );
				auto it = std::find_if( m_fields.begin(), m_fields.end(), [&]( const FieldDecl& x ) { return x.whole == one.whole; } );
				if ( it != m_fields.end() && it->line / kFromUsed == one.line / kFromUsed )
				{
					Fail( one.line, one.name + " is declared at line " + Number( it->line % kFromUsed ) + " already" );
				}
				else if ( it != m_fields.end() )
				{
					*it = one;
				}
				else
				{
					m_fields.push_back( one );
				}
				continue;
			}
			ok = ok && ( f[1].text == "int" || f[1].text == "float" || f[1].text == "bool" || f[1].text == "timer" );
			one.type = ok ? f[1].text : std::string();
			for ( size_t k = 2; ok && k < f.size(); )
			{
				if ( f[k].text == "shared" || f[k].text == "private" )
				{
					( f[k].text == "shared" ? one.shared : one.privately ) = true;
					k += 1;
				}
				else if ( f[k].text == "=" && k + 2 == f.size() )
				{
					const std::string& v = f[k + 1].text;
					const Tuned* t = TunedOf( v );
					ok = v == "true" || v == "false" || IsValidFloat( v ) || t != nullptr;
					one.start = v == "true" ? "true" : v == "false" ? "false" : t != nullptr ? t->whole : v;
					k += 2;
				}
				else
				{
					ok = false;
				}
			}
			if ( ok == false )
			{
				Fail( one.line, "state: NAME int|float|bool|timer [shared|private] [= VALUE] (a number, true, false, or a tuning name)" );
				continue;
			}
			if ( IsWord( one.name ) || IsEngineValue( one.name ) )
			{
				Fail( one.line, "\"" + one.name + "\" is " + ( IsWord( one.name ) ? "a word of the language" : "a value the engine says" ) +
									": write it whole (" + m_mod + "." + one.name + ")" );
				continue;
			}
			one.whole = DeclaredWhole( one.name );
			auto it = std::find_if( m_fields.begin(), m_fields.end(), [&]( const FieldDecl& x ) { return x.whole == one.whole; } );
			if ( it != m_fields.end() && it->line / kFromUsed == one.line / kFromUsed )
			{
				Fail( one.line, one.name + " is declared at line " + Number( it->line % kFromUsed ) + " already" );
			}
			else if ( it != m_fields.end() )
			{
				*it = one;
			}
			else
			{
				m_fields.push_back( one );
			}
		}
		return;
	}
	if ( verb == "inputs" )
	{
		for ( const Node& line : node.under )
		{
			const std::vector<Word> i = WordsOf( line.line.code );
			Input one;
			one.line = line.line.number;
			one.name = i.empty() ? std::string() : i[0].text;
			const bool key = i.size() == 4 && i[1].text == "=" && i[2].text == "key";
			const bool alias = i.size() == 3 && i[1].text == "=" && IsName( i[2].text );
			if ( IsName( one.name ) == false || ( key == false && alias == false ) )
			{
				Fail( one.line, "inputs: NAME = key KEY (as Godot names keys: R, F, 1, MouseRight), or NAME = use (another input's name)" );
				continue;
			}
			if ( IsWord( one.name ) && one.name != "use" )
			{
				Fail( one.line, "\"" + one.name + "\" is a word of the language: an input needs a name of its own" );
				continue;
			}
			( key ? one.key : one.alias ) = key ? i[3].text : i[2].text;
			auto it = std::find_if( m_inputs.begin(), m_inputs.end(), [&]( const Input& x ) { return x.name == one.name; } );
			if ( it != m_inputs.end() )
			{
				*it = one;
			}
			else
			{
				m_inputs.push_back( one );
			}
		}
		return;
	}
	if ( verb == "events" )
	{
		for ( const Node& line : node.under )
		{
			const std::vector<Word> e = WordsOf( line.line.code );
			EventDecl one;
			one.line = line.line.number;
			if ( e.size() >= 2 && e[0].text == "event" )
			{
				Fail( one.line, "events: " + e[1].text + ", without event (no section repeats its word)" );
				continue;
			}
			const bool everyone = e.size() == 2 && e[1].text == "everyone";
			if ( e.empty() || ( e.size() != 1 && everyone == false ) )
			{
				Fail( one.line, "events: NAME, or NAME(FIELD: KIND, ...), then everyone if every player hears it" );
				continue;
			}
			one.everyone = everyone;
			std::string name = e[0].text;
			const size_t open = name.find( '(' );
			bool ok = true;
			if ( open != std::string::npos )
			{
				ok = EndsWith( name, ")" );
				for ( const std::string& field : ok ? CommaParts( name.substr( open + 1, name.size() - open - 2 ) ) : Strings() )
				{
					const size_t colon = field.find( ':' );
					const std::string fname = colon == std::string::npos ? std::string() : Strip( field.substr( 0, colon ) );
					std::string fkind = colon == std::string::npos ? std::string() : Strip( field.substr( colon + 1 ) );
					const std::string bare = EndsWith( fkind, "?" ) ? fkind.substr( 0, fkind.size() - 1 ) : fkind;
					Q q = Q::None;
					const bool kindOk = bare == "character" || bare == "player" || bare == "body" || bare == "entity" || bare == "point" || bare == "number" ||
										UnitOf( bare, q );
					if ( IsName( fname ) == false || ( IsWord( fname ) && IsRole( fname ) == false ) || kindOk == false )
					{
						Fail( one.line, "an event's field: NAME: KIND (character, player, body, entity, point, or a number's unit: hp), ? when it may be none; never a word of "
										"the language" );
						ok = false;
						break;
					}
					one.fields.push_back( { fname, fkind } );
				}
				name = name.substr( 0, open );
			}
			one.name = name;
			if ( ok == false || IsDotted( name ) == false )
			{
				if ( ok )
				{
					Fail( one.line, "an event: a name (jab.hit)" );
				}
				continue;
			}
			if ( IsWord( name ) )
			{
				Fail( one.line, "\"" + name + "\" is a word of the language: write it whole (" + m_mod + "." + name + ")" );
				continue;
			}
			one.whole = DeclaredWhole( name );
			auto it = std::find_if( m_events.begin(), m_events.end(), [&]( const EventDecl& x ) { return x.whole == one.whole; } );
			if ( it != m_events.end() )
			{
				*it = one;
			}
			else
			{
				m_events.push_back( one );
			}
		}
		return;
	}
	if ( verb == "routine" )
	{
		if ( w.size() != 2 || IsName( w[1].text ) == false || IsWord( w[1].text ) )
		{
			refuse( "routine NAME, its lines under it" );
			return;
		}
		if ( node.under.empty() )
		{
			refuse( "routine " + w[1].text + ": nothing is under it" );
			return;
		}
		m_routines[w[1].text] = &node;
		return;
	}
	if ( verb == "ability" || verb == "replace" )
	{
		const bool replaces = verb == "replace";
		if ( ( replaces && ( w.size() != 3 || w[1].text != "ability" ) ) || ( replaces == false && w.size() != 2 ) )
		{
			refuse( "ability NAME, or replace ability NAME" );
			return;
		}
		const std::string name = w.back().text;
		if ( IsName( name ) == false || Capital( name ) == false )
		{
			refuse( "an ability's name is one word that starts with a capital (Fire, DoubleJump)" );
			return;
		}
		auto it = std::find_if( m_abilities.begin(), m_abilities.end(), [&]( const AbilityRef& a ) { return a.name == name; } );
		const bool mine = it != m_abilities.end() && it->node->line.number / kFromUsed == number / kFromUsed;
		if ( mine )
		{
			refuse( "there is an ability " + name + " already (line " + Number( it->node->line.number % kFromUsed ) + ")" );
			return;
		}
		if ( it != m_abilities.end() && replaces == false )
		{
			refuse( m_files.size() > 1 ? "the file it extends has an ability " + name + ": write replace ability " + name : std::string( "two abilities " ) + name );
			return;
		}
		if ( it == m_abilities.end() && replaces )
		{
			refuse( "replace ability " + name + ": " + ( file.extends.empty() ? std::string( "this file extends none" ) : "what it extends has no ability " + name ) );
			return;
		}
		if ( it != m_abilities.end() )
		{
			*it = AbilityRef{ name, &node, true };
		}
		else
		{
			m_abilities.push_back( AbilityRef{ name, &node, false } );
		}
		return;
	}
	if ( verb == "reactions" )
	{
		if ( w.size() != 1 )
		{
			refuse( "reactions (its reactions on the lines under it)" );
			return;
		}
		if ( kind == "player" )
		{
			refuse( "a player file has no reactions: they go in the mod's reactions file" );
			return;
		}
		for ( const Node& one : node.under )
		{
			m_reactions.push_back( &one );
		}
		return;
	}
	if ( verb == "on" || verb == "while" || verb == "predict" )
	{
		m_reactions.push_back( &node );
		return;
	}
	if ( verb == "control" )
	{
		m_controls.push_back( &node );
		return;
	}
}

// --- Names ----------------------------------------------------------------------------------------

// What a name the sheet declares is whole: its mod's, unless it is one it imports, or its first part is
// a mod it names (another mod's property the item sets: pickup.hold_seconds).
std::string Reader::DeclaredWhole( const std::string& name ) const
{
	auto imported = m_imports.find( name );
	if ( imported != m_imports.end() )
	{
		return imported->second;
	}
	const std::string first = Split( name, "." )[0];
	if ( m_mod.empty() || ( Contains( name, "." ) && m_mods.count( first ) != 0 ) )
	{
		return name;
	}
	return m_mod + "." + name;
}

const Tuned* Reader::TunedOf( const std::string& name ) const
{
	for ( const Tuned& t : m_tuning )
	{
		if ( t.name == name || t.whole == name )
		{
			return &t;
		}
	}
	return nullptr;
}

const Define* Reader::DefineOf( const std::string& name ) const
{
	auto it = m_defines.find( name );
	return it == m_defines.end() ? nullptr : &it->second;
}

const Asset* Reader::AssetOf( const std::string& name ) const
{
	for ( const Asset& a : m_assets )
	{
		if ( a.name == name )
		{
			return &a;
		}
	}
	return nullptr;
}

const EventDecl* Reader::EventOf( const std::string& whole ) const
{
	for ( const EventDecl& e : m_events )
	{
		if ( e.whole == whole )
		{
			return &e;
		}
	}
	return nullptr;
}

const Input* Reader::InputOf( const std::string& name ) const
{
	for ( const Input& i : m_inputs )
	{
		if ( i.name == name )
		{
			return &i;
		}
	}
	return nullptr;
}

const FieldDecl* Reader::SetOf( const std::string& name ) const
{
	for ( const FieldDecl& f : m_fields )
	{
		if ( f.count > 0 && ( f.name == name || f.whole == name ) )
		{
			return &f;
		}
	}
	return nullptr;
}

const FieldDecl* Reader::EntityFieldOf( const std::string& name ) const
{
	for ( const FieldDecl& f : m_fields )
	{
		if ( f.holds.empty() == false && f.count == 0 && ( f.name == name || f.whole == name ) )
		{
			return &f;
		}
	}
	return nullptr;
}

// The fields of the sheet that keep entities: emptied when theirs is gone (each ability says them).
std::string Reader::EntitiesLine() const
{
	std::string out;
	for ( const FieldDecl& f : m_fields )
	{
		for ( int k = 1; k <= f.count; ++k )
		{
			out += ( out.empty() ? "" : ", " ) + f.whole + "." + std::to_string( k );
		}
		if ( f.holds.empty() == false && f.count == 0 )
		{
			out += ( out.empty() ? "" : ", " ) + f.whole;
		}
	}
	return out.empty() ? out : "entities " + out;
}

// Whether a line of a runs while ability lasts (1: it acts every tick at the motion's level: a steer, a
// force, a movement, a link, a change per second) or happens once (2: every tick, after every tick);
// an if or an else, what its lines are (both: 3).
int Reader::PartOf( const Node& node ) const
{
	const std::string verb = node.Verb();
	if ( verb == "if" || verb == "else" )
	{
		int out = 0;
		for ( const Node& one : node.under )
		{
			out |= PartOf( one );
		}
		return out;
	}
	if ( verb == "steer" || verb == "force" || verb == "movement" || verb == "link" || verb == "motor" ||
		 ( verb == "turn" && Contains( node.line.code, " by mouse" ) ) || EndsWith( node.line.code, " per second" ) )
	{
		return 1;
	}
	return 2;
}

bool Reader::IsAbility( const std::string& name ) const
{
	return std::any_of( m_abilities.begin(), m_abilities.end(), [&]( const AbilityRef& a ) { return a.name == name; } );
}

bool Reader::IsStatus( const std::string& name ) const
{
	return std::any_of( m_statuses.begin(), m_statuses.end(), [&]( const auto& s ) { return s.first == name; } );
}

bool Reader::IsTag( const std::string& name ) const
{
	return std::any_of( m_tags.begin(), m_tags.end(), [&]( const auto& s ) { return s.first == name; } );
}

bool Reader::IsItemField( const std::string& whole ) const
{
	return std::any_of( m_fields.begin(), m_fields.end(), [&]( const FieldDecl& f ) { return f.whole == whole && f.where == "item"; } );
}

// A name as the engine knows it: one the sheet declares or imports, or one of a mod it names. With
// `check`, a name it does not know is a mistake.
std::string Reader::Whole( const std::string& name, int line, bool check )
{
	auto own = m_own.find( name );
	if ( own != m_own.end() )
	{
		return own->second;
	}
	auto imported = m_imports.find( name );
	if ( imported != m_imports.end() )
	{
		return imported->second;
	}
	const std::string first = Split( name, "." )[0];
	if ( Contains( name, "." ) && m_mods.count( first ) != 0 )
	{
		return name;
	}
	if ( check )
	{
		Fail( line, "\"" + name + "\": no such name here (this mod's are declared in its sections, another mod's are named: from MOD: " + name + ")" );
	}
	return m_mod.empty() ? name : m_mod + "." + name;
}

std::string Reader::FieldWhole( const std::string& name, int line )
{
	return Whole( name, line, true );
}

// --- Expressions ----------------------------------------------------------------------------------

struct Tok
{
	char kind = 'o'; // n a name, 9 a number, " a quoted text, ' ' spaces, o anything else
	std::string text;
};

std::vector<Tok> Tokens( const std::string& t )
{
	std::vector<Tok> out;
	const size_t n = t.size();
	size_t i = 0;
	while ( i < n )
	{
		const char c = t[i];
		size_t end = i + 1;
		char kind = 'o';
		if ( c == '"' )
		{
			const size_t close = t.find( '"', i + 1 );
			end = close == std::string::npos ? n : close + 1;
			kind = '"';
		}
		else if ( Letter( c ) )
		{
			while ( end < n && ( NameChar( t[end] ) || ( t[end] == '.' && end + 1 < n && Letter( t[end + 1] ) ) ) )
			{
				++end;
			}
			kind = 'n';
		}
		else if ( Digit( c ) || ( c == '.' && i + 1 < n && Digit( t[i + 1] ) ) )
		{
			while ( end < n && ( Digit( t[end] ) || t[end] == '.' ) )
			{
				++end;
			}
			kind = '9';
		}
		else if ( c == ' ' || c == '\t' )
		{
			while ( end < n && ( t[end] == ' ' || t[end] == '\t' ) )
			{
				++end;
			}
			kind = ' ';
		}
		out.push_back( Tok{ kind, t.substr( i, end - i ) } );
		i = end;
	}
	return out;
}

// The defines a text uses, put in place (with their arguments).
std::string Reader::Defines( const std::string& text, int line, int depth )
{
	if ( m_defines.empty() || depth > 8 )
	{
		return text;
	}
	// (An expression of several words put in place keeps its own order: in brackets. "2 * held_at"
	// with held_at "a + b" is 2 * (a + b), not 2 * a + b.)
	auto bracketed = []( const std::string& e ) {
		int words = 0;
		for ( const Tok& w : Tokens( e ) )
		{
			words += w.kind == ' ' ? 0 : 1;
		}
		return words > 1 ? "(" + e + ")" : e;
	};
	const std::vector<Tok> t = Tokens( text );
	std::string out;
	bool changed = false;
	for ( size_t i = 0; i < t.size(); ++i )
	{
		const Define* d = t[i].kind == 'n' ? DefineOf( t[i].text ) : nullptr;
		if ( d == nullptr )
		{
			out += t[i].text;
			continue;
		}
		changed = true;
		if ( d->params.empty() )
		{
			out += bracketed( d->body );
			continue;
		}
		// NAME(ARGUMENTS): the arguments up to its closing bracket.
		if ( i + 1 >= t.size() || t[i + 1].text != "(" )
		{
			Fail( line, d->name + " takes " + Number( int( d->params.size() ) ) + ": " + d->name + "(...)" );
			out += t[i].text;
			continue;
		}
		std::string inside;
		int level = 0;
		size_t k = i + 1;
		for ( ; k < t.size(); ++k )
		{
			level += t[k].text == "(" ? 1 : t[k].text == ")" ? -1 : 0;
			if ( level == 0 )
			{
				break;
			}
			if ( k > i + 1 )
			{
				inside += t[k].text;
			}
		}
		const Strings args = CommaParts( inside );
		if ( args.size() != d->params.size() )
		{
			Fail( line, d->name + " takes " + Number( int( d->params.size() ) ) + ", not " + Number( int( args.size() ) ) );
		}
		std::string body;
		for ( const Tok& b : Tokens( d->body ) )
		{
			std::string piece = b.text;
			if ( b.kind == 'n' )
			{
				const Strings parts = Split( b.text, "." );
				for ( size_t p = 0; p < d->params.size() && p < args.size(); ++p )
				{
					if ( parts[0] == d->params[p] )
					{
						// (An argument read through, b.distance, is a name; one used as a value keeps its order.)
						piece = parts.size() > 1 ? args[p] + b.text.substr( parts[0].size() ) : bracketed( args[p] );
					}
				}
			}
			body += piece;
		}
		out += bracketed( body );
		i = k;
	}
	return changed ? Defines( out, line, depth + 1 ) : out;
}

// x if c else y, in any expression: as numbers, c's truth picks x, else y (Python's order: the else's
// side may hold another). Inside brackets too.
std::string Reader::Conditionals( const std::string& text, int line, int depth )
{
	const std::vector<Tok> t = Tokens( text );
	// (None at all, or deeper than an expression may be: as it is, the expression's compiler says so.)
	if ( depth > 64 || std::none_of( t.begin(), t.end(), []( const Tok& one ) { return one.kind == 'n' && one.text == "if"; } ) )
	{
		return text;
	}
	const size_t none = std::string::npos;
	size_t ifAt = none, elseAt = none;
	int level = 0, waiting = 0;
	for ( size_t i = 0; i < t.size() && elseAt == none; ++i )
	{
		level += t[i].text == "(" ? 1 : t[i].text == ")" ? -1 : 0;
		if ( level != 0 || t[i].kind != 'n' )
		{
			continue;
		}
		if ( t[i].text == "if" )
		{
			waiting += ifAt == none ? 0 : 1;
			ifAt = ifAt == none ? i : ifAt;
		}
		else if ( t[i].text == "else" && ifAt != none )
		{
			elseAt = waiting == 0 ? i : none;
			waiting -= waiting > 0 ? 1 : 0;
		}
	}
	auto join = [&]( size_t from, size_t to ) {
		std::string out;
		for ( size_t k = from; k < to && k < t.size(); ++k )
		{
			out += t[k].text;
		}
		return Strip( out );
	};
	if ( ifAt == none )
	{
		// None at this level: perhaps inside its brackets.
		std::string out;
		for ( size_t i = 0; i < t.size(); ++i )
		{
			if ( t[i].text != "(" )
			{
				out += t[i].text;
				continue;
			}
			int inside = 0;
			size_t k = i;
			for ( ; k < t.size(); ++k )
			{
				inside += t[k].text == "(" ? 1 : t[k].text == ")" ? -1 : 0;
				if ( inside == 0 )
				{
					break;
				}
			}
			out += "(" + Conditionals( join( i + 1, k ), line, depth + 1 ) + ( k < t.size() ? ")" : "" );
			i = k;
		}
		return out;
	}
	if ( elseAt == none )
	{
		Fail( line, "x if c else y: its else" );
		return text;
	}
	const std::string x = Conditionals( join( 0, ifAt ), line, depth + 1 ), c = Conditionals( join( ifAt + 1, elseAt ), line, depth + 1 ),
					  y = Conditionals( join( elseAt + 1, t.size() ), line, depth + 1 );
	if ( x.empty() || c.empty() || y.empty() )
	{
		Fail( line, "x if c else y: a value, a condition and a value" );
		return text;
	}
	return "((1 - (not (" + c + "))) * (" + x + ") + (not (" + c + ")) * (" + y + "))";
}

std::string Reader::Expr( const std::string& text, const Ctx& ctx, int line )
{
	const std::vector<Tok> t = Tokens( DropUnits( Conditionals( Defines( text, line ), line ) ) );
	auto next = [&]( size_t k ) {
		k += 1;
		while ( k < t.size() && t[k].kind == ' ' )
		{
			++k;
		}
		return k;
	};
	std::string out;
	for ( size_t i = 0; i < t.size(); ++i )
	{
		if ( t[i].kind != 'n' )
		{
			if ( t[i].text == "!" )
			{
				Fail( line, "! is not: write not" );
			}
			out += t[i].text;
			continue;
		}
		const std::string& id = t[i].text;
		const size_t j = next( i );
		const std::string after = j < t.size() && t[j].kind == 'n' ? t[j].text : std::string();
		if ( after == "pressed" || after == "held" || after == "released" )
		{
			// An input: the tick it goes down, while it is down.
			const Input* input = InputOf( id );
			const std::string target = input != nullptr ? ( input->alias.empty() ? input->name : input->alias ) : id;
			if ( input == nullptr && IsEngineInput( id ) == false )
			{
				Fail( line, "\"" + id + "\" is no input: inputs, " + id + " = key KEY (or one of the engine's: use, jump, sprint, crouch)" );
			}
			if ( after == "released" )
			{
				Fail( line, id + " released: an ability starts on it (starts when " + id + " released); in an expression it comes later" );
			}
			if ( target == "use" && after == "held" )
			{
				if ( m_kind != "item" )
				{
					Fail( line, "use is an item's" );
				}
				out += "using." + m_name;
			}
			else if ( target == "use" && after == "pressed" )
			{
				if ( m_kind != "item" )
				{
					Fail( line, "use is an item's" );
				}
				out += m_name + ".used"; // (the item's use: the event a press of it says)
			}
			else
			{
				out += ( after == "pressed" ? "pressed." : "held." ) + target;
			}
			i = j;
			continue;
		}
		if ( after == "is" )
		{
			size_t k = next( j );
			bool negated = false;
			if ( k < t.size() && t[k].text == "not" )
			{
				negated = true;
				k = next( k );
			}
			const std::string what = k < t.size() && t[k].kind == 'n' ? t[k].text : std::string();
			if ( what == "local" )
			{
				// (One way to say whose screen: the reaction's.)
				Fail( line, id + " is local: a reaction says it after its event, seen by " + id + " only" );
				out += "0";
				i = k;
				continue;
			}
			if ( what.empty() )
			{
				Fail( line, id + " is KIND: character, player, body, a template's name" );
				out += id;
				continue;
			}
			if ( what == "prop" )
			{
				Fail( line, id + " is prop: a loose body is a body (" + id + " is body)" );
				out += "0";
				i = k;
				continue;
			}
			if ( ( what == "empty" || what == "full" ) && SetOf( id ) != nullptr )
			{
				// Empty: every field of the set 0 (not: one not 0). Full: every field not 0 (not: one 0).
				const FieldDecl* set = SetOf( id );
				const bool zero = ( what == "empty" ) != negated;
				std::string all;
				for ( int f = 1; f <= set->count; ++f )
				{
					all += ( f > 1 ? ( negated ? " or " : " and " ) : "" ) + set->whole + "." + std::to_string( f ) + ( zero ? " == 0" : " != 0" );
				}
				out += "(" + all + ")";
				i = k;
				continue;
			}
			if ( ( ctx.in == Ctx::In::Find || ctx.in == Ctx::In::Cast ) && id == ctx.loop )
			{
				if ( what != "character" && what != "player" )
				{
					Fail( line, id + " is " + what + ": in a for each, whether it is a character (" + id + " is character) or a player (one a person " +
									"drives: " + id + " is player); other kinds come later" );
				}
				out += std::string( negated ? "not " : "" ) + ( what == "player" ? "player" : "character" );
			}
			else if ( ctx.in == Ctx::In::Reaction && id == ctx.subject && negated == false )
			{
				out += what == "local" ? std::string( "local" ) : id + " is " + what;
			}
			else if ( ctx.in == Ctx::In::Reaction && ( what == "player" || what == "character" ) && IsRole( id ) && ( id == ctx.subject || ctx.onEvent ) )
			{
				// Another of the event's: whether it is a character, or a player (none there: not one).
				out += std::string( negated ? "not " : "" ) + "is_" + what + ( id == ctx.subject ? std::string() : " of " + id );
			}
			else
			{
				Fail( line, id + " is " + ( negated ? "not " : "" ) + what +
								": for now a reaction asks only what its own subject is (the one it is seen by, or at), with is, never is not" );
				out += id;
			}
			i = k;
			continue;
		}
		out += NameIn( id, ctx, line );
	}
	return out;
}

// One name of an expression in the engine's spelling (EngineExpression reads it after).
std::string Reader::NameIn( const std::string& id, const Ctx& ctx, int line )
{
	if ( id == "and" || id == "or" || id == "not" )
	{
		return id;
	}
	if ( id == "true" || id == "false" )
	{
		return id == "true" ? "1" : "0";
	}
	if ( id == "none" )
	{
		return "0"; // (a field that holds an entity: none)
	}
	if ( id == "mouse.x" || id == "mouse.y" || id == "wheel" )
	{
		// The player's mouse this tick (degrees, right and up) and the wheel's notches, while an
		// ability of its captures them (0 otherwise).
		return id == "wheel" ? id : id == "mouse.x" ? std::string( "mouse_x" ) : std::string( "mouse_y" );
	}
	if ( id == "mouse" )
	{
		Fail( line, "mouse alone is no value: mouse.x, mouse.y" );
		return "0";
	}
	if ( SetOf( id ) != nullptr )
	{
		Fail( line, id + " is a set: read as " + id + " is empty, is full (or is not), gone through with for each" );
		return "0";
	}
	const Strings parts = Split( id, "." );
	const std::string& first = parts[0];
	static const char* const kStates[] = { "active", "ready", "cooldown", "uses" };
	auto isState = []( const std::string& w ) { return std::any_of( std::begin( kStates ), std::end( kStates ), [&]( const char* s ) { return w == s; } ); };
	if ( parts.size() == 1 )
	{
		if ( ctx.in == Ctx::In::Reaction && ctx.onEvent && ( id == "value" || id == "strength" ) )
		{
			return "event." + id;
		}
		if ( ( ctx.in == Ctx::In::Find || ctx.in == Ctx::In::Cast ) && id == ctx.loop )
		{
			Fail( line, id + " alone is no value: " + id + ".FIELD, " + id + ".distance, or " + id + " is player" );
			return "0";
		}
		if ( IsEngineValue( id ) || IsStatus( id ) )
		{
			return id;
		}
		if ( ( ctx.in == Ctx::In::Find ) && ( id == "distance" || id == "reach" ) )
		{
			Fail( line, id + " is what a for each found's: " + ctx.loop + "." + id );
			return id;
		}
		if ( m_own.count( id ) == 0 && m_imports.count( id ) == 0 )
		{
			Fail( line, IsRole( id ) ? id + " alone is no value: " + id + ".FIELD"
									 : IsAbility( id ) ? id + " alone is no value: " + id + ".active, " + id + ".ready, " + id + ".cooldown, " + id + ".uses"
													   : "\"" + id + "\": no such name here (declare it, or name another mod's: from MOD: " + id + ")" );
			return id;
		}
		const std::string whole = Whole( id, line, false );
		if ( IsItemField( whole ) && ( ctx.in == Ctx::In::Predict || ctx.in == Ctx::In::Hud || ( ctx.in == Ctx::In::Reaction && ctx.subject != "me" ) ) )
		{
			return "hand." + whole; // (the copy in its holder's hand)
		}
		return whole;
	}
	const std::string rest = id.substr( first.size() + 1 );
	// An ability's state: Hold.active, brawl.uppercut.Rise.ready.
	if ( isState( parts.back() ) && Capital( parts[parts.size() - 2] ) )
	{
		const std::string ability = id.substr( 0, id.size() - parts.back().size() - 1 );
		if ( parts.size() == 2 && IsAbility( first ) == false )
		{
			Fail( line, first + " is no ability of this file (another's: MOD.ITEM." + first + "." + parts.back() + ")" );
		}
		return parts.back() + " " + ability;
	}
	if ( rest == "distance" && parts.size() == 2 && EntityFieldOf( first ) != nullptr && SetOf( first ) == nullptr &&
		 ( ( ctx.in != Ctx::In::Find && ctx.in != Ctx::In::Cast ) || first != ctx.loop ) )
	{
		// A body a field holds: how far where its line met it is, from where the aim starts.
		if ( ctx.in != Ctx::In::Ability )
		{
			Fail( line, id + ": an ability reads how far a body is" );
			return "0";
		}
		return "distance:" + EntityFieldOf( first )->whole;
	}
	if ( ( rest == "scale" || rest == "static" ) && parts.size() == 2 &&
		 ( ( ctx.in == Ctx::In::Find && first == ctx.loop ) || EntityFieldOf( first ) != nullptr || SetOf( first ) != nullptr ) )
	{
		// A loose body's: how many times as big as made it is, whether it is frozen (0: none).
		if ( SetOf( first ) != nullptr )
		{
			Fail( line, id + ": a set holds many (for each b in " + first + ": b." + rest + ")" );
			return "0";
		}
		if ( ctx.in != Ctx::In::Ability && ctx.in != Ctx::In::Find )
		{
			Fail( line, id + ": an ability reads a body's " + rest );
			return "0";
		}
		return rest + ":" + ( ctx.in == Ctx::In::Find && first == ctx.loop ? std::string( "found" ) : EntityFieldOf( first )->whole );
	}
	if ( ( ctx.in == Ctx::In::Find || ctx.in == Ctx::In::Cast ) && first == ctx.loop )
	{
		if ( ( rest == "distance" || rest == "reach" ) && ctx.in == Ctx::In::Find )
		{
			return rest;
		}
		return FieldWhole( rest, line ) + " of target";
	}
	if ( IsStatus( first ) && rest == "remaining" )
	{
		return "remaining " + first;
	}
	if ( m_mods.count( first ) != 0 || m_own.count( id ) != 0 || m_imports.count( id ) != 0 )
	{
		const std::string whole = Whole( id, line, false );
		if ( IsItemField( whole ) && ( ctx.in == Ctx::In::Predict || ctx.in == Ctx::In::Hud || ( ctx.in == Ctx::In::Reaction && ctx.subject != "me" ) ) )
		{
			return "hand." + whole;
		}
		return whole;
	}
	if ( IsRole( first ) )
	{
		const std::string field = FieldWhole( rest, line );
		if ( ctx.in == Ctx::In::Reaction )
		{
			return first == ctx.subject ? field : field + " of " + first;
		}
		if ( ctx.in == Ctx::In::Ability || ctx.in == Ctx::In::Find )
		{
			if ( first != "owner" && first != "world" )
			{
				Fail( line, first + "." + rest + ": an ability reads its owner's fields (owner." + rest + ", or " + rest + ")" );
			}
			return first == "owner" || ctx.in == Ctx::In::Ability ? field : field + " of self";
		}
		return first == "local" ? field : field + " of " + first;
	}
	return Whole( id, line, true );
}

// An amount where `want` is its quantity: a number with its unit, a tuning name of that unit, or an
// expression (read when it acts).
bool Reader::Amount( const std::string& text, Q want, const Ctx& ctx, int line, std::string& out )
{
	const std::vector<Word> w = WordsOf( Strip( text ) );
	if ( w.empty() )
	{
		Fail( line, "a value is missing" );
		return false;
	}
	if ( IsValidFloat( w[0].text ) && w.size() <= 2 )
	{
		Q q = Q::None;
		const bool unit = w.size() == 2 && UnitOf( w[1].text, q );
		if ( w.size() == 2 && unit == false )
		{
			out = Expr( text, ctx, line );
			return true;
		}
		if ( unit && q != want )
		{
			Fail( line, "\"" + w[0].text + " " + w[1].text + "\" is " + QName( q ) + "; it wants " + QName( want ) );
			return false;
		}
		if ( unit == false && want != Q::None )
		{
			Fail( line, "\"" + w[0].text + "\" wants its unit: " + w[0].text + " " + QExample( want ) );
			return false;
		}
		out = w[0].text;
		return true;
	}
	if ( w.size() == 1 )
	{
		if ( const Tuned* t = TunedOf( w[0].text ) )
		{
			if ( ( t->unit && t->q != want ) || ( t->unit == false && want != Q::None ) )
			{
				Fail( line, w[0].text + " is " + ( t->unit ? QName( t->q ) : "a number without a unit" ) + "; here it wants " + QName( want ) );
				return false;
			}
		}
	}
	out = Expr( text, ctx, line );
	return true;
}

// --- Abilities ------------------------------------------------------------------------------------

void Reader::Ability( const AbilityRef& a )
{
	const Node& node = *a.node;
	const int number = node.line.number;
	std::string trigger;
	int triggerLine = number;
	Strings settings;
	const Node* steps = nullptr; // do, every tick or every T
	std::string stepsKind;
	const Node* onStart = nullptr; // (a runs while ability's)
	const Node* onEnd = nullptr;
	Ctx ctx;
	for ( const Node& line : node.under )
	{
		const std::string& code = line.line.code;
		const int at = line.line.number;
		const std::vector<Word> w = WordsOf( code );
		const std::string verb = First( w );
		auto oneLine = [&]() {
			if ( line.under.empty() == false )
			{
				Fail( line.under[0].line.number, "nothing goes under " + verb + ": only an ability's do, every tick and every T have lines under them" );
			}
		};
		if ( verb == "starts" || verb == "runs" )
		{
			oneLine();
			if ( trigger.empty() == false )
			{
				Fail( at, "an ability starts one way: starts on EVENT, starts when CONDITION, or runs while CONDITION" );
				continue;
			}
			triggerLine = at;
			if ( verb == "starts" && w.size() >= 3 && w[1].text == "on" )
			{
				// starts on EVENT [if C]
				const std::string event = w[2].text;
				// (An entity's own: a player used it, its prompt.)
				const bool used = m_kind == "entity" && event == "used";
				if ( event == "used" && m_kind != "entity" )
				{
					Fail( at, "starts on used is an entity's (its prompt: a player used it)" );
					continue;
				}
				std::string whole = used || IsEngineEvent( event ) ? event : Whole( event, at, true );
				trigger = "on " + whole;
				if ( w.size() > 3 )
				{
					if ( w[3].text != "if" || w.size() < 5 )
					{
						Fail( at, "starts on EVENT [if CONDITION]" );
						continue;
					}
					trigger += " if " + Expr( From( code, w, 4 ), ctx, at );
				}
				continue;
			}
			const bool when = verb == "starts" && w.size() >= 3 && w[1].text == "when";
			const bool runs = verb == "runs" && w.size() >= 3 && w[1].text == "while";
			if ( when == false && runs == false )
			{
				Fail( at, "starts on EVENT [if CONDITION], starts when CONDITION, or runs while CONDITION" );
				continue;
			}
			ctx.whileAbility = runs;
			Strings all = Conjuncts( From( code, w, 2 ) );
			const std::vector<Word> c = all.empty() ? std::vector<Word>() : WordsOf( all[0] );
			const bool input = c.size() == 2 && ( c[1].text == ( when ? "pressed" : "held" ) || ( when && c[1].text == "released" ) );
			const Input* in = input ? InputOf( c[0].text ) : nullptr;
			const std::string target = in != nullptr ? ( in->alias.empty() ? in->name : in->alias ) : c.empty() ? std::string() : c[0].text;
			const bool known = in != nullptr || ( input && IsEngineInput( c[0].text ) );
			std::string head;
			if ( input && known && target == "use" && c[1].text != "released" )
			{
				head = when ? "on use pressed" : "on use held";
				if ( m_kind != "item" )
				{
					Fail( at, "use is an item's (a player file's abilities start on other inputs: jump, sprint, a key)" );
				}
				all.erase( all.begin() );
			}
			else if ( input && known && when )
			{
				head = ( c[1].text == "pressed" ? "on press " : "on release " ) + target;
				all.erase( all.begin() );
			}
			if ( head.empty() )
			{
				trigger = ( when ? "when " : "while " ) + Expr( JoinAnd( all ), ctx, at );
			}
			else
			{
				trigger = head + ( all.empty() ? std::string() : " if " + Expr( JoinAnd( all ), ctx, at ) );
			}
			continue;
		}
		if ( verb == "as" )
		{
			oneLine();
			if ( w.size() != 2 || ( w[1].text != "carrier" && w[1].text != "item" && w[1].text != "holder" ) )
			{
				Fail( at, "as carrier (whoever carries it, out or not), as item (the item lying in the world), or as holder (the default)" );
				continue;
			}
			if ( m_kind != "item" )
			{
				Fail( at, "as " + w[1].text + " is for an item's abilities" );
				continue;
			}
			settings.push_back( ( w[1].text == "item" ? "on item" : "for " + w[1].text ) + std::string( "\x1f" ) + Number( at ) );
			continue;
		}
		if ( verb == "tags" || verb == "cancels" || ( verb == "blocked" && w.size() >= 3 && w[1].text == "by" ) )
		{
			oneLine();
			std::string names;
			for ( const std::string& one : CommaParts( From( code, w, verb == "blocked" ? 2 : 1 ) ) )
			{
				const std::vector<Word> p = WordsOf( one );
				std::string name;
				if ( verb == "tags" )
				{
					name = one;
					if ( IsTag( name ) == false )
					{
						Fail( at, "\"" + name + "\" is no tag here (tags " + name + ", in this file or its mod's common file)" );
					}
				}
				else if ( p.size() == 2 && ( p[0].text == "tag" || ( verb == "blocked" && p[0].text == "status" ) || p[0].text == "ability" ) )
				{
					name = p[1].text;
					const bool ok = p[0].text == "tag" ? IsTag( name ) : p[0].text == "status" ? IsStatus( name ) : IsAbility( name );
					if ( ok == false )
					{
						Fail( at, "\"" + name + "\" is no " + p[0].text + " here" );
					}
				}
				else
				{
					Fail( at, verb == "cancels" ? "cancels tag NAME, ability NAME" : "blocked by tag NAME, status NAME, ability NAME (each says which)" );
					continue;
				}
				names += ( names.empty() ? "" : ", " ) + name;
			}
			settings.push_back( ( verb == "blocked" ? std::string( "blocked by " ) : verb + " " ) + names + "\x1f" + Number( at ) );
			continue;
		}
		if ( verb == "cooldown" )
		{
			oneLine();
			const Strings p = CommaParts( From( code, w, 1 ) );
			std::string seconds;
			if ( Seconds( p[0], at, seconds ) == false )
			{
				continue;
			}
			std::string line = "cooldown " + seconds;
			if ( p.size() == 2 && BeginsWith( p[1], "group " ) && IsName( Strip( p[1].substr( 6 ) ) ) )
			{
				line += " shared " + Strip( p[1].substr( 6 ) );
			}
			else if ( p.size() != 1 )
			{
				Fail( at, "cooldown T [, group NAME]" );
				continue;
			}
			settings.push_back( line + "\x1f" + Number( at ) );
			continue;
		}
		if ( verb == "charges" )
		{
			oneLine();
			const Strings p = CommaParts( From( code, w, 1 ) );
			if ( IsValidInt( p[0] ) == false || ToInt( p[0] ) < 1 || p.size() > 2 )
			{
				Fail( at, "charges N [, refill when grounded | refill after T]" );
				continue;
			}
			std::string line = "uses " + p[0];
			if ( p.size() == 2 && p[1] == "refill when grounded" )
			{
				line += " refill ground";
			}
			else if ( p.size() == 2 && BeginsWith( p[1], "refill after " ) )
			{
				std::string seconds;
				if ( Seconds( p[1].substr( 13 ), at, seconds ) == false )
				{
					continue;
				}
				line += " refill after " + seconds;
			}
			else if ( p.size() == 2 )
			{
				Fail( at, "charges N [, refill when grounded | refill after T]" );
				continue;
			}
			settings.push_back( line + "\x1f" + Number( at ) );
			continue;
		}
		if ( verb == "lasts" )
		{
			oneLine();
			std::string seconds;
			if ( Seconds( From( code, w, 1 ), at, seconds ) )
			{
				settings.push_back( "lasts " + seconds + "\x1f" + Number( at ) );
			}
			continue;
		}
		if ( verb == "captures" )
		{
			// captures mouse, wheel: while it is on, the mouse turns no camera (the wheel zooms nothing):
			// mouse.x, mouse.y and wheel read them
			oneLine();
			std::string takes;
			for ( const std::string& one : CommaParts( From( code, w, 1 ) ) )
			{
				if ( one != "mouse" && one != "wheel" )
				{
					Fail( at, "captures mouse, wheel (either, or both)" );
					takes.clear();
					break;
				}
				takes += one == "mouse" ? " pointer" : " wheel";
			}
			if ( takes.empty() == false )
			{
				settings.push_back( "takes" + takes + "\x1f" + Number( at ) );
			}
			continue;
		}
		if ( verb == "ends" )
		{
			oneLine();
			if ( w.size() < 3 || w[1].text != "when" )
			{
				Fail( at, "ends when CONDITION" );
				continue;
			}
			settings.push_back( "until " + Expr( From( code, w, 2 ), ctx, at ) + "\x1f" + Number( at ) );
			continue;
		}
		if ( verb == "do" || verb == "every" )
		{
			const bool everyTick = verb == "every" && w.size() == 2 && w[1].text == "tick";
			if ( steps != nullptr )
			{
				Fail( at, "an ability's lines are one block: do, every tick or every T" );
				continue;
			}
			if ( verb == "do" && w.size() == 2 && m_routines.count( w[1].text ) != 0 )
			{
				if ( line.under.empty() == false )
				{
					Fail( line.under[0].line.number, "do " + w[1].text + " is the routine's lines: nothing goes under it" );
				}
				steps = m_routines[w[1].text];
				stepsKind = "do";
				continue;
			}
			if ( ( verb == "do" && w.size() != 1 ) || line.under.empty() )
			{
				Fail( at, verb == "do" && w.size() == 2 ? "do " + w[1].text + ": no such routine" : verb + ": its lines go under it" );
				continue;
			}
			steps = &line;
			stepsKind = everyTick ? "tick" : verb;
			continue;
		}
		if ( verb == "on" && w.size() == 2 && ( w[1].text == "start" || w[1].text == "end" ) )
		{
			const Node*& into = w[1].text == "start" ? onStart : onEnd;
			if ( into != nullptr || line.under.empty() )
			{
				Fail( at, into != nullptr ? "an ability has one on " + w[1].text : "on " + w[1].text + ": its lines go under it" );
				continue;
			}
			into = &line;
			continue;
		}
		Fail( at, "\"" + verb + "\" is not an ability's line: starts, runs, as, tags, blocked by, cancels, cooldown, charges, lasts, ends when, captures, do, every tick, "
				  "every T" );
	}
	if ( trigger.empty() )
	{
		Fail( number, "how does " + a.name + " start? starts on EVENT, starts when CONDITION, or runs while CONDITION" );
		return;
	}
	if ( steps != nullptr && ( ( stepsKind == "tick" && ctx.whileAbility == false ) || ( stepsKind == "do" && ctx.whileAbility ) ) )
	{
		Fail( steps->line.number, ctx.whileAbility ? "a runs while ability's lines are on start, every tick (or every T) and on end (it has no steps)"
												   : "every tick is a runs while ability's (here a lasting line acts while its step lasts: do)" );
		return;
	}
	if ( onStart != nullptr && ctx.whileAbility == false )
	{
		Fail( onStart->line.number, "on start is a runs while ability's (a do's first lines are when it starts)" );
		return;
	}
	if ( m_kind == "entity" )
	{
		settings.push_back( std::string( "on entity\x1f" ) + Number( number ) );
	}
	Emit( 0, "motion " + a.name + " " + trigger, triggerLine );
	for ( const std::string& s : settings )
	{
		const size_t cut = s.find( '\x1f' );
		Emit( 1, s.substr( 0, cut ), std::atoi( s.c_str() + cut + 1 ) );
	}
	if ( const std::string entities = EntitiesLine(); entities.empty() == false )
	{
		Emit( 1, entities, number );
	}
	if ( ctx.whileAbility )
	{
		// On start: once, when it starts (a while motion's own once lines). Every tick: its lasting lines
		// (and changes per second) at the motion's level, its once lines after "every tick".
		if ( onStart != nullptr )
		{
			for ( const Node& one : onStart->under )
			{
				if ( PartOf( one ) != 2 )
				{
					Fail( one.line.number, "on start happens once: a lasting line (steer, force, movement, link, per second) goes under every tick" );
				}
			}
			m_part = 2;
			m_changed.clear();
			Ctx once = ctx;
			once.onStart = true;
			Steps( onStart->under, 1, once );
		}
		if ( steps != nullptr )
		{
			m_part = 1;
			m_changed.clear();
			Steps( steps->under, 1, ctx );
			bool once = false;
			for ( const Node& one : steps->under )
			{
				once = once || ( PartOf( one ) & 2 ) != 0;
			}
			if ( once )
			{
				// Every tick, or every T (from when it starts: at once, then every T).
				std::string every = "tick";
				if ( stepsKind == "every" )
				{
					const std::vector<Word> e = WordsOf( steps->line.code );
					if ( Seconds( From( steps->line.code, e, 1 ), steps->line.number, every ) == false )
					{
						return;
					}
				}
				Emit( 1, "every " + every, steps->line.number );
				m_part = 2;
				// (Every T: its lines happen each time it comes round, a change too: no rate.)
				Ctx repeated = ctx;
				repeated.whileAbility = stepsKind != "every";
				m_changed.clear();
				Steps( steps->under, 1, repeated );
			}
		}
		m_part = 0;
	}
	else if ( steps != nullptr )
	{
		if ( stepsKind == "every" )
		{
			const std::vector<Word> w = WordsOf( steps->line.code );
			std::string seconds;
			if ( Seconds( From( steps->line.code, w, 1 ), steps->line.number, seconds ) )
			{
				Emit( 1, "every " + seconds, steps->line.number );
			}
		}
		m_changed.clear();
		Steps( steps->under, 1, ctx );
	}
	if ( onEnd != nullptr )
	{
		// On end: once, when it ends, whatever ends it.
		for ( const Node& one : onEnd->under )
		{
			if ( PartOf( one ) != 2 || one.Verb() == "wait" || one.Verb() == "let" )
			{
				Fail( one.line.number, "on end happens once: no lasting line, wait or let" );
			}
		}
		Emit( 1, "atend", onEnd->line.number );
		Ctx end = ctx;
		end.whileAbility = false;
		m_changed.clear();
		Steps( onEnd->under, 1, end );
	}
}

// let X = first WHAT along aim|facing[, sphere R], within D: a line thrown at once, the ability happening
// either way: the lines of the if X right after it are what it does to what the line holds, its else's
// what it does when it holds nothing. let X = line along aim within D, speed V, holds level|bodies|characters|players:
// a line that flies, the lines of the while X right after it acting while it holds. (A cast.)
// What a first WHAT along a line may hold, in the rules' words; "" for no such WHAT.
std::string FirstHolds( const std::string& what )
{
	return what == "character" ? "characters" : what == "player" ? "players" : what == "body" ? "bodies" : what == "entity" ? "bodies characters" : "";
}

void Reader::Let( const std::vector<Node>& nodes, size_t& k, int depth, const Ctx& ctx )
{
	const Node& node = nodes[k];
	const std::string& code = node.line.code;
	const int at = node.line.number;
	const std::vector<Word> w = WordsOf( code );
	const char* usage = "let X = first character|player|body|entity along aim|facing[, sphere R], within D (then if X), or let X = line along aim within D, "
						"speed V, holds level|bodies|characters|players (then while X)";
	if ( w.size() < 5 || w[2].text != "=" || IsName( w[1].text ) == false )
	{
		Fail( at, usage );
		return;
	}
	const std::string name = w[1].text;
	// (target may be one: an ability has no other)
	if ( ( name != "target" && ( IsWord( name ) || IsRole( name ) ) ) || m_mods.count( name ) != 0 || m_own.count( name ) != 0 || IsAbility( name ) )
	{
		Fail( at, "\"" + name + "\" is taken: a let's name is its own (target, hook)" );
		return;
	}
	if ( ctx.in != Ctx::In::Ability || ctx.whileAbility || node.under.empty() == false )
	{
		Fail( at, ctx.whileAbility ? std::string( "let in a runs while ability: not yet (a line is thrown when an ability starts)" ) : std::string( usage ) );
		return;
	}
	const Strings parts = CommaParts( From( code, w, 3 ) );
	const std::vector<Word> q = WordsOf( parts[0] );
	const bool first = q.size() == 4 && q[0].text == "first" && q[2].text == "along" && ( q[3].text == "aim" || q[3].text == "facing" );
	const bool flies = q.size() >= 5 && q[0].text == "line" && q[1].text == "along" && q[2].text == "aim" && q[3].text == "within";
	if ( first == false && flies == false )
	{
		Fail( at, usage );
		return;
	}
	std::string shape = "ray", range, speed, holds;
	if ( first )
	{
		const std::string& what = q[1].text;
		holds = FirstHolds( what );
		if ( holds.empty() )
		{
			Fail( at, "first character, first player, first body or first entity" );
			return;
		}
	}
	else if ( Amount( From( parts[0], q, 4 ), Q::Distance, ctx, at, range ) == false )
	{
		return;
	}
	for ( size_t p = 1; p < parts.size(); ++p )
	{
		const std::vector<Word> o = WordsOf( parts[p] );
		std::string v;
		if ( first && o.size() >= 2 && o[0].text == "sphere" && Amount( From( parts[p], o, 1 ), Q::Distance, ctx, at, v ) )
		{
			shape = "sphere " + v;
		}
		else if ( first && o.size() >= 2 && o[0].text == "within" && Amount( From( parts[p], o, 1 ), Q::Distance, ctx, at, v ) )
		{
			range = v;
		}
		else if ( flies && o.size() >= 2 && o[0].text == "speed" && Amount( From( parts[p], o, 1 ), Q::Speed, ctx, at, v ) )
		{
			speed = v;
		}
		else if ( flies && o.size() >= 2 && o[0].text == "holds" )
		{
			holds = From( parts[p], o, 1 );
		}
		else
		{
			Fail( at, "\"" + parts[p] + "\": " + usage );
			return;
		}
	}
	if ( range.empty() || ( flies && ( speed.empty() || holds.empty() ) ) )
	{
		Fail( at, first ? std::string( "let X = first ...: within D, how far its line reaches" ) : std::string( "let X = line ...: its speed and what it holds" ) );
		return;
	}
	const std::string block = first ? "if" : "while";
	if ( k + 1 >= nodes.size() || nodes[k + 1].line.code != block + " " + name || nodes[k + 1].under.empty() )
	{
		Fail( at, "let " + name + " ...: what it does to what its line holds goes under " + block + " " + name + ", right after it" );
		return;
	}
	Emit( depth, "cast " + shape + " range " + range + ( flies ? " speed " + speed : std::string() ) + " holds " + holds +
					 ( first && q[3].text == "facing" ? " along facing" : "" ) + ( first ? " optional" : "" ),
		  at );
	Ctx inside = ctx;
	inside.in = Ctx::In::Cast;
	inside.loop = name;
	k += 1;
	Steps( nodes[k].under, depth + 1, inside );
	if ( first && k + 1 < nodes.size() && nodes[k + 1].Verb() == "else" )
	{
		// What it does when the line holds nothing.
		k += 1;
		Emit( depth, "if not holding", nodes[k].line.number );
		Steps( nodes[k].under, depth + 1, ctx );
	}
}

void Reader::Steps( const std::vector<Node>& nodes, int depth, const Ctx& ctx )
{
	for ( size_t k = 0; k < nodes.size(); ++k )
	{
		const Node& node = nodes[k];
		const std::string& code = node.line.code;
		const int at = node.line.number;
		const std::vector<Word> w = WordsOf( code );
		const std::string verb = First( w );
		const bool block = verb == "if" || verb == "else" || verb == "for" || verb == "every";
		if ( m_part != 0 && ( verb == "if" || verb == "else" ) )
		{
			// (An if and its else where either has lines of this part.)
			const bool pairedElse = verb == "if" && k + 1 < nodes.size() && nodes[k + 1].Verb() == "else";
			const bool pairedIf = verb == "else" && k > 0 && nodes[k - 1].Verb() == "if";
			const int mask = PartOf( node ) | ( pairedElse ? PartOf( nodes[k + 1] ) : 0 ) | ( pairedIf ? PartOf( nodes[k - 1] ) : 0 );
			if ( ( mask & m_part ) == 0 )
			{
				continue;
			}
		}
		else if ( m_part != 0 && ( PartOf( node ) & m_part ) == 0 )
		{
			continue;
		}
		if ( block == false && node.under.empty() == false )
		{
			Fail( node.under[0].line.number, "nothing goes under \"" + verb + "\": only if, else, for each and every T have lines under them" );
		}
		const bool timed = verb == "movement" && Contains( code, ", for " ); // (movement ..., for T: given to each found)
		if ( ctx.in == Ctx::In::Find && ( verb == "steer" || verb == "force" || ( verb == "movement" && timed == false ) || verb == "link" ) )
		{
			// (A line that lasts acts on one, or on a set: not on each a for each finds, once.)
			Fail( at, verb + " lasts: not in a for each (keep what it finds in a set, SET += ..., and " + verb + " the set)" );
			continue;
		}
		if ( verb == "wait" )
		{
			if ( ctx.in == Ctx::In::Find )
			{
				Fail( at, "a wait is the ability's: not in a for each" );
				continue;
			}
			m_changed.clear(); // (the next step's ifs see what this one changed)
			if ( w.size() >= 3 && w[1].text == "until" )
			{
				// wait until C [or T]
				const std::string rest = From( code, w, 2 );
				const std::vector<Word> r = WordsOf( rest );
				std::string seconds;
				if ( r.size() >= 4 && r[r.size() - 3].text == "or" && Seconds( From( rest, r, r.size() - 2 ), at, seconds ) )
				{
					Emit( depth, "wait for " + Expr( rest.substr( 0, r[r.size() - 3].start ), ctx, at ) + " or " + seconds, at );
				}
				else if ( r.size() >= 3 && r[r.size() - 2].text == "or" && IsValidFloat( r.back().text ) )
				{
					Fail( at, "wait until CONDITION or T: T with its unit (or 0.3 s)" );
				}
				else
				{
					Emit( depth, "wait for " + Expr( rest, ctx, at ), at );
				}
				continue;
			}
			std::string seconds;
			if ( w.size() >= 2 && Seconds( From( code, w, 1 ), at, seconds ) )
			{
				Emit( depth, "wait " + seconds, at );
			}
			else if ( w.size() < 2 )
			{
				Fail( at, "wait T, wait until CONDITION, or wait until CONDITION or T" );
			}
			continue;
		}
		if ( verb == "if" )
		{
			if ( w.size() < 2 )
			{
				Fail( at, "if CONDITION" );
				continue;
			}
			// (Decided when its step starts: a field a line above it in the step fills or changes is read
			// as it was. The physics gun's Pick finds, and its Grab starts when it holds one.)
			for ( const Word& one : WordsOf( From( code, w, 1 ) ) )
			{
				auto changed = m_changed.find( one.text );
				if ( changed != m_changed.end() && ctx.in != Ctx::In::Find )
				{
					Fail( at, "if " + From( code, w, 1 ) + ": decided when its step starts, so it reads " + one.text + " as it was before line " +
								  Number( changed->second % kFromUsed ) + " changed it (a later step, after a wait, or another ability's condition, reads it changed)" );
					break;
				}
			}
			Emit( depth, "if " + Expr( From( code, w, 1 ), ctx, at ), at );
			Steps( node.under, depth + 1, ctx );
			continue;
		}
		if ( verb == "else" )
		{
			Emit( depth, code, at );
			Steps( node.under, depth + 1, ctx );
			continue;
		}
		if ( verb == "for" )
		{
			ForEach( node, depth, ctx );
			continue;
		}
		if ( verb == "every" )
		{
			std::string seconds;
			if ( w.size() < 2 || Seconds( From( code, w, 1 ), at, seconds ) == false )
			{
				if ( w.size() < 2 )
				{
					Fail( at, "every T: its lines under it" );
				}
				continue;
			}
			if ( k + 1 < nodes.size() && nodes[k + 1].Verb() != "wait" )
			{
				Fail( nodes[k + 1].line.number, "after every T's lines, its step ends: a wait, or the ability's end" );
			}
			Emit( depth, "every " + seconds, at );
			Steps( node.under, depth, ctx );
			continue;
		}
		if ( verb == "end" )
		{
			Emit( depth, "end", at );
			continue;
		}
		if ( verb == "start" || verb == "stop" )
		{
			// start ABILITY, stop ABILITY [until CONDITION]: another of this file's
			const bool until = w.size() >= 4 && w[2].text == "until";
			if ( w.size() < 2 || IsAbility( w[1].text ) == false || ( verb == "start" && w.size() != 2 ) || ( verb == "stop" && w.size() != 2 && until == false ) )
			{
				Fail( at, verb == "start" ? "start ABILITY: one of this file's" : "stop ABILITY [until CONDITION]: one of this file's" );
				continue;
			}
			Emit( depth, verb + " " + w[1].text + ( until ? " until " + Expr( From( code, w, 3 ), ctx, at ) : std::string() ), at );
			continue;
		}
		if ( verb == "let" )
		{
			Let( nodes, k, depth, ctx );
			continue;
		}
		if ( w.size() == 1 && m_routines.count( verb ) != 0 )
		{
			Steps( m_routines[verb]->under, depth, ctx );
			continue;
		}
		Act( node, depth, ctx );
		if ( w.size() >= 3 && ( w[1].text == "=" || w[1].text == "+=" || w[1].text == "-=" ) && m_changed.count( w[0].text ) == 0 )
		{
			m_changed[w[0].text] = at;
		}
	}
}

// for each X in QUERY: a find, its lines for each thing it found.
void Reader::ForEach( const Node& node, int depth, const Ctx& ctx )
{
	const std::string& code = node.line.code;
	const int at = node.line.number;
	const std::vector<Word> w = WordsOf( code );
	if ( w.size() < 5 || w[1].text != "each" || w[3].text != "in" || IsName( w[2].text ) == false )
	{
		Fail( at, "for each X in QUERY (characters in SHAPE, bodies in Blast, ...)" );
		return;
	}
	if ( ctx.in == Ctx::In::Find )
	{
		Fail( at, "a for each in a for each comes later" );
		return;
	}
	const std::string loop = w[2].text;
	if ( IsWord( loop ) || IsRole( loop ) || m_mods.count( loop ) != 0 || m_own.count( loop ) != 0 )
	{
		Fail( at, "\"" + loop + "\" is taken: a for each's name is its own (p, b)" );
		return;
	}
	std::string find;
	const FieldDecl* set = SetOf( Strip( From( code, w, 4 ) ) );
	if ( set != nullptr )
	{
		find = "find set " + set->whole; // (what the set holds, as the tick found it)
	}
	else if ( QueryFind( From( code, w, 4 ), at, find ) == false )
	{
		return;
	}
	Emit( depth, find, at );
	Ctx inside = ctx;
	inside.in = Ctx::In::Find;
	inside.loop = loop;
	// (Its lines are what it does to each, every one of them, whatever part of a runs while's tick
	// it is in: a steer there acts on each found.)
	const int part = m_part;
	m_part = 0;
	Steps( node.under, depth + 1, inside );
	m_part = part;
}

// A query of what is in a shape (characters in sphere 3 m at anchor, ...) as a find's line.
bool Reader::QueryFind( std::string query, int at, std::string& find )
{
	if ( const Define* d = DefineOf( Strip( query ) ) )
	{
		query = d->body;
	}
	const Strings parts = CommaParts( query );
	const std::vector<Word> q = WordsOf( parts[0] );
	const char* usage = "characters|players|bodies|entities in SHAPE [at PLACE], [turned to aim | not turned], [in sight], [max N], [characters first]; "
						"SHAPE: sphere R, box across X up Y ahead Z, capsule R H, or an Area3D of the scene by name";
	if ( q.size() < 3 || ( q[0].text != "characters" && q[0].text != "players" && q[0].text != "bodies" && q[0].text != "entities" ) || q[1].text != "in" )
	{
		Fail( at, q.size() >= 1 && q[0].text == "first" ? std::string( "a query's first: not yet" ) : std::string( usage ) );
		return false;
	}
	find = "find ";
	size_t k = 2;
	auto metres = [&]( const std::string& text, std::string& out ) { return Amount( text, Q::Distance, Ctx(), at, out ); };
	if ( q[k].text == "sphere" && k + 1 < q.size() )
	{
		std::string r;
		const size_t unit = k + 2 < q.size() && q[k + 2].text == "m" ? 1 : 0;
		if ( metres( parts[0].substr( q[k + 1].start, q[k + 1 + unit].end - q[k + 1].start ), r ) == false )
		{
			return false;
		}
		find += "sphere " + r;
		k += 2 + unit;
	}
	else if ( q[k].text == "box" )
	{
		std::string across = "0", up = "0", ahead = "0";
		k += 1;
		while ( k + 1 < q.size() && ( q[k].text == "across" || q[k].text == "up" || q[k].text == "ahead" ) )
		{
			const size_t unit = k + 2 < q.size() && q[k + 2].text == "m" ? 1 : 0;
			std::string v;
			if ( metres( parts[0].substr( q[k + 1].start, q[k + 1 + unit].end - q[k + 1].start ), v ) == false )
			{
				return false;
			}
			( q[k].text == "across" ? across : q[k].text == "up" ? up : ahead ) = v;
			k += 2 + unit;
		}
		find += "box (" + across + ", " + up + ", " + ahead + ")";
	}
	else if ( q[k].text == "capsule" )
	{
		// capsule R H: its radius and its height, each with its unit
		std::string r, h;
		k += 1;
		for ( std::string* into : { &r, &h } )
		{
			const size_t unit = k + 1 < q.size() && q[k + 1].text == "m" ? 1 : 0;
			if ( k >= q.size() || metres( parts[0].substr( q[k].start, q[k + unit].end - q[k].start ), *into ) == false )
			{
				if ( k >= q.size() )
				{
					Fail( at, "capsule R H: its radius and its height (capsule 0.5 m 2 m)" );
				}
				return false;
			}
			k += 1 + unit;
		}
		find += "capsule " + r + " " + h;
	}
	else
	{
		find += q[k].text;
		k += 1;
	}
	if ( q[0].text != "entities" )
	{
		find += " " + q[0].text;
	}
	std::string place;
	if ( k < q.size() && q[k].text == "at" )
	{
		if ( PlaceAt( parts[0].substr( q[k + 1 < q.size() ? k + 1 : k].start ), at, place ) == false )
		{
			return false;
		}
		k = q.size();
	}
	if ( k != q.size() )
	{
		Fail( at, usage );
		return false;
	}
	for ( size_t p = 1; p < parts.size(); ++p )
	{
		const std::string& part = parts[p];
		const std::vector<Word> o = WordsOf( part );
		if ( part == "turned to aim" )
		{
			find += " turned look";
		}
		else if ( part == "not turned" )
		{
			find += " turned none";
		}
		else if ( part == "in sight" )
		{
			find += " in sight";
		}
		else if ( part == "characters first" )
		{
			find += " characters first";
		}
		else if ( part == "players first" )
		{
			Fail( at, "players first: characters first (a character is anyone's: a player's, an NPC's)" );
			return false;
		}
		else if ( o.size() == 2 && o[0].text == "max" && IsValidInt( o[1].text ) )
		{
			find += " max " + o[1].text;
		}
		else if ( o.size() >= 2 && o[0].text == "at" && place.empty() )
		{
			if ( PlaceAt( From( part, o, 1 ), at, place ) == false )
			{
				return false;
			}
		}
		else
		{
			Fail( at, "\"" + part + "\": " + usage );
			return false;
		}
	}
	if ( place.empty() == false )
	{
		find += " at " + place;
	}
	return true;
}

// A place in the owner's frame or the scene: up 1 m ahead 1.3 m, a marker, a define's point.
bool Reader::PlaceAt( const std::string& place, int line, std::string& out )
{
	std::string text = Strip( place );
	if ( const Define* d = DefineOf( text ) )
	{
		text = d->body;
	}
	const std::vector<Word> w = WordsOf( text );
	if ( w.empty() )
	{
		Fail( line, "at PLACE" );
		return false;
	}
	if ( w[0].text == "point" )
	{
		// point D along aim, stopped by level
		const Strings parts = CommaParts( text );
		const std::vector<Word> p = WordsOf( parts[0] );
		if ( parts.size() != 2 || parts[1] != "stopped by level" || p.size() < 4 || p[p.size() - 2].text != "along" || p.back().text != "aim" )
		{
			Fail( line, "point D along aim, stopped by level (other points come later)" );
			return false;
		}
		std::string d;
		if ( Amount( parts[0].substr( p[1].start, p[p.size() - 3].end - p[1].start ), Q::Distance, Ctx(), line, d ) == false )
		{
			return false;
		}
		out = "look " + ( Contains( d, " " ) ? "(" + d + ")" : d );
		return true;
	}
	if ( w[0].text == "up" || w[0].text == "ahead" || w[0].text == "across" )
	{
		std::string across = "0", up = "0", ahead = "0";
		size_t k = 0;
		while ( k + 1 < w.size() && ( w[k].text == "across" || w[k].text == "up" || w[k].text == "ahead" ) )
		{
			const size_t unit = k + 2 < w.size() && w[k + 2].text == "m" ? 1 : 0;
			std::string v;
			if ( Amount( text.substr( w[k + 1].start, w[k + 1 + unit].end - w[k + 1].start ), Q::Distance, Ctx(), line, v ) == false )
			{
				return false;
			}
			( w[k].text == "across" ? across : w[k].text == "up" ? up : ahead ) = v;
			k += 2 + unit;
		}
		if ( k != w.size() )
		{
			Fail( line, "at up U ahead A across C (metres in the owner's frame)" );
			return false;
		}
		out = "(" + across + ", " + up + ", " + ahead + ")";
		return true;
	}
	if ( w.size() == 1 && ( w[0].text == "owner" || w[0].text == "item" ) )
	{
		out.clear();
		return true;
	}
	if ( w.size() == 1 && IsDotted( w[0].text ) && Contains( w[0].text, "." ) == false )
	{
		out = w[0].text; // (a marker of the scene)
		return true;
	}
	Fail( line, "at PLACE: up U ahead A across C, a marker of the scene, or a define's point" );
	return false;
}

bool Reader::Direction( const std::vector<Word>& w, size_t from, size_t to, const std::string& code, const Ctx& ctx, int line, std::string& out )
{
	if ( from >= to )
	{
		Fail( line, "which way: along aim, along facing, along move, up, down, away, or toward PLACE" );
		return false;
	}
	const std::string first = w[from].text;
	if ( first == "along" && to == from + 2 )
	{
		const std::string& d = w[from + 1].text;
		out = d == "aim" ? "along look" : "along " + d;
		if ( d == "look" )
		{
			Fail( line, "along aim (where the player looks)" );
			return false;
		}
		return true;
	}
	if ( first == "away" && to == from + 1 && ctx.in != Ctx::In::Find )
	{
		Fail( line, "away is from what a for each found (a blast's middle): inside one" );
		return false;
	}
	if ( ( first == "up" || first == "down" || first == "away" ) && to == from + 1 )
	{
		out = "along " + first;
		return true;
	}
	if ( first == "toward" && to == from + 2 && ctx.in == Ctx::In::Cast && w[from + 1].text == ctx.loop )
	{
		out = "along to"; // (toward what its line holds)
		return true;
	}
	if ( first == "toward" && to > from + 1 )
	{
		std::string place;
		if ( Toward( code.substr( w[from + 1].start, w[to - 1].end - w[from + 1].start ), ctx, line, place ) == false )
		{
			return false;
		}
		out = "toward " + place;
		return true;
	}
	Fail( line, "which way: along aim, along facing, along move, up, down, away, or toward PLACE" );
	return false;
}

bool Reader::Toward( const std::string& place, const Ctx& ctx, int line, std::string& out )
{
	(void)ctx;
	if ( place == "owner" )
	{
		out = "owner";
		return true;
	}
	std::string at;
	if ( PlaceAt( place, line, at ) == false )
	{
		return false;
	}
	if ( BeginsWith( at, "look " ) == false )
	{
		Fail( line, "toward owner, or toward a point along the aim (a define: point D along aim, stopped by level)" );
		return false;
	}
	out = at;
	return true;
}

// Whom a line acts on, as an "on WHO" (or nothing: its default).
bool Reader::Who( const std::string& who, const Ctx& ctx, int line, std::string& out )
{
	out.clear();
	if ( ( ctx.in == Ctx::In::Find || ctx.in == Ctx::In::Cast ) && who == ctx.loop )
	{
		return true;
	}
	if ( m_kind == "entity" && who == "owner" )
	{
		Fail( line, "in an entity's sheet, the entity is self (owner is who made it: not yet)" );
		return false;
	}
	if ( who == "owner" || ( m_kind == "entity" && who == "self" ) )
	{
		out = ctx.in == Ctx::In::Find || ctx.in == Ctx::In::Cast ? " on self" : "";
		return true;
	}
	if ( const FieldDecl* set = SetOf( who ) )
	{
		out = " on *" + set->whole; // (every entity the set holds)
		return true;
	}
	if ( const FieldDecl* field = EntityFieldOf( who ) )
	{
		out = " on " + field->whole;
		return true;
	}
	if ( who == "item" && ctx.in != Ctx::In::Find )
	{
		Fail( line, "the item does not push itself: its owner, or what a for each found" );
		return false;
	}
	Fail( line, "\"" + who + "\": a line acts on owner, or on what a for each found (" + ( ctx.loop.empty() ? std::string( "for each p in ..." ) : ctx.loop ) +
					"); a field's entity: not yet" );
	return false;
}

// What a line does.
void Reader::Act( const Node& node, int depth, const Ctx& ctx )
{
	const std::string& code = node.line.code;
	const int at = node.line.number;
	const std::vector<Word> w = WordsOf( code );
	const std::string verb = First( w );
	// NAME = V, NAME += V, NAME -= V [per second]
	if ( w.size() >= 3 && ( w[1].text == "+=" || w[1].text == "-=" ) && SetOf( w[0].text ) != nullptr )
	{
		// SET += QUERY: what it finds kept in the set; SET -= X: what a for each found taken out.
		const FieldDecl* set = SetOf( w[0].text );
		if ( w.size() == 3 && EntityFieldOf( w[2].text ) != nullptr )
		{
			// SET += FIELD, SET -= FIELD: the field's entity kept in the set (while it has room), or taken out
			Emit( depth, std::string( w[1].text == "+=" ? "setkeep " : "setdrop " ) + set->whole + " @" + EntityFieldOf( w[2].text )->whole, at );
			return;
		}
		if ( w[1].text == "-=" )
		{
			if ( ctx.in != Ctx::In::Find || w.size() != 3 || w[2].text != ctx.loop )
			{
				Fail( at, set->name + " -= X: what a for each found (X its name)" );
				return;
			}
			Emit( depth, "drop " + set->whole, at );
			return;
		}
		std::string find;
		if ( ctx.in == Ctx::In::Find || ctx.in == Ctx::In::Cast || QueryFind( From( code, w, 2 ), at, find ) == false )
		{
			if ( ctx.in == Ctx::In::Find || ctx.in == Ctx::In::Cast )
			{
				Fail( at, set->name + " += QUERY: at an ability's level (what it finds is kept)" );
			}
			return;
		}
		Emit( depth, find, at );
		Emit( depth + 1, "keep " + set->whole, at );
		return;
	}
	if ( verb == "release" && ( m_kind != "entity" || w.size() != 2 || InputOf( w[1].text ) == nullptr ) )
	{
		// release SET: every field of it emptied (what it held keeps the speed it has); in an entity's
		// sheet, release KEY is its owner's key let go of (below)
		const FieldDecl* set = w.size() == 2 ? SetOf( w[1].text ) : nullptr;
		if ( set == nullptr )
		{
			Fail( at, "release SET: a set of this file's (state of owner: NAME bodies, max N)" );
			return;
		}
		for ( int f = 1; f <= set->count; ++f )
		{
			Emit( depth, "change " + set->whole + "." + std::to_string( f ) + " = 0", at );
		}
		return;
	}
	if ( w.size() >= 3 && w[1].text == "=" && EntityFieldOf( w[0].text ) != nullptr && w[2].text == "first" )
	{
		// FIELD = first WHAT along aim|facing, within D: what is first along the line, kept in the field
		// (none when nothing is)
		const FieldDecl* field = EntityFieldOf( w[0].text );
		const Strings parts = CommaParts( From( code, w, 2 ) );
		const std::vector<Word> q = WordsOf( parts[0] );
		const char* usage = "FIELD = first character|player|body|entity along aim|facing, within D";
		const std::string what = q.size() == 4 ? q[1].text : std::string();
		const std::string holds = FirstHolds( what );
		if ( q.size() != 4 || holds.empty() || q[2].text != "along" || ( q[3].text != "aim" && q[3].text != "facing" ) || ctx.in == Ctx::In::Find ||
			 ctx.in == Ctx::In::Cast )
		{
			Fail( at, ctx.in == Ctx::In::Find || ctx.in == Ctx::In::Cast ? std::string( "a field from a query: at an ability's level" ) : std::string( usage ) );
			return;
		}
		std::string range;
		for ( size_t p = 1; p < parts.size(); ++p )
		{
			const std::vector<Word> o = WordsOf( parts[p] );
			if ( o.size() >= 2 && o[0].text == "within" && Amount( From( parts[p], o, 1 ), Q::Distance, ctx, at, range ) )
			{
				continue;
			}
			Fail( at, o.size() >= 1 && o[0].text == "sphere" ? std::string( "a field from a query along a sphere: not yet (a line)" ) : "\"" + parts[p] + "\": " + usage );
			return;
		}
		if ( range.empty() )
		{
			Fail( at, std::string( usage ) + ": within D, how far its line reaches" );
			return;
		}
		Emit( depth, "pick @" + field->whole + " " + range + " " + ( q[3].text == "aim" ? "look" : "facing" ) + " " + holds, at );
		return;
	}
	if ( w.size() >= 3 && w[1].text == "=" && w[2].text == "first" )
	{
		Fail( at, w[0].text + " = first ...: " + w[0].text + " a field that holds one entity (state of owner: " + w[0].text + " body?)" );
		return;
	}
	// A loose body's authority: WHO.static = true|false, WHO.scale = V, move WHO ..., turn WHO ...
	// WHO: a field's body, a set's every one, or what a for each found.
	auto bodyTarget = [&]( const std::string& who, const std::string& what ) -> std::string {
		if ( ctx.in == Ctx::In::Find && who == ctx.loop )
		{
			return "found";
		}
		if ( const FieldDecl* set = SetOf( who ) )
		{
			return "@*" + set->whole;
		}
		if ( const FieldDecl* field = EntityFieldOf( who ) )
		{
			return "@" + field->whole;
		}
		Fail( at, "\"" + who + "\": " + what + " acts on a loose body: a field's (state of owner: NAME body?), a set's, or what a for each found" );
		return std::string();
	};
	auto bracketed = []( const std::string& v ) { return Contains( v, " " ) ? "(" + v + ")" : v; };
	const size_t dot = w.empty() ? std::string::npos : w[0].text.rfind( '.' );
	const std::string owner = dot != std::string::npos ? w[0].text.substr( 0, dot ) : std::string();
	const std::string property = dot != std::string::npos ? w[0].text.substr( dot + 1 ) : std::string();
	if ( w.size() >= 2 && ( property == "static" || property == "scale" ) && ( w[1].text == "=" || w[1].text == "+=" || w[1].text == "-=" ) &&
		 ( ( ctx.in == Ctx::In::Find && owner == ctx.loop ) || SetOf( owner ) != nullptr || EntityFieldOf( owner ) != nullptr ) )
	{
		// WHO.static = true: Box3D's static where it is (nothing moves it, not even gravity); false:
		// dynamic again, at rest. WHO.scale = V: V times as big as made (its shapes, its mass, its drawing).
		const std::string target = bodyTarget( owner, w[0].text );
		const std::string value = w.size() >= 3 ? From( code, w, 2 ) : std::string();
		if ( w[1].text != "=" )
		{
			Fail( at, w[0].text + " " + w[1].text + " V: " + w[0].text + " = " + w[0].text + ( w[1].text == "+=" ? " + V" : " - V" ) );
			return;
		}
		if ( property == "static" && value != "true" && value != "false" )
		{
			Fail( at, w[0].text + " = true or false (an if decides which)" );
			return;
		}
		std::string times;
		if ( target.empty() || value.empty() || ( property == "scale" && Amount( value, Q::None, ctx, at, times ) == false ) )
		{
			if ( value.empty() )
			{
				Fail( at, w[0].text + " = " + ( property == "static" ? "true or false" : "V (times as big as made)" ) );
			}
			return;
		}
		Emit( depth, property == "static" ? ( value == "true" ? "freeze " : "unfreeze " ) + target : "scale " + target + " " + bracketed( times ), at );
		return;
	}
	if ( verb == "freeze" || verb == "unfreeze" )
	{
		const std::string who = w.size() == 2 ? w[1].text : std::string( "WHO" );
		Fail( at, verb + " " + who + ": " + who + ".static = " + ( verb == "freeze" ? "true" : "false" ) + " (one way to say it)" );
		return;
	}
	if ( verb == "move" )
	{
		// move WHO to PLACE: its centre put there at once; move WHO DIRECTION by D: moved so far at
		// once. Its speed kept either way.
		const char* usage = "move WHO to PLACE (owner, a define's point along the aim), or move WHO DIRECTION by D";
		if ( CommaParts( code ).size() != 1 || w.size() < 4 )
		{
			Fail( at, usage );
			return;
		}
		const std::string target = bodyTarget( w[1].text, "move" );
		if ( target.empty() )
		{
			return;
		}
		if ( w[2].text == "to" )
		{
			// (Its centre at the owner's chest, or at a point along the aim.)
			const std::string written = From( code, w, 3 );
			std::string place = written;
			if ( written != "owner" && PlaceAt( written, at, place ) == false )
			{
				return;
			}
			if ( written != "owner" && BeginsWith( place, "look " ) == false )
			{
				Fail( at, "move WHO to owner, or to a point along the aim (a define: point D along aim, stopped by level)" );
				return;
			}
			Emit( depth, "place " + target + " to " + place, at );
			return;
		}
		size_t by = 2;
		while ( by < w.size() && w[by].text != "by" )
		{
			++by;
		}
		std::string direction, distance;
		if ( by + 1 >= w.size() )
		{
			Fail( at, usage );
			return;
		}
		if ( Direction( w, 2, by, code, ctx, at, direction ) == false || Amount( From( code, w, by + 1 ), Q::Distance, ctx, at, distance ) == false )
		{
			return;
		}
		std::string frame = direction;
		if ( BeginsWith( direction, "along " ) )
		{
			const std::string d = direction.substr( 6 );
			if ( d != "look" && d != "facing" && d != "move" && d != "up" && d != "down" && d != "away" )
			{
				Fail( at, "move WHO along aim, along facing, along move, up, down, away, or toward PLACE, by D" );
				return;
			}
			frame = d == "down" ? "world 0 -1 0" : d;
		}
		Emit( depth, "place " + target + " by " + bracketed( distance ) + " " + frame, at );
		return;
	}
	if ( verb == "weld" || verb == "rope" || verb == "spring" || verb == "hinge" || verb == "pivot" || verb == "nocollide" )
	{
		// Two bodies joined (on every machine on the same tick): weld A to B (as they are now), rope A to B
		// [, length D], spring A to B [, length D] [, stiffness N], hinge A to B around up|aim|facing|across,
		// pivot A to B, nocollide A with B. B: a field's body, or aim, within D (what the aim meets now: a
		// loose body, or the level). Each held where a line met it (a field a "first ... along" filled;
		// the aim: where it meets it), else at its centre.
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		const bool hinge = verb == "hinge";
		const std::string link = verb == "nocollide" ? "with" : "to";
		const std::string usage = verb + " A " + link + " B" + ( hinge ? " around up|aim|facing|across" : "" ) +
								  ( verb == "rope" ? "[, length D]" : verb == "spring" ? "[, length D][, stiffness N]" : "" ) +
								  " (B: a field's body, or aim, within D)";
		if ( p.size() != ( hinge ? 6u : 4u ) || p[2].text != link || ( hinge && p[4].text != "around" ) )
		{
			Fail( at, usage );
			return;
		}
		const std::string axis = hinge ? p[5].text : std::string();
		if ( hinge && axis != "up" && axis != "aim" && axis != "facing" && axis != "across" )
		{
			Fail( at, "hinge A to B around up, aim, facing or across (the owner's right)" );
			return;
		}
		const bool aim = p[3].text == "aim";
		const FieldDecl* other = aim ? nullptr : EntityFieldOf( p[3].text );
		if ( aim == false && ( other == nullptr || other->holds == "player" || other->holds == "character" ) )
		{
			Fail( at, "\"" + p[3].text + "\": " + verb + " joins a body to a field's body (state of owner: NAME body?), or to aim, within D" );
			return;
		}
		const std::string target = bodyTarget( p[1].text, verb );
		if ( target.empty() )
		{
			return;
		}
		std::string within, options;
		for ( size_t k = 1; k < parts.size(); ++k )
		{
			const std::vector<Word> o = WordsOf( parts[k] );
			std::string v;
			const std::string& what = First( o );
			const bool fits = ( what == "within" && aim ) || ( what == "length" && ( verb == "rope" || verb == "spring" ) ) || ( what == "stiffness" && verb == "spring" );
			if ( o.size() < 2 || fits == false )
			{
				Fail( at, "\"" + parts[k] + "\" is not something " + verb + " takes: " + usage );
				return;
			}
			if ( Amount( From( parts[k], o, 1 ), what == "stiffness" ? Q::None : Q::Distance, ctx, at, v ) == false )
			{
				return;
			}
			if ( what == "within" )
			{
				within = v;
			}
			else
			{
				options += " " + what + " " + bracketed( v );
			}
		}
		if ( aim && within.empty() )
		{
			Fail( at, verb + " A " + link + " aim, within D: how far the aim reaches" );
			return;
		}
		Emit( depth, "join " + verb + " " + target + " " + ( aim ? "aim " + within : "@" + other->whole ) + options + ( hinge ? " around " + ( axis == "aim" ? std::string( "look" ) : axis ) : "" ), at );
		return;
	}
	if ( verb == "unjoin" )
	{
		// unjoin A: every joint of A's let go (a glued wall's welds too)
		const std::string target = w.size() == 2 ? bodyTarget( w[1].text, verb ) : std::string();
		if ( w.size() != 2 )
		{
			Fail( at, "unjoin A: every joint of A's let go" );
		}
		if ( target.empty() == false )
		{
			Emit( depth, "unjoin " + target, at );
		}
		return;
	}
	if ( verb == "turn" && Contains( code, " by mouse" ) == false )
	{
		// turn WHO to aim|facing: as the owner looks (its heading and its pitch), or faces; turn WHO by A
		// around up|aim|facing|across: about the axis (across: the owner's right), by the right hand's
		// rule (as Godot's rotate). At once, about its centre.
		const char* usage = "turn WHO to aim|facing, turn WHO by A around up|aim|facing|across, or turn WHO by mouse[, max V]";
		size_t around = 3;
		while ( around < w.size() && w[around].text != "around" )
		{
			++around;
		}
		const bool to = w.size() >= 3 && w[2].text == "to";
		if ( CommaParts( code ).size() != 1 || w.size() < 4 || ( to == false && ( w[2].text != "by" || around == 3 || around + 2 != w.size() ) ) )
		{
			Fail( at, usage );
			return;
		}
		if ( to && ( w.size() != 4 || ( w[3].text != "aim" && w[3].text != "facing" ) ) )
		{
			Fail( at, "turn WHO to aim, or to facing" );
			return;
		}
		const std::string axis = to ? std::string() : w[around + 1].text;
		if ( to == false && axis != "up" && axis != "aim" && axis != "facing" && axis != "across" )
		{
			Fail( at, "turn WHO by A around up, aim, facing or across (the owner's right)" );
			return;
		}
		const std::string target = bodyTarget( w[1].text, "turn" );
		if ( target.empty() )
		{
			return;
		}
		if ( to )
		{
			Emit( depth, "orient " + target + " to " + ( w[3].text == "aim" ? "look" : "facing" ), at );
			return;
		}
		std::string degrees;
		if ( Amount( code.substr( w[3].start, w[around - 1].end - w[3].start ), Q::Angle, ctx, at, degrees ) )
		{
			Emit( depth, "orient " + target + " by " + bracketed( degrees ) + " " + ( axis == "aim" ? "look" : axis ), at );
		}
		return;
	}
	if ( verb == "turn" )
	{
		// turn WHO by mouse[, max V]: turned by the player's mouse while an ability captures it (no mouse:
		// it keeps the way it faces). WHO: a field's body, a set's.
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		if ( p.size() != 4 || p[2].text != "by" || p[3].text != "mouse" )
		{
			Fail( at, "turn WHO by mouse[, max V]" );
			return;
		}
		std::string target;
		const std::string& who = p[1].text;
		if ( const FieldDecl* set = SetOf( who ) )
		{
			target = "@*" + set->whole;
		}
		else if ( const FieldDecl* field = EntityFieldOf( who ) )
		{
			target = "@" + field->whole;
		}
		else
		{
			Fail( at, "\"" + who + "\": turn by mouse acts on a field's body, a set's" );
			return;
		}
		std::string most = "720";
		for ( size_t k = 1; k < parts.size(); ++k )
		{
			const std::vector<Word> o = WordsOf( parts[k] );
			if ( o.size() < 2 || o[0].text != "max" || Amount( From( parts[k], o, 1 ), Q::Turn, ctx, at, most ) == false )
			{
				if ( o.size() < 2 || o[0].text != "max" )
				{
					Fail( at, "\"" + parts[k] + "\": turn WHO by mouse, max V (degrees a second)" );
				}
				return;
			}
		}
		Emit( depth, "spin " + target + " " + most, at );
		return;
	}
	if ( w.size() >= 3 && ( w[1].text == "=" || w[1].text == "+=" || w[1].text == "-=" ) )
	{
		const std::string target = w[0].text;
		if ( IsDotted( target ) == false || IsRole( Split( target, "." )[0] ) || ( ctx.in == Ctx::In::Find && Split( target, "." )[0] == ctx.loop ) )
		{
			Fail( at, "\"" + target + "\": an ability changes its own fields (another's comes from the mod's C++: emit an event)" );
			return;
		}
		std::string value = From( code, w, 2 );
		const bool rate = w[1].text != "=";
		const bool perSecond = EndsWith( value, " per second" );
		if ( perSecond )
		{
			value = Strip( value.substr( 0, value.size() - 11 ) );
		}
		// (What the mouse or the wheel did this tick is a count, not a rate: wheel notches, degrees.)
		const std::vector<Word> v = WordsOf( value );
		const bool input = std::any_of( v.begin(), v.end(), []( const Word& one ) { return one.text == "wheel" || BeginsWith( one.text, "mouse." ); } );
		if ( ctx.onStart && rate && perSecond == false )
		{
			// (Once, when it starts: a value set, its field read as the tick found it.)
			const std::string whole = FieldWhole( target, at );
			Emit( depth, "change " + whole + " = " + Expr( target + ( w[1].text == "+=" ? " + (" : " - (" ) + value + ")", ctx, at ), at );
			return;
		}
		if ( ctx.whileAbility && rate && perSecond == false && input == false )
		{
			Fail( at, "a runs while ability's += and -= go on every tick: say how much a second (" + code + " per second)" );
			return;
		}
		if ( perSecond && ( ctx.whileAbility == false || rate == false ) )
		{
			Fail( at, "per second is for += and -= in a runs while ability" );
			return;
		}
		const std::string whole = FieldWhole( target, at );
		Emit( depth, "change " + whole + " " + w[1].text + " " + Expr( value, ctx, at ) + ( perSecond ? " per second" : "" ), at );
		return;
	}
	if ( verb == "emit" )
	{
		if ( w.size() != 2 )
		{
			Fail( at, "emit EVENT, or emit EVENT(VALUES): its fields in order" );
			return;
		}
		std::string name = w[1].text;
		Strings args;
		const size_t open = name.find( '(' );
		if ( open != std::string::npos )
		{
			if ( EndsWith( name, ")" ) == false )
			{
				Fail( at, "emit EVENT(VALUES)" );
				return;
			}
			args = CommaParts( name.substr( open + 1, name.size() - open - 2 ) );
			name = name.substr( 0, open );
		}
		const std::string whole = Whole( name, at, true );
		const EventDecl* e = EventOf( whole );
		std::string value;
		for ( size_t k = 0; k < args.size(); ++k )
		{
			const std::string kind = e != nullptr && k < e->fields.size() ? e->fields[k].second : std::string();
			const bool entity = BeginsWith( kind, "character" ) || BeginsWith( kind, "player" ) || BeginsWith( kind, "body" ) || BeginsWith( kind, "entity" );
			if ( e != nullptr && k >= e->fields.size() )
			{
				Fail( at, name + " has " + Number( int( e->fields.size() ) ) + " fields" );
				return;
			}
			if ( ( ctx.in == Ctx::In::Find || ctx.in == Ctx::In::Cast ) && args[k] == ctx.loop && ( entity || e == nullptr ) )
			{
				continue; // (in a for each, what it found is the event's other entity; under a let's if, what it holds)
			}
			if ( entity || BeginsWith( kind, "point" ) || args[k] == ctx.loop || IsRole( args[k] ) )
			{
				Fail( at, "for now an event names its other entity in a for each only (what it found), and carries one number" );
				return;
			}
			if ( value.empty() == false )
			{
				Fail( at, "for now an event carries one number" );
				return;
			}
			value = Expr( args[k], ctx, at );
		}
		Emit( depth, "emit " + whole + ( value.empty() ? std::string() : " value " + value ), at );
		return;
	}
	if ( verb == "push" || verb == "force" )
	{
		// push WHO DIRECTION by [momentum] V | to V, then: max V, horizontal|vertical, ramp T
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		size_t by = 2;
		while ( by < p.size() && p[by].text != "by" && p[by].text != "to" )
		{
			++by;
		}
		if ( p.size() < 5 || by + 1 >= p.size() || ( verb == "force" && p[by].text != "by" ) )
		{
			Fail( at, verb == "push" ? "push WHO along DIRECTION by V (adds), or to V (sets), then: max V, horizontal or vertical"
									 : "force WHO along DIRECTION by A (m/s\xC2\xB2, every tick), then: max V, ramp T" );
			return;
		}
		std::string who, direction;
		if ( Who( p[1].text, ctx, at, who ) == false || Direction( p, 2, by, parts[0], ctx, at, direction ) == false )
		{
			return;
		}
		const bool sets = p[by].text == "to";
		size_t from = by + 1;
		const bool momentum = verb == "push" && p[from].text == "momentum";
		from += momentum ? 1 : 0;
		std::string value;
		if ( from >= p.size() ||
			 Amount( parts[0].substr( p[from].start ), verb == "force" ? Q::Accel : momentum ? Q::Momentum : Q::Speed, ctx, at, value ) == false )
		{
			if ( from >= p.size() )
			{
				Fail( at, verb + ": how much?" );
			}
			return;
		}
		std::string line = ( verb == "push" ? "impulse " : "force " ) + value;
		if ( momentum )
		{
			line += " kind momentum";
		}
		std::string replace = sets ? "all" : "";
		for ( size_t k = 1; k < parts.size(); ++k )
		{
			const std::vector<Word> o = WordsOf( parts[k] );
			std::string v;
			if ( o.size() >= 2 && o[0].text == "max" )
			{
				if ( Amount( From( parts[k], o, 1 ), Q::Speed, ctx, at, v ) == false )
				{
					return;
				}
				line += " top " + v;
			}
			else if ( verb == "force" && o.size() >= 2 && ( o[0].text == "ramp" || o[0].text == "for" ) )
			{
				if ( Seconds( From( parts[k], o, 1 ), at, v ) == false )
				{
					return;
				}
				line += " " + o[0].text + " " + v; // (for T: it acts T from when its step starts)
			}
			else if ( sets && o.size() == 1 && ( o[0].text == "horizontal" || o[0].text == "vertical" ) )
			{
				replace = o[0].text;
			}
			else
			{
				Fail( at, "\"" + parts[k] + "\" is not something " + verb + " takes: max V" + ( verb == "force" ? ", ramp T" : sets ? ", horizontal, vertical" : "" ) );
				return;
			}
		}
		if ( replace.empty() == false )
		{
			line += " replace " + replace;
		}
		Emit( depth, line + who + " " + direction, at );
		return;
	}
	if ( verb == "steer" )
	{
		// steer WHO toward PLACE | along DIRECTION, speed V, accel A [, ramp T]
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		std::string who, direction;
		if ( p.size() < 4 || Who( p[1].text, ctx, at, who ) == false || Direction( p, 2, p.size(), parts[0], ctx, at, direction ) == false )
		{
			if ( p.size() < 4 )
			{
				Fail( at, "steer WHO toward PLACE, speed V, accel A" );
			}
			return;
		}
		std::string line = "steer" + who + " " + direction;
		bool speed = false, accel = false;
		for ( size_t k = 1; k < parts.size(); ++k )
		{
			const std::vector<Word> o = WordsOf( parts[k] );
			std::string v;
			const Q q = First( o ) == "speed" ? Q::Speed : First( o ) == "accel" ? Q::Accel : Q::Time;
			if ( o.size() < 2 || ( o[0].text != "speed" && o[0].text != "accel" && o[0].text != "ramp" && o[0].text != "for" ) )
			{
				Fail( at, "\"" + parts[k] + "\" is not something steer takes: speed V, accel A, ramp T, for T" );
				return;
			}
			if ( Amount( From( parts[k], o, 1 ), q, ctx, at, v ) == false )
			{
				return;
			}
			line += ( o[0].text == "accel" ? " strength " : " " + o[0].text + " " ) + v;
			speed = speed || o[0].text == "speed";
			accel = accel || o[0].text == "accel";
		}
		if ( speed == false || accel == false )
		{
			Fail( at, "steer ...: speed V (what it brings the velocity to) and accel A (how hard)" );
			return;
		}
		Emit( depth, line, at );
		return;
	}
	if ( verb == "movement" )
	{
		// movement PARAMETER VALUE, ...: walk 7 m/s, air control 0.6, along camera, airborne, for T
		std::string params, duration;
		for ( const std::string& part : CommaParts( From( code, w, 1 ) ) )
		{
			const std::vector<Word> o = WordsOf( part );
			if ( o.empty() )
			{
				continue;
			}
			if ( o[0].text == "for" )
			{
				if ( Seconds( From( part, o, 1 ), at, duration ) == false )
				{
					return;
				}
				continue;
			}
			if ( part == "along camera" || part == "along ground" )
			{
				params += std::string( " move_frame " ) + ( part == "along camera" ? "1" : "0" );
				continue;
			}
			if ( part == "airborne" )
			{
				params += " airborne 1";
				continue;
			}
			static const struct
			{
				const char* words;
				const char* param;
				Q q;
			} kParams[] = { { "walk", "walk_speed", Q::Speed },
							{ "sprint", "sprint_speed", Q::Speed },
							{ "jump", "jump_speed", Q::Speed },
							{ "accelerate", "accelerate", Q::None },
							{ "friction", "friction", Q::None },
							{ "stop speed", "stop_speed", Q::Speed },
							{ "air control", "air_control", Q::None },
							{ "gravity", "gravity", Q::Accel },
							{ "turn rate", "turn_rate", Q::None },
							{ "max fall", "max_fall", Q::Speed },
							{ "air friction", "air_friction", Q::None },
							{ "mass", "mass", Q::Mass },
							{ "max slope", "max_slope", Q::Angle } };
			bool found = false;
			for ( const auto& one : kParams )
			{
				const std::string words = one.words;
				if ( BeginsWith( part, words + " " ) == false )
				{
					continue;
				}
				std::string v;
				if ( Amount( part.substr( words.size() + 1 ), one.q, ctx, at, v ) == false )
				{
					return;
				}
				params += std::string( " " ) + one.param + " " + v;
				found = true;
				break;
			}
			if ( found == false )
			{
				Fail( at, "\"" + part + "\" is not something movement takes: walk, sprint, jump, accelerate, friction, stop speed, air control, gravity, turn "
										"rate, max fall, air friction, mass, max slope, along camera, airborne, for T" );
				return;
			}
		}
		if ( params.empty() )
		{
			Fail( at, "movement: what changes (walk 7 m/s, gravity 0 m/s\xC2\xB2, ...)" );
			return;
		}
		Emit( depth, "move" + ( duration.empty() ? std::string() : " for " + duration ) + params, at );
		return;
	}
	if ( verb == "launch" )
	{
		// launch carried | new KIND [along aim], speed V, lift V, ahead D, lives T [, from MARKER]
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		std::string line;
		size_t k = 2;
		if ( p.size() >= 2 && p[1].text == "carried" )
		{
			line = "launch carried";
		}
		else if ( p.size() >= 3 && p[1].text == "new" && IsDotted( p[2].text ) )
		{
			line = "launch new " + Whole( p[2].text, at, false );
			k = 3;
		}
		else
		{
			Fail( at, "launch carried, or launch new KIND, then: along aim, speed V, lift V, ahead D, lives T" );
			return;
		}
		if ( k < p.size() )
		{
			std::string direction;
			if ( Direction( p, k, p.size(), parts[0], ctx, at, direction ) == false )
			{
				return;
			}
			line += direction == "along look" ? std::string() : " " + direction;
		}
		for ( size_t i = 1; i < parts.size(); ++i )
		{
			const std::vector<Word> o = WordsOf( parts[i] );
			const std::string& word = First( o );
			std::string v;
			if ( word == "from" && o.size() == 2 )
			{
				line += " from " + o[1].text;
				continue;
			}
			const Q q = word == "ahead" ? Q::Distance : word == "lives" ? Q::Time : Q::Speed;
			if ( o.size() < 2 || ( word != "speed" && word != "lift" && word != "ahead" && word != "lives" ) )
			{
				Fail( at, "\"" + parts[i] + "\" is not something launch takes: speed V, lift V, ahead D, lives T, from MARKER" );
				return;
			}
			if ( Amount( From( parts[i], o, 1 ), q, ctx, at, v ) == false )
			{
				return;
			}
			line += " " + ( word == "lives" ? std::string( "seconds" ) : word ) + " " + v;
		}
		Emit( depth, line, at );
		return;
	}
	if ( verb == "throw" )
	{
		// throw WHO along DIRECTION, speed V, marking EVENT for T
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		std::string direction, speed, marks;
		if ( ctx.in != Ctx::In::Find || p.size() < 3 || p[1].text != ctx.loop )
		{
			Fail( at, "throw is for what a for each found: throw " + ( ctx.loop.empty() ? std::string( "b" ) : ctx.loop ) + " along aim, speed V, marking EVENT for T" );
			return;
		}
		if ( Direction( p, 2, p.size(), parts[0], ctx, at, direction ) == false )
		{
			return;
		}
		for ( size_t i = 1; i < parts.size(); ++i )
		{
			const std::vector<Word> o = WordsOf( parts[i] );
			if ( o.size() >= 2 && o[0].text == "speed" )
			{
				if ( Amount( From( parts[i], o, 1 ), Q::Speed, ctx, at, speed ) == false )
				{
					return;
				}
			}
			else if ( o.size() >= 4 && o[0].text == "marking" && o[2].text == "for" )
			{
				std::string seconds;
				if ( Seconds( From( parts[i], o, 3 ), at, seconds ) == false )
				{
					return;
				}
				marks = " marks " + Whole( o[1].text, at, true ) + " for " + seconds;
			}
			else
			{
				Fail( at, "\"" + parts[i] + "\" is not something throw takes: speed V, marking EVENT for T" );
				return;
			}
		}
		if ( speed.empty() || marks.empty() )
		{
			Fail( at, "throw ...: speed V, and marking EVENT for T (whom it strikes)" );
			return;
		}
		Emit( depth, "throw " + speed + " " + direction + marks, at );
		return;
	}
	if ( verb == "break" )
	{
		// break level within R [of PLACE], speed V, gone after T
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		if ( p.size() < 4 || p[1].text != "level" || p[2].text != "within" )
		{
			Fail( at, "break level within R [of PLACE], speed V, gone after T" );
			return;
		}
		size_t of = 3;
		while ( of < p.size() && p[of].text != "of" )
		{
			++of;
		}
		std::string radius, place;
		if ( Amount( parts[0].substr( p[3].start, p[of - 1].end - p[3].start ), Q::Distance, ctx, at, radius ) == false )
		{
			return;
		}
		if ( of + 1 < p.size() && PlaceAt( From( parts[0], p, of + 1 ), at, place ) == false )
		{
			return;
		}
		if ( place.empty() == false && BeginsWith( place, "look " ) == false )
		{
			Fail( at, "break level ... of PLACE: of owner, of item, or of a point along the aim" );
			return;
		}
		std::string line = "break radius " + radius;
		for ( size_t i = 1; i < parts.size(); ++i )
		{
			const std::vector<Word> o = WordsOf( parts[i] );
			std::string v;
			if ( o.size() >= 2 && o[0].text == "speed" )
			{
				if ( Amount( From( parts[i], o, 1 ), Q::Speed, ctx, at, v ) == false )
				{
					return;
				}
				line += " speed " + v;
			}
			else if ( o.size() >= 3 && o[0].text == "gone" && o[1].text == "after" )
			{
				if ( Seconds( From( parts[i], o, 2 ), at, v ) == false )
				{
					return;
				}
				line += " seconds " + v;
			}
			else
			{
				Fail( at, "\"" + parts[i] + "\" is not something break takes: speed V, gone after T" );
				return;
			}
		}
		Emit( depth, line + ( place.empty() ? std::string() : " at " + place ), at );
		return;
	}
	if ( verb == "give" )
	{
		// give WHO status S for T
		if ( w.size() < 6 || w[2].text != "status" || w[4].text != "for" )
		{
			Fail( at, "give WHO status STATUS for T" );
			return;
		}
		if ( IsStatus( w[3].text ) == false )
		{
			Fail( at, "\"" + w[3].text + "\" is no status here (statuses " + w[3].text + ", in this file or its mod's common file)" );
			return;
		}
		std::string seconds;
		const bool found = ( ctx.in == Ctx::In::Find || ctx.in == Ctx::In::Cast ) && w[1].text == ctx.loop;
		if ( found == false && w[1].text != "owner" )
		{
			Fail( at, "give owner status ..., or give what a for each found (" + ( ctx.loop.empty() ? std::string( "p" ) : ctx.loop ) + ")" );
			return;
		}
		if ( Seconds( From( code, w, 5 ), at, seconds ) == false )
		{
			return;
		}
		Emit( depth, "apply " + w[3].text + " for " + seconds + ( found ? " on target" : "" ), at );
		return;
	}
	if ( verb == "remove" )
	{
		Fail( at, "remove: despawn " + ( w.size() == 2 ? w[1].text : std::string( "WHO" ) ) + " (one word for it)" );
		return;
	}
	if ( verb == "despawn" )
	{
		// despawn item: the item takes itself away (an item's own ability, as item); despawn WHO: a loose
		// body gone on every machine on the same tick (its joints with it; a field naming it emptied).
		if ( w.size() != 2 )
		{
			Fail( at, "despawn WHO: a field's body, a set's, what a for each found; or despawn item (an item's ability as item)" );
			return;
		}
		if ( w[1].text == "item" )
		{
			Emit( depth, "remove self", at );
			return;
		}
		const std::string target = bodyTarget( w[1].text, "despawn" );
		if ( target.empty() == false )
		{
			Emit( depth, "despawn " + target, at );
		}
		return;
	}
	if ( verb == "seat" )
	{
		// seat user: the player who used it (its `starts on used`) sits in it, if nobody does (an
		// entity's: a seat).
		if ( m_kind != "entity" || w.size() != 2 || w[1].text != "user" )
		{
			Fail( at, m_kind != "entity" ? "seat user is an entity's (a seat)" : "seat user: the player who used it sits in it" );
			return;
		}
		Emit( depth, "seat user", at );
		return;
	}
	if ( verb == "motor" )
	{
		// motor self at S, torque T: its axle (an entity's: a wheel on the axle it was put on) driven at S
		// about its own +Z, relative to what it is on, with up to T, the ticks the line acts.
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		std::string speed, torque;
		bool ok = m_kind == "entity" && p.size() >= 4 && p[1].text == "self" && p[2].text == "at" &&
				  Amount( From( parts[0], p, 3 ), Q::Turn, ctx, at, speed );
		for ( size_t k = 1; ok && k < parts.size(); ++k )
		{
			const std::vector<Word> o = WordsOf( parts[k] );
			ok = o.size() >= 2 && o[0].text == "torque" && Amount( From( parts[k], o, 1 ), Q::Torque, ctx, at, torque );
		}
		if ( ok == false || torque.empty() )
		{
			Fail( at, m_kind != "entity" ? "motor is an entity's (its axle: a wheel)" : "motor self at S (\xC2\xB0/s), torque T (N\xC2\xB7m)" );
			return;
		}
		Emit( depth, "motor " + bracketed( speed ) + " " + bracketed( torque ), at );
		return;
	}
	if ( verb == "press" || verb == "release" )
	{
		// press KEY, release KEY: its owner's key (an entity's: a button is a key), for its owner's
		// entities that start on it.
		const Input* input = w.size() == 2 ? InputOf( w[1].text ) : nullptr;
		if ( m_kind != "entity" || input == nullptr )
		{
			Fail( at, m_kind != "entity" ? verb + " KEY is an entity's (its owner's key: a button)" : verb + " KEY: one of its inputs (inputs: NAME = key KEY)" );
			return;
		}
		Emit( depth, "ownerkey " + verb + " " + ( input->alias.empty() ? input->name : input->alias ), at );
		return;
	}
	if ( verb == "spawn" )
	{
		// spawn KIND at aim, within D [, lives T]: one of a kind (a word: the map's, crate; MOD.KIND: a
		// mod's item, melee.bat) where the aim meets something within D, resting on it (else D along the
		// aim); spawn copy of BODY at aim, within D [, lives T]: a copy of a field's body (its kind, its
		// size, frozen if it is). On every machine, from the server (its spawner's too, a round trip
		// later); the owner's, against the server's caps; gone after T (unsaid: the server's lifetime).
		const std::string usage = "spawn KIND at aim, within D[, lives T][, welded | , on axle][, upright], or spawn copy of BODY at aim, within D[, lives T][, welded]";
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		const bool copy = p.size() == 6 && p[1].text == "copy" && p[2].text == "of";
		if ( ( copy == false && p.size() != 4 ) || p[p.size() - 2].text != "at" || p.back().text != "aim" )
		{
			Fail( at, usage );
			return;
		}
		std::string what;
		if ( copy )
		{
			const FieldDecl* field = EntityFieldOf( p[3].text );
			if ( field == nullptr || field->holds == "player" || field->holds == "character" )
			{
				Fail( at, "\"" + p[3].text + "\": spawn copy of a field's body (state of owner: NAME body?)" );
				return;
			}
			what = "copy @" + field->whole;
		}
		else
		{
			const std::string& kind = p[1].text;
			if ( IsDotted( kind ) == false || IsWord( kind ) )
			{
				Fail( at, "\"" + kind + "\": spawn names a kind: a word for the map's (crate), MOD.KIND for a mod's item (melee.bat)" );
				return;
			}
			what = kind;
		}
		std::string within, lives;
		bool welded = false, axle = false, upright = false;
		for ( size_t k = 1; k < parts.size(); ++k )
		{
			const std::vector<Word> o = WordsOf( parts[k] );
			const std::string& word = First( o );
			if ( o.size() == 1 && word == "welded" )
			{
				welded = true; // (to what the aim met, as it is put there: a thruster on a crate)
				continue;
			}
			if ( o.size() == 2 && word == "on" && o[1].text == "axle" && copy == false )
			{
				axle = true; // (on an axle on what the aim met: a wheel, free to turn about its +Z)
				continue;
			}
			if ( o.size() == 1 && word == "upright" && copy == false )
			{
				upright = true; // (its up the world's, its front toward the look: a seat)
				continue;
			}
			if ( o.size() < 2 || ( word != "within" && word != "lives" ) )
			{
				Fail( at, "\"" + parts[k] + "\" is not something spawn takes: within D, lives T, welded, on axle, upright" );
				return;
			}
			if ( Amount( From( parts[k], o, 1 ), word == "within" ? Q::Distance : Q::Time, ctx, at, word == "within" ? within : lives ) == false )
			{
				return;
			}
		}
		if ( within.empty() )
		{
			Fail( at, "spawn ... at aim, within D: how far the aim reaches" );
			return;
		}
		if ( welded && axle )
		{
			Fail( at, "spawn ...: welded or on axle, not both" );
			return;
		}
		Emit( depth, "spawn " + what + " aim " + within + ( lives.empty() ? std::string() : " seconds " + bracketed( lives ) ) + ( welded ? " welded" : "" ) +
						 ( axle ? " axle" : "" ) + ( upright ? " upright" : "" ),
			  at );
		return;
	}
	if ( verb == "follow" )
	{
		std::string seconds;
		if ( w.size() < 4 || w[2].text != "over" || Seconds( From( code, w, 3 ), at, seconds ) == false )
		{
			if ( w.size() < 4 || w[2].text != "over" )
			{
				Fail( at, "follow PATH over T: a Path3D of the scene, and how long" );
			}
			return;
		}
		Emit( depth, "follow " + w[1].text + " over " + seconds, at );
		return;
	}
	if ( verb == "link" )
	{
		// link with X, reel V [, alone]: a rope to what a let's line holds
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		if ( ctx.in != Ctx::In::Cast || p.size() != 3 || p[1].text != "with" || p[2].text != ctx.loop )
		{
			Fail( at, "link with X, reel V [, alone]: under a let's while (or if), X what its line holds" );
			return;
		}
		std::string line = "link";
		for ( size_t k = 1; k < parts.size(); ++k )
		{
			const std::vector<Word> o = WordsOf( parts[k] );
			std::string v;
			if ( parts[k] == "alone" )
			{
				line += " alone";
			}
			else if ( o.size() >= 2 && ( o[0].text == "reel" || o[0].text == "length" ) &&
					  Amount( From( parts[k], o, 1 ), o[0].text == "reel" ? Q::Speed : Q::Distance, ctx, at, v ) )
			{
				line += " " + o[0].text + " " + v;
			}
			else
			{
				Fail( at, "\"" + parts[k] + "\" is not something link takes: reel V, length L, alone" );
				return;
			}
		}
		Emit( depth, line, at );
		return;
	}
	Fail( at, "\"" + verb + "\" is not something an ability does: NAME = V, BODY.static = true, BODY.scale = V, emit, push, force, steer, move, turn, "
						 "weld, rope, spring, hinge, pivot, nocollide, unjoin, despawn, movement, launch, throw, break, give, follow, wait, if, for each, every, end" );
}

// --- Reactions ------------------------------------------------------------------------------------

// A place a reaction says: point, end_point, a role or a part of one, the entity a field names, a part of
// the scene.
std::string Reader::ReactionPlace( const std::string& place, int line )
{
	if ( place == "end_point" )
	{
		return "end";
	}
	if ( place == "point" )
	{
		return "point";
	}
	const size_t slash = place.find( '/' );
	const std::string head = place.substr( 0, slash );
	const Strings parts = Split( head, "." );
	if ( parts.size() >= 2 && IsRole( parts[0] ) && slash == std::string::npos )
	{
		// local.pickup.target: the entity the local player's pickup.target names.
		return parts[0] + "@" + FieldWhole( head.substr( parts[0].size() + 1 ), line );
	}
	return place;
}

void Reader::Reaction( const Node& node )
{
	const int number = node.line.number;
	std::string code = node.line.code;
	std::string inlined;
	const size_t cut = InlineAt( code );
	if ( cut != std::string::npos )
	{
		inlined = Strip( code.substr( cut ) );
		code = Strip( code.substr( 0, cut ) );
	}
	const Strings parts = CommaParts( code );
	const std::vector<Word> w = WordsOf( parts[0] );
	const std::string verb = First( w );
	if ( verb == "predict" )
	{
		if ( inlined.empty() == false || node.under.empty() == false )
		{
			Fail( number, "a prediction is one line: predict EVENT when CONDITION [, cooldown T]" );
			return;
		}
		Predict( node, parts[0], parts );
		return;
	}
	if ( ( verb != "on" && verb != "while" ) || w.size() < 2 )
	{
		Fail( number, "a reaction: on EVENT [if CONDITION], or while CONDITION, then its lines (or one line, after some spaces); or predict EVENT when CONDITION" );
		return;
	}
	if ( m_kind == "player" )
	{
		Fail( number, "a player file has no reactions" );
		return;
	}
	const bool on = verb == "on";
	std::string event, condition;
	if ( on )
	{
		event = IsEngineEvent( w[1].text ) ? w[1].text : Whole( w[1].text, number, true );
		if ( w.size() > 2 && ( w[2].text != "if" || w.size() < 4 ) )
		{
			Fail( number, "on EVENT [if CONDITION]" );
			return;
		}
		condition = w.size() > 2 ? From( parts[0], w, 3 ) : std::string();
	}
	else
	{
		condition = From( parts[0], w, 1 );
	}
	std::string seenBy, cooldown;
	bool serverOnly = false;
	for ( size_t k = 1; k < parts.size(); ++k )
	{
		const std::vector<Word> p = WordsOf( parts[k] );
		if ( p.size() == 4 && p[0].text == "seen" && p[1].text == "by" && p[3].text == "only" &&
			 ( p[2].text == "holder" || p[2].text == "actor" || p[2].text == "target" ) )
		{
			seenBy = p[2].text;
		}
		else if ( parts[k] == "server only" )
		{
			serverOnly = true;
		}
		else if ( p.size() >= 2 && p[0].text == "cooldown" )
		{
			if ( Seconds( From( parts[k], p, 1 ), number, cooldown ) == false )
			{
				return;
			}
		}
		else
		{
			Fail( number, "\"" + parts[k] + "\": after a reaction's event and condition: seen by holder|actor|target only, server only, cooldown T" );
			return;
		}
	}
	if ( seenBy.empty() == false && on == false )
	{
		Fail( number, "seen by ... only is for a reaction on an event: whom the event names" );
		return;
	}
	// Whom it is about: who sees it, else a role its places name, else the file's: an item's holder
	// (its own while it lies about: a while), a reactions file's the one the event is said at (the
	// viewer's player: a while).
	std::string subject = seenBy;
	std::function<void( const std::string& )> placeRole = [&]( const std::string& line ) {
		const std::vector<Word> l = WordsOf( line );
		if ( l.size() < 2 || ( l[0].text != "at" && l[0].text != "beam" ) )
		{
			return;
		}
		std::string place = l[0].text == "at" ? l[1].text : l.size() >= 4 ? l[3].text : std::string();
		if ( EndsWith( place, ":" ) || EndsWith( place, "," ) )
		{
			place.pop_back();
		}
		const std::string role = place.substr( 0, place.find_first_of( "/." ) );
		if ( role == "holder" || role == "actor" || role == "target" || role == "local" )
		{
			if ( subject.empty() == false && subject != role )
			{
				Fail( number, "a reaction is about one: " + subject + " and " + role + " (for now)" );
			}
			subject = role;
		}
	};
	if ( inlined.empty() == false )
	{
		placeRole( inlined );
	}
	std::function<void( const std::vector<Node>& )> scan = [&]( const std::vector<Node>& lines ) {
		for ( const Node& one : lines )
		{
			placeRole( one.line.code );
			scan( one.under );
		}
	};
	scan( node.under );
	if ( subject.empty() )
	{
		subject = m_kind == "item" ? ( on ? "holder" : "me" ) : ( on ? "actor" : "local" );
	}
	Ctx ctx;
	ctx.in = Ctx::In::Reaction;
	ctx.subject = subject;
	ctx.onEvent = on;
	// "X is KIND" first, then local (seen by), then the rest: how version 1 reads a condition.
	Strings is, rest;
	for ( const std::string& c : Conjuncts( condition ) )
	{
		const std::vector<Word> cw = WordsOf( c );
		( cw.size() == 3 && cw[1].text == "is" && cw[2].text != "local" ? is : rest ).push_back( c );
	}
	Strings all;
	for ( const std::string& c : is )
	{
		all.push_back( Expr( c, ctx, number ) );
	}
	if ( seenBy.empty() == false )
	{
		all.push_back( "local" );
	}
	if ( rest.empty() == false )
	{
		std::string r = Expr( JoinAnd( rest ), ctx, number );
		all.push_back( Contains( " " + r + " ", " or " ) && ( is.empty() == false || seenBy.empty() == false ) ? "(" + r + ")" : r );
	}
	const std::string joined = JoinAnd( all );
	if ( on )
	{
		Emit( 0, "react on " + event + ( joined.empty() ? std::string() : " if " + joined ), number );
	}
	else
	{
		if ( joined.empty() )
		{
			Fail( number, "while CONDITION" );
			return;
		}
		Emit( 0, "react while " + joined, number );
	}
	if ( cooldown.empty() == false )
	{
		Emit( 1, "cooldown " + cooldown, number );
	}
	if ( serverOnly )
	{
		Emit( 1, "server only", number );
	}
	int depth = 1;
	if ( subject != "me" )
	{
		Emit( 1, "as " + subject, number );
		depth = 2;
	}
	if ( inlined.empty() == false )
	{
		if ( node.under.empty() == false )
		{
			Fail( node.under[0].line.number, "a reaction with its line on its own line has nothing under it" );
		}
		BodyLine( inlined, number, {}, depth, subject );
		return;
	}
	if ( node.under.empty() )
	{
		Fail( number, "what does it do? its lines under it (or one, after some spaces)" );
		return;
	}
	Body( node.under, depth, subject );
}

void Reader::Body( const std::vector<Node>& nodes, int depth, const std::string& subject )
{
	for ( size_t k = 0; k < nodes.size(); ++k )
	{
		const Node& node = nodes[k];
		const std::vector<Word> w = WordsOf( node.line.code );
		if ( First( w ) != "wait" )
		{
			BodyLine( node.line.code, node.line.number, node.under, depth, subject );
			continue;
		}
		// wait T: the lines after it happen T later, as an ability's steps do.
		std::string seconds;
		if ( w.size() < 2 || Seconds( From( node.line.code, w, 1 ), node.line.number, seconds ) == false )
		{
			if ( w.size() < 2 )
			{
				Fail( node.line.number, "wait T: the lines after it happen T later" );
			}
			return;
		}
		if ( node.under.empty() == false )
		{
			Fail( node.under[0].line.number, "nothing goes under wait: the lines after it happen later" );
		}
		if ( k + 1 == nodes.size() )
		{
			Fail( node.line.number, "wait T: the lines after it happen T later, and there are none" );
			return;
		}
		Emit( depth, "after " + seconds, node.line.number );
		Body( std::vector<Node>( nodes.begin() + std::ptrdiff_t( k + 1 ), nodes.end() ), depth + 1, subject );
		return;
	}
}

void Reader::BodyLine( const std::string& code, int line, const std::vector<Node>& under, int depth, const std::string& subject )
{
	const std::vector<Word> w = WordsOf( code );
	const std::string verb = First( w );
	auto nothingUnder = [&]() {
		if ( under.empty() == false )
		{
			Fail( under[0].line.number, "nothing goes under \"" + verb + "\": only at and chance have lines under them" );
		}
	};
	if ( verb == "at" )
	{
		// at PLACE[, attached][, up U ...][: WHAT]
		std::string head = code, what;
		{
			bool quoted = false;
			int level = 0;
			for ( size_t i = 0; i < code.size(); ++i )
			{
				const char c = code[i];
				quoted = c == '"' ? quoted == false : quoted;
				level += quoted ? 0 : c == '(' ? 1 : c == ')' ? -1 : 0;
				if ( c == ':' && quoted == false && level == 0 && ( i + 1 == code.size() || code[i + 1] == ' ' || code[i + 1] == '\t' ) )
				{
					head = code.substr( 0, i );
					what = Strip( code.substr( i + 1 ) );
					break;
				}
			}
		}
		const Strings parts = CommaParts( head );
		const std::vector<Word> p = WordsOf( parts[0] );
		if ( p.size() != 2 )
		{
			Fail( line, "at PLACE[, attached]: WHAT, or at PLACE with its lines under it" );
			return;
		}
		std::string scope = "at " + ReactionPlace( p[1].text, line );
		for ( size_t k = 1; k < parts.size(); ++k )
		{
			if ( parts[k] == "attached" )
			{
				scope += " attached";
				continue;
			}
			const std::vector<Word> o = WordsOf( parts[k] );
			std::string across = "0", up = "0", ahead = "0";
			size_t i = 0;
			while ( i + 1 < o.size() && ( o[i].text == "across" || o[i].text == "up" || o[i].text == "ahead" ) )
			{
				const size_t unit = i + 2 < o.size() && o[i + 2].text == "m" ? 1 : 0;
				std::string v;
				if ( Amount( parts[k].substr( o[i + 1].start, o[i + 1 + unit].end - o[i + 1].start ), Q::Distance, Ctx(), line, v ) == false )
				{
					return;
				}
				( o[i].text == "across" ? across : o[i].text == "up" ? up : ahead ) = v;
				i += 2 + unit;
			}
			if ( i == 0 || i != o.size() )
			{
				Fail( line, "\"" + parts[k] + "\": after at PLACE: attached, or up U ahead A across C" );
				return;
			}
			scope += " offset " + across + " " + up + " " + ahead;
		}
		Emit( depth, scope, line );
		if ( what.empty() == false )
		{
			if ( under.empty() == false )
			{
				Fail( under[0].line.number, "at PLACE: WHAT has nothing under it" );
			}
			BodyLine( what, line, {}, depth + 1, subject );
			return;
		}
		if ( under.empty() )
		{
			Fail( line, "at PLACE: what? (at PLACE: WHAT, or its lines under it)" );
			return;
		}
		Body( under, depth + 1, subject );
		return;
	}
	if ( verb == "beam" )
	{
		// beam ASSET between PLACE and end_point
		nothingUnder();
		if ( w.size() != 6 || w[2].text != "between" || w[4].text != "and" )
		{
			Fail( line, "beam ASSET between PLACE and end_point" );
			return;
		}
		if ( w[5].text != "end_point" )
		{
			Fail( line, "beam ... and end_point: for now a beam ends where the event's end is" );
			return;
		}
		Emit( depth, "at beam from " + ReactionPlace( w[3].text, line ), line );
		if ( AssetOf( w[1].text ) != nullptr )
		{
			AssetLines( w[1].text, line, depth + 1 );
		}
		else
		{
			Emit( depth + 1, "create " + w[1].text, line );
		}
		return;
	}
	if ( verb == "after" || verb == "wait" )
	{
		Fail( line, verb == "after" ? std::string( "after T: wait T, then the lines that happen later (as an ability's steps)" )
									: std::string( "wait T: on a line of its own, the lines after it happening T later" ) );
		return;
	}
	if ( verb == "chance" )
	{
		std::string v;
		if ( w.size() < 2 || Amount( From( code, w, 1 ), Q::None, Ctx(), line, v ) == false )
		{
			if ( w.size() < 2 )
			{
				Fail( line, "chance P, its lines under it" );
			}
			return;
		}
		if ( under.empty() )
		{
			Fail( line, verb + ": its lines go under it" );
			return;
		}
		Emit( depth, verb + " " + v, line );
		Body( under, depth + 1, subject );
		return;
	}
	nothingUnder();
	if ( ActionLine( code, line, depth ) )
	{
		return;
	}
	// Assets by name: NAME, NAME ...
	for ( const std::string& one : CommaParts( code ) )
	{
		if ( AssetOf( one ) == nullptr )
		{
			Fail( line, "\"" + one + "\" is no asset here, nor something a reaction does: sound, effect, play, set, call, shake, flash, at, beam, after, chance" );
			continue;
		}
		AssetLines( one, line, depth );
	}
}

// An asset's sounds and effects, as the reaction's lines.
void Reader::AssetLines( const std::string& name, int line, int depth )
{
	const Asset* a = AssetOf( name );
	(void)line;
	std::vector<Word> w = WordsOf( a->text );
	size_t first = 0;
	for ( size_t k = 0; k <= w.size(); ++k )
	{
		if ( k == w.size() || w[k].text == "and" )
		{
			if ( k > first && ActionLine( a->text.substr( w[first].start, w[k - 1].end - w[first].start ), a->line, depth ) == false )
			{
				Fail( a->line, "an asset is sound FILE ..., effect FILE [for T], or both with and between" );
			}
			first = k + 1;
		}
	}
}

// One thing a reaction does, as its line; false when the line is none of them.
bool Reader::ActionLine( const std::string& code, int line, int depth )
{
	const std::vector<Word> w = WordsOf( code );
	const std::string verb = First( w );
	if ( verb == "sound" )
	{
		// sound FILE [-5 dB][, pitch P][, jitter J][, range R m][, bus BUS]
		const Strings parts = CommaParts( code );
		const std::vector<Word> p = WordsOf( parts[0] );
		if ( p.size() < 2 )
		{
			Fail( line, "sound FILE, then: -5 dB, pitch P, jitter J, range R m, bus BUS" );
			return true;
		}
		std::string out = "sound " + p[1].text;
		Strings options;
		if ( p.size() > 2 )
		{
			options.push_back( From( parts[0], p, 2 ) );
		}
		options.insert( options.end(), parts.begin() + 1, parts.end() );
		for ( const std::string& o : options )
		{
			const std::vector<Word> ow = WordsOf( o );
			Q q = Q::None;
			if ( ow.size() == 2 && IsValidFloat( ow[0].text ) && UnitOf( ow[1].text, q ) && q == Q::Loudness )
			{
				out += " volume " + ow[0].text;
			}
			else if ( ow.size() >= 2 && ( ow[0].text == "pitch" || ow[0].text == "jitter" ) && IsValidFloat( ow[1].text ) && ow.size() == 2 )
			{
				out += " " + ow[0].text + " " + ow[1].text;
			}
			else if ( ow.size() >= 2 && ow[0].text == "range" )
			{
				std::string v;
				if ( Amount( From( o, ow, 1 ), Q::Distance, Ctx(), line, v ) == false )
				{
					return true;
				}
				out += " range " + v;
			}
			else if ( ow.size() == 2 && ow[0].text == "bus" )
			{
				out += " bus " + ow[1].text;
			}
			else
			{
				Fail( line, "\"" + o + "\" is not something sound takes: -5 dB, pitch P, jitter J, range R m, bus BUS" );
				return true;
			}
		}
		Emit( depth, out, line );
		return true;
	}
	if ( verb == "effect" )
	{
		// effect FILE [for T]
		if ( w.size() != 2 && ( w.size() < 4 || w[2].text != "for" ) )
		{
			Fail( line, "effect FILE [for T]" );
			return true;
		}
		std::string seconds;
		if ( w.size() >= 4 && Seconds( From( code, w, 3 ), line, seconds ) == false )
		{
			return true;
		}
		Emit( depth, "create " + w[1].text + ( seconds.empty() ? std::string() : " for " + seconds ), line );
		return true;
	}
	if ( verb == "play" )
	{
		// play PATH ANIMATION [else ANIMATION]
		if ( w.size() != 3 && ( w.size() != 5 || w[3].text != "else" ) )
		{
			Fail( line, "play PATH ANIMATION [else ANIMATION]" );
			return true;
		}
		Emit( depth, "play " + ReactionPlace( w[1].text, line ) + " " + w[2].text + ( w.size() == 5 ? " off " + w[4].text : std::string() ), line );
		return true;
	}
	if ( verb == "set" )
	{
		// set PATH:PROPERTY to VALUE [blend T], or to an expression
		const size_t colon = w.size() >= 2 ? w[1].text.find( ':' ) : std::string::npos;
		if ( w.size() < 4 || colon == std::string::npos || w[2].text != "to" )
		{
			Fail( line, "set PATH:PROPERTY to VALUE [blend T]" );
			return true;
		}
		const std::string path = ReactionPlace( w[1].text.substr( 0, colon ), line );
		const std::string property = w[1].text.substr( colon + 1 );
		const bool literal = w.size() == 4 || ( ( w.size() == 6 || w.size() == 7 ) && w[4].text == "blend" );
		if ( literal && ( IsValidFloat( w[3].text ) || w[3].text == "true" || w[3].text == "false" || BeginsWith( w[3].text, "\"" ) ||
						  BeginsWith( w[3].text, "rgb" ) || BeginsWith( w[3].text, "(" ) ) )
		{
			std::string blend;
			if ( w.size() >= 6 && Seconds( From( code, w, 5 ), line, blend ) == false )
			{
				return true;
			}
			Emit( depth, "set " + path + " " + property + " " + w[3].text + ( blend.empty() ? std::string() : " blend " + blend ), line );
			return true;
		}
		Ctx ctx;
		ctx.in = Ctx::In::Reaction;
		ctx.subject = m_kind == "item" ? "me" : "local";
		Emit( depth, "set " + path + " " + property + " = " + Expr( From( code, w, 3 ), ctx, line ), line );
		return true;
	}
	if ( verb == "call" )
	{
		if ( w.size() < 3 )
		{
			Fail( line, "call PATH METHOD [ARGUMENTS]" );
			return true;
		}
		Emit( depth, "call " + ReactionPlace( w[1].text, line ) + " " + From( code, w, 2 ), line );
		return true;
	}
	if ( verb == "shake" || verb == "flash" )
	{
		// shake S for T, flash COLOR for T
		std::string seconds;
		if ( w.size() < 4 || w[2].text != "for" )
		{
			Fail( line, verb == "shake" ? "shake S for T (S from 0 to 1)" : "flash rgba(r, g, b, a) for T" );
			return true;
		}
		if ( Seconds( From( code, w, 3 ), line, seconds ) == false )
		{
			return true;
		}
		Emit( depth, verb + " " + w[1].text + " for " + seconds, line );
		return true;
	}
	return false;
}

// predict EVENT when CONDITION [, cooldown T]: the press shown at once.
void Reader::Predict( const Node& node, const std::string& head, const Strings& parts )
{
	const int number = node.line.number;
	const std::vector<Word> w = WordsOf( head );
	if ( w.size() < 4 || w[2].text != "when" )
	{
		Fail( number, "predict EVENT when INPUT pressed [and CONDITION] [, cooldown T]" );
		return;
	}
	Ctx ctx;
	ctx.in = Ctx::In::Predict;
	Strings all = Conjuncts( From( head, w, 3 ) );
	const std::vector<Word> c = WordsOf( all[0] );
	const Input* in = c.size() == 2 ? InputOf( c[0].text ) : nullptr;
	if ( c.size() != 2 || ( c[1].text != "pressed" && c[1].text != "held" ) || ( in == nullptr && IsEngineInput( c[0].text ) == false ) )
	{
		Fail( number, "predict EVENT when INPUT pressed [and CONDITION]: the press it shows (held: again and again while it is held)" );
		return;
	}
	const std::string action = in != nullptr ? ( in->alias.empty() ? in->name : in->alias ) : c[0].text;
	all.erase( all.begin() );
	const std::string event = Whole( w[1].text, number, true );
	Emit( 0, "predict " + action + " as " + event + ( all.empty() ? std::string() : " if " + Expr( JoinAnd( all ), ctx, number ) ), number );
	for ( size_t k = 1; k < parts.size(); ++k )
	{
		const std::vector<Word> p = WordsOf( parts[k] );
		std::string seconds;
		if ( p.size() >= 2 && p[0].text == "cooldown" && Amount( From( parts[k], p, 1 ), Q::Time, ctx, number, seconds ) )
		{
			Emit( 1, "cooldown " + seconds, number );
		}
		else if ( ( p.size() >= 2 && p[0].text == "cooldown" ) == false )
		{
			Fail( number, "\"" + parts[k] + "\": after a prediction's condition: cooldown T" );
		}
	}
	if ( c[1].text == "held" )
	{
		Emit( 1, "held", number );
	}
}

// --- HUDs -----------------------------------------------------------------------------------------

void Reader::Control( const Node& node )
{
	const std::vector<Word> head = WordsOf( node.line.code );
	if ( head.size() != 2 || node.under.empty() )
	{
		Fail( node.line.number, "control PATH: a control of the HUD scene, its lines under it" );
		return;
	}
	Emit( 0, "hud " + head[1].text, node.line.number );
	Ctx ctx;
	ctx.in = Ctx::In::Hud;
	// A format's {EXPRESSION}s in the engine's spelling ({key:NAME} stays).
	auto format = [&]( const std::string& text, int line ) {
		std::string out;
		size_t from = 0;
		for ( size_t open = text.find( '{' ); open != std::string::npos; open = text.find( '{', open + 1 ) )
		{
			const size_t close = text.find( '}', open );
			if ( close == std::string::npos )
			{
				break;
			}
			const std::string inside = text.substr( open + 1, close - open - 1 );
			out += text.substr( from, open + 1 - from );
			out += BeginsWith( inside, "key:" ) ? inside : Expr( inside, ctx, line );
			from = close;
		}
		return out + text.substr( from );
	};
	for ( const Node& line : node.under )
	{
		const int at = line.line.number;
		const std::string& code = line.line.code;
		const std::vector<Word> w = WordsOf( code );
		const std::string verb = First( w );
		if ( verb == "show" )
		{
			if ( w.size() < 3 || w[1].text != "if" )
			{
				Fail( at, "show if CONDITION" );
				continue;
			}
			Emit( 1, "show if " + Expr( From( code, w, 2 ), ctx, at ), at );
			continue;
		}
		if ( verb == "text" )
		{
			// text "FORMAT" [if CONDITION] [else "FORMAT"], its else on the line under it too
			std::string all = code;
			for ( const Node& more : line.under )
			{
				all += " " + more.line.code;
			}
			const std::vector<Word> t = WordsOf( all );
			size_t ifAt = t.size(), elseAt = t.size();
			for ( size_t k = 2; k < t.size(); ++k )
			{
				ifAt = t[k].text == "if" && ifAt == t.size() ? k : ifAt;
				elseAt = t[k].text == "else" ? k : elseAt;
			}
			const bool quoted = t.size() >= 2 && BeginsWith( t[1].text, "\"" );
			// (An if with no condition after it, before its else or at the line's end, is no text line.)
			const bool noCondition = ifAt < t.size() && ( ifAt + 1 >= t.size() || ( elseAt < t.size() && elseAt <= ifAt + 1 ) );
			if ( quoted == false || noCondition || ( ifAt != 2 && ifAt != t.size() ) || ( elseAt != t.size() && ( ifAt == t.size() || elseAt + 2 != t.size() ) ) )
			{
				Fail( at, "text \"FORMAT\" [if CONDITION [else \"FORMAT\"]]" );
				continue;
			}
			if ( ifAt == t.size() )
			{
				Emit( 1, "text " + format( t[1].text, at ), at );
				continue;
			}
			const std::string condition = Expr( all.substr( t[ifAt + 1].start, ( elseAt < t.size() ? t[elseAt - 1].end : all.size() ) - t[ifAt + 1].start ), ctx, at );
			Emit( 1, "text " + format( t[1].text, at ) + " if " + condition, at );
			if ( elseAt < t.size() )
			{
				const std::vector<Word> c = WordsOf( condition );
				const bool simple = c.size() == 1 || ( c.size() == 2 && ( c[0].text == "ready" || c[0].text == "active" || c[0].text == "cooldown" || c[0].text == "uses" ) );
				Emit( 1, "text " + format( t[elseAt + 1].text, at ) + " if not " + ( simple ? condition : "(" + condition + ")" ), at );
			}
			continue;
		}
		if ( verb == "bind" )
		{
			// bind PROPERTY to EXPRESSION [if CONDITION]
			if ( w.size() < 4 || w[2].text != "to" )
			{
				Fail( at, "bind PROPERTY to EXPRESSION [if CONDITION]" );
				continue;
			}
			size_t cut = w.size();
			for ( size_t k = 3; k < w.size(); ++k )
			{
				cut = w[k].text == "if" && cut == w.size() ? k : cut;
			}
			const std::string value = code.substr( w[3].start, ( cut < w.size() ? w[cut - 1].end : code.size() ) - w[3].start );
			Emit( 1, "bind " + w[1].text + " = " + Expr( value, ctx, at ) + ( cut < w.size() ? " if " + Expr( From( code, w, cut + 1 ), ctx, at ) : std::string() ),
				  at );
			continue;
		}
		Fail( at, "a control's lines: show if CONDITION, text \"FORMAT\" [if CONDITION [else \"FORMAT\"]], bind PROPERTY to EXPRESSION" );
	}
}

// --- The sheet ------------------------------------------------------------------------------------

Source Reader::Read( const std::string& text )
{
	m_files.emplace_back();
	File& own = m_files.back();
	if ( ReadFile( text, own ) == false )
	{
		return m_out;
	}
	m_kind = own.kind;
	m_name = own.name;
	m_kindLine = own.kindLine;
	m_mod = Split( own.name, "." )[0];
	m_mods.insert( m_mod );
	// Built in: v kept between lo and hi (max is a cap, so there is no min or max).
	m_defines["clamp"] = Define{ "clamp", { "v", "lo", "hi" }, "v + (lo - v) * (v < lo) + (hi - v) * (v > hi)", 0 };
	// What it is composed of: its mod's common file, what it extends, itself.
	std::vector<const File*> order;
	if ( own.kind != "common" )
	{
		std::string path, its;
		if ( Find( "common", m_mod, path, its ) )
		{
			m_files.emplace_back();
			File& common = m_files.back();
			common.path = path;
			common.offset = kFromCommon;
			m_out.common = path;
			m_out.commonLine = own.kindLine;
			if ( ReadFile( its, common ) )
			{
				order.push_back( &common );
			}
		}
	}
	if ( own.extends.empty() == false )
	{
		std::string path, its;
		const std::string name = own.extends;
		if ( Find( own.kind, name, path, its ) == false && Find( own.kind, m_mod + "." + name, path, its ) == false )
		{
			Fail( own.kindLine, "extends " + name + ": no " + own.kind + " file of the project is named so (its line after cbsheet 2: " + own.kind + " " + name + ")" );
		}
		else
		{
			m_files.emplace_back();
			File& base = m_files.back();
			base.path = path;
			base.offset = kFromUsed;
			m_out.used = path;
			m_out.usesLine = own.kindLine;
			if ( ReadFile( its, base ) )
			{
				if ( base.extends.empty() == false )
				{
					Fail( own.kindLine, "extends " + name + ", which extends " + base.extends + ": a file extends one, which extends none" );
				}
				else if ( Split( base.name, "." )[0] != m_mod )
				{
					Fail( own.kindLine, "extends " + name + ": a file extends one of its own mod's" );
				}
				else
				{
					order.push_back( &base );
					m_extends = true;
				}
			}
		}
	}
	order.push_back( &own );
	// (Its from lines first: what a name is whole depends on the mods it names.)
	for ( const File* f : order )
	{
		for ( const Node& node : f->top )
		{
			if ( node.Verb() == "from" )
			{
				const size_t colon = node.line.code.find( ':' );
				if ( colon != std::string::npos && IsModName( Strip( node.line.code.substr( 4, colon - 4 ) ) ) )
				{
					m_mods.insert( Strip( node.line.code.substr( 4, colon - 4 ) ) );
				}
			}
		}
	}
	for ( const File* f : order )
	{
		Sections( *f );
	}
	for ( const Tuned& t : m_tuning )
	{
		m_own[t.name] = t.whole;
	}
	for ( const FieldDecl& f : m_fields )
	{
		m_own[f.name] = f.whole;
	}
	for ( const EventDecl& e : m_events )
	{
		m_own[e.name] = e.whole;
	}
	for ( const auto& [name, whole] : m_imports )
	{
		auto it = m_own.find( name );
		if ( it != m_own.end() && it->second != whole )
		{
			Fail( own.kindLine, "\"" + name + "\" is both " + it->second + " (declared) and " + whole + " (from " + Split( whole, "." )[0] + "): write one whole" );
		}
	}
	// The lowering's lines: the version, the declarations, the abilities, the reactions, the controls.
	m_out.lines.push_back( { "cbsheet 2", 1 } );
	for ( const Tuned& t : m_tuning )
	{
		m_out.lines.push_back( { "param " + t.whole + " " + t.number, t.line } );
	}
	for ( const FieldDecl& f : m_fields )
	{
		if ( f.count > 0 )
		{
			// A set: its fields, each a NetId or 0.
			for ( int k = 1; k <= f.count; ++k )
			{
				m_out.lines.push_back( { "field " + f.whole + "." + std::to_string( k ) + " int on " + f.where, f.line } );
			}
			continue;
		}
		std::string line = "field " + f.whole + " " + f.type + " on " + f.where;
		line += f.shared ? " shared" : f.privately ? " private" : "";
		line += f.start.empty() ? std::string() : " = " + f.start;
		m_out.lines.push_back( { line, f.line } );
		if ( f.holds == "body" || f.holds == "entity" )
		{
			// Where a line met what it holds, in its own frame: where a joint holds it. (The player's own:
			// not shared; a private field is not in the simulation at all.)
			for ( const char* axis : { "x", "y", "z" } )
			{
				m_out.lines.push_back( { "field " + f.whole + ".at." + axis + " float on " + f.where, f.line } );
			}
		}
	}
	for ( const EventDecl& e : m_events )
	{
		m_out.lines.push_back( { "event " + e.whole + ( e.everyone ? " everyone" : "" ), e.line } );
	}
	for ( const Input& i : m_inputs )
	{
		if ( i.key.empty() == false )
		{
			m_out.lines.push_back( { "action " + i.name + " key " + i.key, i.line } );
		}
		else if ( i.alias != "use" && IsEngineInput( i.alias ) == false && InputOf( i.alias ) == nullptr )
		{
			Fail( i.line, i.name + " = " + i.alias + ": no such input (use, jump, sprint, crouch, or one with a key)" );
		}
	}
	for ( const auto& [name, line] : m_tags )
	{
		m_out.lines.push_back( { "tag " + name, line } );
	}
	for ( const auto& [name, line] : m_statuses )
	{
		m_out.lines.push_back( { "status " + name, line } );
	}
	for ( const AbilityRef& a : m_abilities )
	{
		Ability( a );
	}
	for ( const Node* r : m_reactions )
	{
		Reaction( *r );
	}
	for ( const Node* c : m_controls )
	{
		Control( *c );
	}
	return m_out;
}

} // namespace

Source ReadVersion2( const std::string& text, Strings& errors )
{
	return Reader( errors ).Read( text );
}

const std::set<std::string>& SheetWords()
{
	return AllWords();
}

std::set<std::string> Version2Names( const std::string& text )
{
	std::set<std::string> out;
	Strings ignored;
	const Source source = ReadVersion2( text, ignored );
	for ( const Declaration& d : DeclarationsOf( source, ignored ) )
	{
		out.insert( d.name );
		const size_t dot = d.name.find( '.' );
		if ( dot != std::string::npos )
		{
			out.insert( d.name.substr( dot + 1 ) );
		}
	}
	return out;
}

} // namespace cb::sheet
