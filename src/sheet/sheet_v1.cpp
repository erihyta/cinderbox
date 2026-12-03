#include "sheet_v1.h"

#include "sheet_dump.h"
#include "sheet_text.h"
#include "sheet_tree.h"
#include "sheet_v2.h"

#include <algorithm>
#include <filesystem>

namespace cb::sheet
{

namespace
{

SheetLoader& LoaderSlot()
{
	static SheetLoader loader;
	return loader;
}

SheetLister& ListerSlot()
{
	static SheetLister lister;
	return lister;
}

} // namespace

int SheetVersion( const std::string& text )
{
	for ( const std::string& line : LinesOf( text ) )
	{
		const std::string code = CodeOf( line );
		if ( code.empty() )
		{
			continue;
		}
		const std::vector<Word> w = WordsOf( code );
		if ( w[0].text != "cbsheet" )
		{
			return 0;
		}
		return w.size() == 2 && w[1].text == "1" ? 1 : w.size() == 2 && w[1].text == "2" ? 2 : -1;
	}
	return 0;
}

std::string NotReadable( const std::string& text )
{
	bool any = false;
	for ( const std::string& line : LinesOf( text ) )
	{
		any = any || CodeOf( line ).empty() == false;
	}
	const int version = SheetVersion( text );
	return any == false || version == 1 || version == 2
			   ? std::string()
		   : version == 0 ? std::string( "a sheet of version 0 (the spelling before M285) is no longer read: a sheet's first line is cbsheet 1 or cbsheet 2" )
						  : std::string( "this game reads sheets of version 1 and 2 (cbsheet 1, cbsheet 2)" );
}

void SetSheetLoader( SheetLoader loader )
{
	LoaderSlot() = std::move( loader );
}

const SheetLoader& TheSheetLoader()
{
	return LoaderSlot();
}

void SetSheetLister( SheetLister lister )
{
	ListerSlot() = std::move( lister );
}

const SheetLister& TheSheetLister()
{
	return ListerSlot();
}

Strings SheetsInFolder( const std::string& folder )
{
	namespace fs = std::filesystem;
	Strings out;
	std::error_code error;
	const fs::path root( folder );
	for ( fs::recursive_directory_iterator it( root, fs::directory_options::skip_permission_denied, error ), end; it != end; it.increment( error ) )
	{
		const std::string name = it->path().filename().string();
		if ( it->is_directory( error ) && ( name.empty() || name[0] == '.' || name == "bin" || name == "starters" || name == "placeholder" ) )
		{
			it.disable_recursion_pending();
			continue;
		}
		if ( it->is_regular_file( error ) && it->path().extension() == ".cbsheet" )
		{
			out.push_back( "res://" + fs::relative( it->path(), root, error ).generic_string() );
		}
	}
	std::sort( out.begin(), out.end() );
	return out;
}

std::vector<Declaration> ReadDeclarations( const std::string& text, Strings& errors )
{
	const int version = SheetVersion( text );
	if ( version != 1 && version != 2 )
	{
		return {};
	}
	// With what it uses (M289): its lines said as this sheet's; a version 2 sheet's with what it
	// extends and its mod's common file.
	const Source source = version == 2 ? ReadVersion2( text, errors ) : Compose( text, errors );
	return DeclarationsOf( source, errors );
}

std::set<std::string> DeclaredNames( const std::string& text )
{
	if ( SheetVersion( text ) == 2 )
	{
		return Version2Names( text );
	}
	std::set<std::string> out;
	Strings ignored;
	for ( const Declaration& d : ReadDeclarations( text, ignored ) )
	{
		out.insert( d.name );
	}
	return out;
}

std::string Meaning( const std::string& text )
{
	Strings errors;
	const std::vector<Rule> rules = ParseRules( text, errors );
	return DumpMeaning( rules, errors );
}

bool FormatVersion1( const std::string& text, std::string& formatted, std::string& why )
{
	if ( SheetVersion( text ) != 1 )
	{
		why = "it is not a version 1 sheet: its first line is cbsheet 1";
		return false;
	}
	formatted.clear();
	bool blank = false;
	bool any = false;
	for ( const std::string& line : LinesOf( text ) )
	{
		const std::string body = Strip( line );
		if ( body.empty() )
		{
			blank = any;
			continue;
		}
		if ( blank )
		{
			formatted += "\n";
		}
		blank = false;
		any = true;
		formatted += std::string( size_t( ( Column( line ) + 3 ) / 4 ), '\t' ) + body + "\n";
	}
	if ( Meaning( formatted ) != Meaning( text ) )
	{
		why = "formatted, it would mean something else (its indentation is not in fours?)";
		return false;
	}
	return true;
}

} // namespace cb::sheet
