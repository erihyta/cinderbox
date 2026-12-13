#pragma once

// What someone means by a name they typed: the closest of the names there are. Names are a mod's and
// its own ("gun.pistol", "props.beach_ball") or a map's ("heavy_crate"); what is typed is any of it, in
// any case, with or without its signs ("Beach Ball", "pistol", "pistl", "frag grenade").

#include <algorithm>
#include <string>
#include <vector>

namespace cb::mods
{

// A name's letters and digits alone, in lower case.
inline std::string Plainly( const std::string& name )
{
	std::string out;
	for ( char c : name )
	{
		const char low = c >= 'A' && c <= 'Z' ? char( c - 'A' + 'a' ) : c;
		if ( ( low >= 'a' && low <= 'z' ) || ( low >= '0' && low <= '9' ) )
		{
			out += low;
		}
	}
	return out;
}

// Without its mod: "gun.pistol" is "pistol".
inline std::string OwnName( const std::string& name )
{
	const size_t dot = name.rfind( '.' );
	return dot == std::string::npos ? name : name.substr( dot + 1 );
}

// How many letters to add, drop or change to make one the other.
inline int LettersApart( const std::string& a, const std::string& b )
{
	std::vector<int> row( b.size() + 1 );
	for ( size_t j = 0; j < row.size(); ++j )
	{
		row[j] = int( j );
	}
	for ( size_t i = 1; i <= a.size(); ++i )
	{
		int before = row[0];
		row[0] = int( i );
		for ( size_t j = 1; j <= b.size(); ++j )
		{
			const int was = row[j];
			row[j] = std::min( { row[j] + 1, row[j - 1] + 1, before + ( a[i - 1] == b[j - 1] ? 0 : 1 ) } );
			before = was;
		}
	}
	return row[b.size()];
}

// How far `name` is from what was typed (0: that is it; the less the closer); -1: not it at all.
inline int HowFar( const std::string& typed, const std::string& name )
{
	const std::string said = Plainly( typed );
	const std::string own = Plainly( OwnName( name ) );
	const std::string whole = Plainly( name );
	if ( said.empty() )
	{
		return -1;
	}
	if ( said == own || said == whole )
	{
		return 0;
	}
	// A word of it ("ball": beach_ball, before balloon), its mod's too ("frag": frag.grenade); then the
	// start of it, or of a word of it.
	bool begins = false;
	for ( size_t from = 0; from < name.size(); )
	{
		const size_t to = std::min( name.find_first_of( "._-", from ), name.size() );
		if ( Plainly( name.substr( from, to - from ) ) == said )
		{
			return 1;
		}
		begins = begins || Plainly( name.substr( from ) ).rfind( said, 0 ) == 0;
		from = to + 1;
	}
	if ( own.rfind( said, 0 ) == 0 )
	{
		return 2;
	}
	if ( begins )
	{
		return 3;
	}
	if ( said.size() >= 3 && whole.find( said ) != std::string::npos )
	{
		return 4;
	}
	// Misspelled: a letter in three, at most.
	const int apart = std::min( LettersApart( said, own ), LettersApart( said, whole ) );
	return apart <= std::max( 1, int( said.size() ) / 3 ) && apart < int( said.size() ) ? 4 + apart : -1;
}

// The closest of `names` to what was typed: the shortest of the equally close, then the first by the
// alphabet, so the same words always mean the same thing. -1: none is close.
inline int ClosestName( const std::string& typed, const std::vector<std::string>& names )
{
	int best = -1, bestFar = 0;
	for ( size_t i = 0; i < names.size(); ++i )
	{
		const int far = HowFar( typed, names[i] );
		if ( far < 0 )
		{
			continue;
		}
		const std::string own = OwnName( names[i] );
		const std::string had = best >= 0 ? OwnName( names[size_t( best )] ) : std::string();
		if ( best < 0 || far < bestFar || ( far == bestFar && ( own.size() < had.size() || ( own.size() == had.size() && names[i] < names[size_t( best )] ) ) ) )
		{
			best = int( i );
			bestFar = far;
		}
	}
	return best;
}

} // namespace cb::mods
