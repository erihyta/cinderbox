#include "protocol.h"

#include "map.h"

#include "miniz.h"

#include <algorithm>
#include <cmath>

namespace cb::net
{

namespace
{

constexpr uint32_t kMaxBlobBytes = 64u * 1024u * 1024u;
static_assert( kMapByteLimit <= kMaxBlobBytes );
constexpr int kDeflateLevel = 1; // (a joining game waits for the link, not for this: the fastest)
constexpr size_t kMaxReasonLength = 256;

// Per-player field mask inside a frame.
enum InputField : uint16_t
{
	FieldMoveRight = 1 << 0,
	FieldMoveForward = 1 << 1,
	FieldYaw = 1 << 2,		// absolute, u16
	FieldYawDelta = 1 << 3, // relative, i8
	FieldButtons = 1 << 4,
	FieldView = 1 << 5,
	FieldPitch = 1 << 6,
	FieldActions = 1 << 7,
	FieldIntent = 1 << 8, // intent, intentA, intentB, intentSeq
	FieldPitchDelta = 1 << 9, // relative, i8 (a mouse moves both angles a little every tick)
	FieldSlotKeys = 1 << 10,  // u16
	FieldSeenBack = 1 << 11,  // u8
	FieldWheel = 1 << 12,	  // i8
	FieldPointer = 1 << 13,	  // i16, i16 (its own each tick: no delta)
	FieldAll = 0x3FFF,
};

// Which members of a command follow its type byte. Anything left out is zero, so most commands
// cost a handful of bytes.
enum CommandField : uint8_t
{
	CmdMode = 1 << 0,
	CmdIndex = 1 << 1,
	CmdTarget = 1 << 2,
	CmdOther = 1 << 3,
	CmdValue = 1 << 4,
	CmdA = 1 << 5,
	CmdB = 1 << 6,
	CmdC = 1 << 7,
};

bool IsZero( const Float3& f )
{
	return f.x == 0.0f && f.y == 0.0f && f.z == 0.0f && std::signbit( f.x ) == false && std::signbit( f.y ) == false &&
		   std::signbit( f.z ) == false;
}

void WriteCommand( ByteWriter& w, const SimCommand& c )
{
	uint8_t fields = 0;
	fields |= c.mode != 0 ? CmdMode : 0;
	fields |= c.index != 0 ? CmdIndex : 0;
	fields |= c.target != 0 ? CmdTarget : 0;
	fields |= c.other != 0 ? CmdOther : 0;
	fields |= c.value != 0 ? CmdValue : 0;
	fields |= IsZero( c.a ) ? 0 : CmdA;
	fields |= IsZero( c.b ) ? 0 : CmdB;
	fields |= IsZero( c.c ) ? 0 : CmdC;
	w.Write( uint8_t( c.type ) );
	w.Write( fields );
	if ( fields & CmdMode )
		w.Write( c.mode );
	if ( fields & CmdIndex )
		w.Write( c.index );
	if ( fields & CmdTarget )
		w.Write( c.target );
	if ( fields & CmdOther )
		w.Write( c.other );
	if ( fields & CmdValue )
		w.Write( c.value );
	if ( fields & CmdA )
		w.Write( c.a );
	if ( fields & CmdB )
		w.Write( c.b );
	if ( fields & CmdC )
		w.Write( c.c );
}

bool ReadCommand( ByteReader& r, SimCommand& c )
{
	c = SimCommand{};
	uint8_t type = r.Read<uint8_t>();
	uint8_t fields = r.Read<uint8_t>();
	if ( r.Ok() == false || type == 0 || type > kLastCommandType )
	{
		return false;
	}
	c.type = CommandType( type );
	if ( fields & CmdMode )
		c.mode = r.Read<uint8_t>();
	if ( fields & CmdIndex )
		c.index = r.Read<uint16_t>();
	if ( fields & CmdTarget )
		c.target = r.Read<uint32_t>();
	if ( fields & CmdOther )
		c.other = r.Read<uint32_t>();
	if ( fields & CmdValue )
		c.value = r.Read<int32_t>();
	if ( fields & CmdA )
		c.a = r.Read<Float3>();
	if ( fields & CmdB )
		c.b = r.Read<Float3>();
	if ( fields & CmdC )
		c.c = r.Read<Float3>();
	return r.Ok();
}

void Begin( std::vector<uint8_t>& out, MsgType type )
{
	out.clear();
	out.push_back( uint8_t( type ) );
}

void WriteConfig( ByteWriter& w, const SimConfig& c )
{
	w.Write( c.tickRate );
	w.Write( c.subSteps );
	w.Write( c.seed );
	w.Write( c.spawnLifetimeSeconds );
	w.Write( c.spawnsPerPlayer );
	w.Write( c.spawnsGlobal );
	w.Write( c.killY );
	w.Write( c.physicsArenaMB );
	for ( float value : c.move.values )
	{
		w.Write( value );
	}
	w.Write( c.slots );
	w.Write( c.slotHand );
	w.Write( c.fields );
	w.Write( c.globalFields );
	w.Write( c.motions );
	w.Write( c.layers );
	w.Write( c.compensation );
}

bool ReadConfig( ByteReader& r, SimConfig& c )
{
	c.tickRate = r.Read<uint32_t>();
	c.subSteps = r.Read<uint32_t>();
	c.seed = r.Read<uint64_t>();
	c.spawnLifetimeSeconds = r.Read<uint32_t>();
	c.spawnsPerPlayer = r.Read<uint32_t>();
	c.spawnsGlobal = r.Read<uint32_t>();
	c.killY = r.Read<float>();
	c.physicsArenaMB = r.Read<uint32_t>();
	for ( float& value : c.move.values )
	{
		value = r.Read<float>();
	}
	c.slots = r.Read<uint8_t>();
	c.slotHand = r.Read<uint8_t>();
	c.fields = r.Read<uint16_t>();
	c.globalFields = r.Read<uint16_t>();
	c.motions = r.Read<uint16_t>();
	c.layers = r.Read<uint8_t>();
	c.compensation = r.Read<uint8_t>();
	return r.Ok() && c.slots <= kMaxSlots && ValidMoveParams( c.move ) && c.tickRate >= 10 && c.tickRate <= 240 && c.subSteps >= 1 && c.subSteps <= 16 && c.physicsArenaMB >= 8 &&
		   c.physicsArenaMB <= 4096;
}

// A blob deflated, its size first. (What a joining game is sent goes over the reliable channel, where
// a link with some loss carries a few hundred KB a second: a world of 1.2 MB took longer to arrive than
// the server keeps the frames that follow it. Deflated it is a tenth of that.)
void WriteDeflated( ByteWriter& w, const std::vector<uint8_t>& blob )
{
	std::vector<uint8_t> packed;
	if ( blob.empty() == false )
	{
		packed.resize( size_t( mz_compressBound( mz_ulong( blob.size() ) ) ) );
		mz_ulong size = mz_ulong( packed.size() );
		if ( mz_compress2( packed.data(), &size, blob.data(), mz_ulong( blob.size() ), kDeflateLevel ) != MZ_OK )
		{
			size = 0; // (no memory for it: the game cannot read it, and says so)
		}
		packed.resize( size );
	}
	w.Write( uint32_t( blob.size() ) );
	w.WriteBlob( packed ); // (nothing of an empty one: a server without mods has no schema)
}

// Nothing of it is trusted: its size is bounded before anything is made, and the bytes inflate to
// exactly that or it is refused.
bool ReadDeflated( ByteReader& r, std::vector<uint8_t>& out )
{
	const uint32_t size = r.Read<uint32_t>();
	const uint32_t packed = r.Read<uint32_t>();
	out.clear();
	if ( size == 0 )
	{
		return r.Ok() && packed == 0;
	}
	// (Deflate makes nothing smaller than a thousandth: a small packet cannot ask for a large world.)
	const uint8_t* p = size <= kMaxBlobBytes && packed <= kMaxBlobBytes && size / 1100 <= packed ? r.Take( packed ) : nullptr;
	if ( p == nullptr || r.Ok() == false )
	{
		return false;
	}
	out.resize( size );
	mz_ulong got = size;
	return mz_uncompress( out.data(), &got, p, packed ) == MZ_OK && got == size;
}

void WriteInputs( ByteWriter& w, const InputArray& inputs )
{
	w.WriteBytes( inputs.data(), sizeof( PlayerInput ) * inputs.size() );
}

bool ReadInputs( ByteReader& r, InputArray& inputs )
{
	const uint8_t* p = r.Take( sizeof( PlayerInput ) * inputs.size() );
	if ( p == nullptr )
	{
		return false;
	}
	std::memcpy( inputs.data(), p, sizeof( PlayerInput ) * inputs.size() );
	return true;
}

} // namespace

std::optional<MsgType> ReadType( ByteReader& r )
{
	uint8_t t = r.Read<uint8_t>();
	if ( r.Ok() == false || t < uint8_t( MsgType::Hello ) || t > uint8_t( MsgType::ResultPatch ) )
	{
		return std::nullopt;
	}
	return MsgType( t );
}

void WriteShortString( ByteWriter& w, const std::string& s, size_t limit )
{
	size_t n = std::min( s.size(), limit );
	w.Write( uint8_t( n ) );
	w.WriteBytes( s.data(), n );
}

bool ReadShortString( ByteReader& r, std::string& s, size_t limit )
{
	uint8_t n = r.Read<uint8_t>();
	const uint8_t* p = r.Ok() && n <= limit ? r.Take( n ) : nullptr;
	if ( p == nullptr )
	{
		return false;
	}
	s.assign( reinterpret_cast<const char*>( p ), n );
	return true;
}

void Encode( const MsgHello& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Hello );
	ByteWriter w( out );
	w.Write( m.version );
	w.Write( m.fingerprint );
	w.Write( m.reconnectToken );
	w.Write( m.mapHash );
	WriteShortString( w, m.name, kMaxPlayerName );
}

void Encode( const MsgMap& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Map );
	ByteWriter w( out );
	w.Write( m.hash );
	WriteShortString( w, m.package.mod, 64 );
	WriteShortString( w, m.package.sha256, 64 );
	WriteShortString( w, m.packagedMap, kMapNameLimit );
	WriteDeflated( w, m.map );
}

bool Decode( ByteReader& r, MsgMap& m )
{
	m.hash = r.Read<uint64_t>();
	if ( ReadShortString( r, m.package.mod, 64 ) == false || ReadShortString( r, m.package.sha256, 64 ) == false ||
		 ReadShortString( r, m.packagedMap, kMapNameLimit ) == false || ReadDeflated( r, m.map ) == false )
	{
		return false;
	}
	// (They name a file of the game's: a mod's name is a folder's.)
	const bool plain = std::all_of( m.package.mod.begin(), m.package.mod.end(), []( char c ) { return ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || c == '_'; } );
	return r.Ok() && plain && ( m.package.mod.empty() || IsSha256( m.package.sha256 ) );
}

void Encode( const MsgHaveMap& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::HaveMap );
	ByteWriter w( out );
	w.Write( m.hash );
}

bool Decode( ByteReader& r, MsgHaveMap& m )
{
	m.hash = r.Read<uint64_t>();
	return r.Ok();
}

bool Decode( ByteReader& r, MsgHello& m )
{
	m.version = r.Read<uint32_t>();
	m.fingerprint = r.Read<uint64_t>();
	m.reconnectToken = r.Read<uint64_t>();
	if ( r.Ok() && m.version != kProtocolVersion )
	{
		return true; // an older client: let the server reject it by version
	}
	m.mapHash = r.Read<uint64_t>();
	return ReadShortString( r, m.name, kMaxPlayerName ) && r.Ok();
}

void Encode( const MsgPlayerNames& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::PlayerNames );
	ByteWriter w( out );
	size_t n = std::min<size_t>( m.names.size(), kMaxPlayers );
	w.Write( uint8_t( m.whole ? 1 : 0 ) );
	w.Write( uint16_t( n ) ); // (two bytes since M252's review: one lost every name past 255)
	for ( size_t i = 0; i < n; ++i )
	{
		w.Write( m.names[i].first );
		WriteShortString( w, m.names[i].second, kMaxPlayerName );
	}
}

void Encode( const MsgPackages& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Packages );
	ByteWriter w( out );
	size_t n = std::min<size_t>( m.packages.size(), kMaxPackages );
	w.Write( uint8_t( n ) );
	for ( size_t i = 0; i < n; ++i )
	{
		WriteShortString( w, m.packages[i].mod, 64 );
		WriteShortString( w, m.packages[i].sha256, 64 );
	}
}

bool Decode( ByteReader& r, MsgPackages& m )
{
	uint8_t n = r.Read<uint8_t>();
	if ( r.Ok() == false || n > kMaxPackages )
	{
		return false;
	}
	m.packages.clear();
	for ( uint8_t i = 0; i < n; ++i )
	{
		ModPackage item;
		if ( ReadShortString( r, item.mod, 64 ) == false || ReadShortString( r, item.sha256, 64 ) == false || IsSha256( item.sha256 ) == false )
		{
			return false;
		}
		m.packages.push_back( item );
	}
	return r.Ok();
}

void Encode( const MsgPrivateFields& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::PrivateFields );
	ByteWriter w( out );
	const BoardValues& values = m.values.values;
	size_t count = std::min( values.size(), size_t( kFieldLimit ) );
	uint16_t n = 0;
	for ( size_t slot = 0; slot < count; ++slot )
	{
		n += values[slot] != 0 ? 1 : 0;
	}
	w.Write( n );
	for ( size_t slot = 0; slot < count; ++slot )
	{
		if ( values[slot] != 0 )
		{
			w.Write( uint16_t( slot ) );
			w.Write( values[slot] );
		}
	}
}

bool Decode( ByteReader& r, MsgPrivateFields& m )
{
	m.values = Blackboard{};
	uint16_t n = r.Read<uint16_t>();
	if ( r.Ok() == false )
	{
		return false;
	}
	for ( uint16_t i = 0; i < n; ++i )
	{
		uint16_t slot = r.Read<uint16_t>();
		int32_t value = r.Read<int32_t>();
		if ( r.Ok() == false || slot >= kFieldLimit )
		{
			return false;
		}
		m.values.values[slot] = value;
	}
	return r.Ok();
}

bool Decode( ByteReader& r, MsgPlayerNames& m )
{
	const uint8_t whole = r.Read<uint8_t>();
	const uint16_t n = r.Read<uint16_t>();
	if ( r.Ok() == false || n > kMaxPlayers || whole > 1 )
	{
		return false;
	}
	m.whole = whole != 0;
	m.names.clear();
	for ( uint16_t i = 0; i < n; ++i )
	{
		PlayerSlot slot = r.Read<PlayerSlot>();
		std::string name;
		if ( ReadShortString( r, name, kMaxPlayerName ) == false || slot >= kMaxPlayers )
		{
			return false;
		}
		m.names.push_back( { slot, std::move( name ) } );
	}
	return true;
}

void Encode( const MsgRows& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Rows );
	ByteWriter w( out );
	WriteShortString( w, m.list, kMaxRowName );
	const size_t rows = std::min( m.rows.size(), kMaxRows );
	w.Write( uint8_t( rows ) );
	for ( size_t i = 0; i < rows; ++i )
	{
		const size_t fields = std::min( m.rows[i].size(), kMaxRowFields );
		w.Write( uint8_t( fields ) );
		for ( size_t k = 0; k < fields; ++k )
		{
			WriteShortString( w, m.rows[i][k].first, kMaxRowName );
			WriteShortString( w, m.rows[i][k].second, kMaxText );
		}
	}
}

bool Decode( ByteReader& r, MsgRows& m )
{
	if ( ReadShortString( r, m.list, kMaxRowName ) == false )
	{
		return false;
	}
	const uint8_t rows = r.Read<uint8_t>();
	if ( r.Ok() == false || rows > kMaxRows )
	{
		return false;
	}
	m.rows.assign( rows, {} );
	for ( uint8_t i = 0; i < rows; ++i )
	{
		const uint8_t fields = r.Read<uint8_t>();
		if ( r.Ok() == false || fields > kMaxRowFields )
		{
			return false;
		}
		for ( uint8_t k = 0; k < fields; ++k )
		{
			std::string name, value;
			if ( ReadShortString( r, name, kMaxRowName ) == false || ReadShortString( r, value, kMaxText ) == false )
			{
				return false;
			}
			m.rows[i].push_back( { std::move( name ), std::move( value ) } );
		}
	}
	return r.Ok();
}

void Encode( const MsgText& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Text );
	ByteWriter w( out );
	WriteShortString( w, m.channel, kMaxTextChannel );
	w.Write( m.from );
	WriteShortString( w, m.text, kMaxText );
}

bool Decode( ByteReader& r, MsgText& m )
{
	if ( ReadShortString( r, m.channel, kMaxTextChannel ) == false )
	{
		return false;
	}
	m.from = r.Read<PlayerSlot>();
	return ReadShortString( r, m.text, kMaxText ) && r.Ok();
}

void Encode( const MsgInfoRequest& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::InfoRequest );
	ByteWriter w( out );
	w.Write( m.version );
}

bool Decode( ByteReader& r, MsgInfoRequest& m )
{
	m.version = r.Read<uint32_t>();
	return r.Ok();
}

void Encode( const MsgInfo& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Info );
	ByteWriter w( out );
	w.Write( m.version );
	w.Write( m.fingerprint );
	WriteShortString( w, m.map, 64 );
	w.Write( m.players );
	w.Write( m.maxPlayers );
	size_t n = std::min<size_t>( m.packages.size(), kMaxPackages );
	w.Write( uint8_t( n ) );
	for ( size_t i = 0; i < n; ++i )
	{
		WriteShortString( w, m.packages[i].mod, 64 );
		WriteShortString( w, m.packages[i].sha256, 64 );
	}
	w.Write( uint8_t( m.model ) );
}

const char* ToString( NetModel model )
{
	return model == NetModel::Hybrid ? "hybrid" : "inputs";
}

bool Decode( ByteReader& r, MsgInfo& m )
{
	m.version = r.Read<uint32_t>();
	if ( r.Ok() == false || m.version != kProtocolVersion )
	{
		return false;
	}
	m.fingerprint = r.Read<uint64_t>();
	if ( ReadShortString( r, m.map, 64 ) == false )
	{
		return false;
	}
	m.players = r.Read<uint16_t>();
	m.maxPlayers = r.Read<uint16_t>();
	uint8_t n = r.Read<uint8_t>();
	if ( r.Ok() == false || n > kMaxPackages )
	{
		return false;
	}
	m.packages.clear();
	for ( uint8_t i = 0; i < n; ++i )
	{
		ModPackage item;
		if ( ReadShortString( r, item.mod, 64 ) == false || ReadShortString( r, item.sha256, 64 ) == false || IsSha256( item.sha256 ) == false )
		{
			return false;
		}
		m.packages.push_back( item );
	}
	const uint8_t model = r.Read<uint8_t>();
	m.model = NetModel( model );
	return r.Ok() && model <= uint8_t( NetModel::Hybrid );
}

std::string SanitizeText( const std::string& text, size_t limit )
{
	std::string out;
	for ( unsigned char c : text )
	{
		// Printable ASCII and UTF-8 continuation/lead bytes; no control characters.
		if ( c >= 0x20 && c != 0x7F )
		{
			out += char( c );
		}
	}
	size_t a = out.find_first_not_of( ' ' );
	size_t b = out.find_last_not_of( ' ' );
	out = a == std::string::npos ? std::string() : out.substr( a, b - a + 1 );
	if ( out.size() > limit )
	{
		// Cut on a character boundary, not inside a UTF-8 sequence.
		size_t cut = limit;
		while ( cut > 0 && ( uint8_t( out[cut] ) & 0xC0 ) == 0x80 )
		{
			--cut;
		}
		out.resize( cut );
	}
	return out;
}

std::string SanitizeName( const std::string& name, PlayerSlot slot )
{
	std::string out;
	for ( unsigned char c : name )
	{
		// Printable ASCII and UTF-8 continuation/lead bytes; no control characters.
		if ( c >= 0x20 && c != 0x7F )
		{
			out += char( c );
		}
	}
	size_t a = out.find_first_not_of( ' ' );
	size_t b = out.find_last_not_of( ' ' );
	out = a == std::string::npos ? std::string() : out.substr( a, b - a + 1 );
	if ( out.size() > kMaxPlayerName )
	{
		// Cut on a character boundary, not inside a UTF-8 sequence.
		size_t cut = kMaxPlayerName;
		while ( cut > 0 && ( uint8_t( out[cut] ) & 0xC0 ) == 0x80 )
		{
			--cut;
		}
		out.resize( cut );
	}
	if ( out.empty() )
	{
		out = "Player " + std::to_string( int( slot ) + 1 );
	}
	return out;
}

static void WriteResults( ByteWriter& w, const std::vector<IntegerResult>& rows )
{
	w.Write( uint16_t( rows.size() ) );
	for ( const auto& row : rows )
	{
		w.Write( row.player );
		w.Write( row.field );
		if ( row.player != kNoPlayer )
		{
			w.Write( row.generation );
			w.Write( row.body );
		}
		w.Write( row.value );
	}
}

static bool ReadResults( ByteReader& r, std::vector<IntegerResult>& rows, bool baseline, size_t limit = kMaxIntegerResults )
{
	const auto count = r.Read<uint16_t>();
	if ( count == 0 || count > limit )
	{
		return false;
	}
	rows.reserve( count );
	for ( unsigned i = 0; i < count; ++i )
	{
		IntegerResult row;
		row.player = r.Read<PlayerSlot>();
		row.field = r.Read<uint16_t>();
		if ( row.player != kNoPlayer )
		{
			row.generation = r.Read<uint32_t>();
			row.body = r.Read<uint32_t>();
		}
		row.value = r.Read<int32_t>();
		if ( !r.Ok() || row.player > kNoPlayer || ( row.player != kNoPlayer && !row.generation ) ||
			 ( row.Removed() && ( baseline || row.value != 0 ) ) || ( i && row.Id() <= rows.back().Id() ) )
		{
			return false;
		}
		rows.push_back( row );
	}
	return true;
}

void Encode( const MsgWelcome& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Welcome );
	ByteWriter w( out );
	w.Write( m.version );
	w.Write( m.fingerprint );
	WriteConfig( w, m.config );
	w.Write( m.slot );
	w.Write( m.reconnectToken );
	w.Write( m.snapshotTick );
	WriteInputs( w, m.baseInputs );
	w.Write( m.mapHash );
	WriteDeflated( w, m.image );
	WriteDeflated( w, m.schema );
	// The high bit of the welcome model advertises selective repair.
	w.Write( uint8_t( uint8_t( m.model ) | ( m.selectiveRepair ? 0x80 : 0 ) ) );
	w.Write( m.stateEvery );
	if ( !m.results.empty() )
	{
		WriteResults( w, m.results );
	}
}

bool Decode( ByteReader& r, MsgWelcome& m )
{
	m.version = r.Read<uint32_t>();
	m.fingerprint = r.Read<uint64_t>();
	if ( ReadConfig( r, m.config ) == false )
	{
		return false;
	}
	m.slot = r.Read<PlayerSlot>();
	m.reconnectToken = r.Read<uint64_t>();
	m.snapshotTick = r.Read<uint32_t>();
	if ( ReadInputs( r, m.baseInputs ) == false )
	{
		return false;
	}
	m.mapHash = r.Read<uint64_t>();
	if ( ReadDeflated( r, m.image ) == false || ReadDeflated( r, m.schema ) == false )
	{
		return false;
	}
	const uint8_t flags = r.Read<uint8_t>();
	const uint8_t model = flags & 0x7f;
	m.selectiveRepair = ( flags & 0x80 ) != 0;
	m.stateEvery = r.Read<uint8_t>();
	m.results.clear();
	if ( !r.AtEnd() && ( !ReadResults( r, m.results, true ) || !r.AtEnd() ) )
	{
		return false;
	}
	m.model = NetModel( model );
	return r.Ok() && model <= uint8_t( NetModel::Hybrid ) && m.stateEvery > 0 && m.slot < kMaxPlayers;
}

void Encode( const MsgReject& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Reject );
	ByteWriter w( out );
	size_t n = std::min( m.reason.size(), kMaxReasonLength );
	w.Write( uint16_t( n ) );
	w.WriteBytes( m.reason.data(), n );
}

bool Decode( ByteReader& r, MsgReject& m )
{
	uint16_t n = r.Read<uint16_t>();
	if ( n > kMaxReasonLength )
	{
		return false;
	}
	const uint8_t* p = r.Take( n );
	if ( p == nullptr )
	{
		return false;
	}
	m.reason.assign( reinterpret_cast<const char*>( p ), n );
	return true;
}

void Encode( const MsgChecksum& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Checksum );
	ByteWriter w( out );
	w.Write( m.tick );
	w.Write( m.hash );
}

bool Decode( ByteReader& r, MsgChecksum& m )
{
	m.tick = r.Read<uint32_t>();
	m.hash = r.Read<uint64_t>();
	return r.Ok();
}

void Encode( const MsgResultRequest& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::ResultRequest );
	ByteWriter w( out );
	w.Write( m.checkpoint );
	if ( m.hints.count )
	{
		w.Write( m.hints.count );
		w.Write( m.hints.digest );
		for ( size_t i = 0; i < m.hints.Size(); ++i )
		{
			w.Write( m.hints.groups[i].sum );
			w.Write( m.hints.groups[i].weighted );
		}
	}
}

bool Decode( ByteReader& r, MsgResultRequest& m )
{
	m.checkpoint = r.Read<uint32_t>();
	m.hints = {};
	if ( !r.Ok() || !m.checkpoint || r.AtEnd() )
	{
		return r.Ok() && m.checkpoint != 0;
	}
	m.hints.count = r.Read<uint16_t>();
	m.hints.digest = r.Read<uint64_t>();
	if ( !m.hints.count || m.hints.count > kMaxIntegerResults || !m.hints.digest )
	{
		return false;
	}
	for ( size_t i = 0; i < m.hints.Size(); ++i )
	{
		m.hints.groups[i].sum = r.Read<int64_t>();
		m.hints.groups[i].weighted = r.Read<int64_t>();
	}
	return r.Ok() && r.AtEnd();
}

void Encode( const MsgResultPatch& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::ResultPatch );
	ByteWriter w( out );
	w.Write( m.checkpoint );
	WriteResults( w, m.rows );
}

bool Decode( ByteReader& r, MsgResultPatch& m )
{
	m.checkpoint = r.Read<uint32_t>();
	m.rows.clear();
	return m.checkpoint && ReadResults( r, m.rows, true, ResultHints::kMaxGroups ) && r.AtEnd();
}

void Encode( const MsgResultBaseline& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::ResultBaseline );
	ByteWriter w( out );
	w.Write( m.checkpoint );
	w.Write( m.tick );
	w.Write( m.digest );
	if ( !m.rows.empty() )
	{
		WriteResults( w, m.rows );
	}
}

bool Decode( ByteReader& r, MsgResultBaseline& m )
{
	m.checkpoint = r.Read<uint32_t>();
	m.tick = r.Read<uint32_t>();
	m.digest = r.Read<uint64_t>();
	m.rows.clear();
	return r.Ok() && m.checkpoint != 0 && m.tick >= m.checkpoint && m.digest != 0 &&
		   ( r.AtEnd() || ( ReadResults( r, m.rows, true ) && r.AtEnd() ) );
}

void Encode( const MsgResyncRequest& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::ResyncRequest );
	ByteWriter w( out );
	w.Write( m.tick );
}

bool Decode( ByteReader& r, MsgResyncRequest& m )
{
	m.tick = r.Read<uint32_t>();
	return r.Ok();
}

namespace
{
// An input as a packet carries it: what is always there, then as many bytes of its actions as
// are in use (most have none, or a byte).
// One input against the one before it: a mask of the fields that changed (0: none), then those
// fields; small camera turns as one-byte differences. What frames carry for each player, and what
// an input packet carries for each tick after its first.
void WriteInputDelta( ByteWriter& w, const PlayerInput& now, const PlayerInput& before )
{
	int yawDelta = int16_t( uint16_t( now.cameraYaw - before.cameraYaw ) );
	int pitchDelta = int( now.cameraPitch ) - int( before.cameraPitch );
	uint16_t fields = 0;
	fields |= now.moveRight != before.moveRight ? FieldMoveRight : 0;
	fields |= now.moveForward != before.moveForward ? FieldMoveForward : 0;
	if ( now.cameraYaw != before.cameraYaw )
	{
		fields |= ( yawDelta >= -128 && yawDelta <= 127 ) ? FieldYawDelta : FieldYaw;
	}
	fields |= now.buttons != before.buttons ? FieldButtons : 0;
	fields |= now.view != before.view ? FieldView : 0;
	if ( now.cameraPitch != before.cameraPitch )
	{
		fields |= ( pitchDelta >= -128 && pitchDelta <= 127 ) ? FieldPitchDelta : FieldPitch;
	}
	fields |= now.actions != before.actions ? FieldActions : 0;
	fields |= now.slotKeys != before.slotKeys ? FieldSlotKeys : 0;
	fields |= now.seenBack != before.seenBack ? FieldSeenBack : 0;
	fields |= now.wheel != before.wheel ? FieldWheel : 0;
	fields |= now.pointerX != before.pointerX || now.pointerY != before.pointerY ? FieldPointer : 0;
	fields |= now.intent != before.intent || now.intentA != before.intentA || now.intentB != before.intentB || now.intentSeq != before.intentSeq
				  ? FieldIntent
				  : 0;

	w.Write( fields );
	if ( fields & FieldMoveRight )
		w.Write( now.moveRight );
	if ( fields & FieldMoveForward )
		w.Write( now.moveForward );
	if ( fields & FieldYaw )
		w.Write( now.cameraYaw );
	if ( fields & FieldYawDelta )
		w.Write( int8_t( yawDelta ) );
	if ( fields & FieldButtons )
		w.Write( now.buttons );
	if ( fields & FieldView )
		w.Write( now.view );
	if ( fields & FieldPitch )
		w.Write( now.cameraPitch );
	if ( fields & FieldPitchDelta )
		w.Write( int8_t( pitchDelta ) );
	if ( fields & FieldActions )
	{
		// As many bytes as are in use, and how many.
		int bytes = ActionByteCount( now.actions );
		w.Write( uint8_t( bytes ) );
		w.WriteBytes( reinterpret_cast<const uint8_t*>( &now.actions ), size_t( bytes ) );
	}
	if ( fields & FieldIntent )
	{
		w.Write( now.intent );
		w.Write( now.intentA );
		w.Write( now.intentB );
		w.Write( now.intentSeq );
	}
	if ( fields & FieldSlotKeys )
		w.Write( now.slotKeys );
	if ( fields & FieldSeenBack )
		w.Write( now.seenBack );
	if ( fields & FieldWheel )
		w.Write( now.wheel );
	if ( fields & FieldPointer )
	{
		w.Write( now.pointerX );
		w.Write( now.pointerY );
	}
}

// `in` holds the input before, and becomes the one read. `some`: an empty mask is not allowed (a
// frame names only the players that changed).
bool ReadInputDelta( ByteReader& r, PlayerInput& in, bool some )
{
	uint16_t fields = r.Read<uint16_t>();
	if ( ( some && fields == 0 ) || ( fields & ~FieldAll ) != 0 || ( ( fields & FieldYaw ) && ( fields & FieldYawDelta ) ) ||
		 ( ( fields & FieldPitch ) && ( fields & FieldPitchDelta ) ) )
	{
		return false;
	}
	if ( fields & FieldMoveRight )
		in.moveRight = r.Read<int8_t>();
	if ( fields & FieldMoveForward )
		in.moveForward = r.Read<int8_t>();
	if ( fields & FieldYaw )
		in.cameraYaw = r.Read<uint16_t>();
	if ( fields & FieldYawDelta )
		in.cameraYaw = uint16_t( in.cameraYaw + uint16_t( int16_t( r.Read<int8_t>() ) ) );
	if ( fields & FieldButtons )
		in.buttons = r.Read<uint8_t>();
	if ( fields & FieldView )
		in.view = r.Read<uint8_t>();
	if ( fields & FieldPitch )
		in.cameraPitch = r.Read<int16_t>();
	if ( fields & FieldPitchDelta )
		in.cameraPitch = int16_t( int( in.cameraPitch ) + int( r.Read<int8_t>() ) );
	if ( fields & FieldActions )
	{
		uint8_t bytes = r.Read<uint8_t>();
		const uint8_t* taken = r.Ok() && bytes <= sizeof( ActionBits ) ? r.Take( bytes ) : nullptr;
		if ( taken == nullptr )
		{
			return false;
		}
		in.actions = 0;
		std::memcpy( &in.actions, taken, bytes );
	}
	if ( fields & FieldIntent )
	{
		in.intent = r.Read<uint8_t>();
		in.intentA = r.Read<uint8_t>();
		in.intentB = r.Read<uint8_t>();
		in.intentSeq = r.Read<uint8_t>();
		if ( KnownIntent( in.intent ) == false )
		{
			return false;
		}
	}
	if ( fields & FieldSlotKeys )
		in.slotKeys = r.Read<uint16_t>();
	if ( fields & FieldSeenBack )
		in.seenBack = r.Read<uint8_t>();
	if ( fields & FieldWheel )
		in.wheel = r.Read<int8_t>();
	if ( fields & FieldPointer )
	{
		in.pointerX = r.Read<int16_t>();
		in.pointerY = r.Read<int16_t>();
	}
	return r.Ok();
}

void WriteInput( ByteWriter& w, const PlayerInput& in )
{
	w.Write( in.moveRight );
	w.Write( in.moveForward );
	w.Write( in.cameraYaw );
	w.Write( in.cameraPitch );
	w.Write( in.buttons );
	w.Write( in.view );
	w.Write( in.intent );
	w.Write( in.intentA );
	w.Write( in.intentB );
	w.Write( in.intentSeq );
	w.Write( in.slotKeys );
	w.Write( in.seenBack ); // (M261: a packet's first input went without it, and read 0)
	w.Write( in.wheel );
	w.Write( in.pointerX );
	w.Write( in.pointerY );
	int bytes = ActionByteCount( in.actions );
	w.Write( uint8_t( bytes ) );
	w.WriteBytes( reinterpret_cast<const uint8_t*>( &in.actions ), size_t( bytes ) );
}

bool ReadInput( ByteReader& r, PlayerInput& in )
{
	in = PlayerInput{};
	in.moveRight = r.Read<int8_t>();
	in.moveForward = r.Read<int8_t>();
	in.cameraYaw = r.Read<uint16_t>();
	in.cameraPitch = r.Read<int16_t>();
	in.buttons = r.Read<uint8_t>();
	in.view = r.Read<uint8_t>();
	in.intent = r.Read<uint8_t>();
	in.intentA = r.Read<uint8_t>();
	in.intentB = r.Read<uint8_t>();
	in.intentSeq = r.Read<uint8_t>();
	in.slotKeys = r.Read<uint16_t>();
	in.seenBack = r.Read<uint8_t>();
	in.wheel = r.Read<int8_t>();
	in.pointerX = r.Read<int16_t>();
	in.pointerY = r.Read<int16_t>();
	uint8_t bytes = r.Read<uint8_t>();
	const uint8_t* taken = r.Ok() && bytes <= sizeof( ActionBits ) ? r.Take( bytes ) : nullptr;
	if ( taken == nullptr )
	{
		return false;
	}
	std::memcpy( &in.actions, taken, bytes );
	return true;
}
} // namespace

// (Below, with the frames'.)
uint32_t ZigZag32( int32_t v );
int32_t UnZigZag32( uint32_t v );
void WriteVarint( ByteWriter& w, uint32_t v );
bool ReadVarint( ByteReader& r, uint32_t& v );

void Encode( const MsgInputLoss& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::InputLoss );
	ByteWriter w( out );
	w.Write( m.perMille );
}

bool Decode( ByteReader& r, MsgInputLoss& m )
{
	m.perMille = r.Read<uint16_t>();
	return r.Ok() && m.perMille <= 1000;
}

uint32_t InputRepeats( uint32_t lossPerMille, uint32_t most )
{
	most = std::max( most, kLeastInputRepeats );
	if ( lossPerMille == 0 )
	{
		return kLeastInputRepeats;
	}
	if ( lossPerMille >= 1000 )
	{
		return most;
	}
	// So many in a row are lost once in a million packets, each lost on its own.
	const double p = double( lossPerMille ) / 1000.0;
	const double n = std::ceil( std::log( 1e-6 ) / std::log( p ) );
	return std::clamp( uint32_t( n ), kLeastInputRepeats, most );
}

void Encode( const MsgInput& m, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Input );
	ByteWriter w( out );
	size_t n = std::min<size_t>( m.inputs.size(), kMaxInputsPerPacket );
	w.Write( m.newestTick );
	w.Write( m.sequence );
	// (M261: the acknowledgements as how far behind the newest tick they are, a byte or two each,
	// not four; 0 for no state.)
	WriteVarint( w, ZigZag32( int32_t( m.newestTick - m.ackTick ) ) );
	WriteVarint( w, m.stateAck == 0 ? 0u : ZigZag32( int32_t( m.newestTick - m.stateAck ) ) + 1u );
	w.Write( uint8_t( n ) );
	// The oldest in full, each later one as what changed since the tick before it: a packet repeats
	// a dozen ticks so that a lost one costs nothing, and most of them are alike.
	for ( size_t i = m.inputs.size() - n; i < m.inputs.size(); ++i )
	{
		if ( i == m.inputs.size() - n )
		{
			WriteInput( w, m.inputs[i] );
		}
		else
		{
			WriteInputDelta( w, m.inputs[i], m.inputs[i - 1] );
		}
	}
}

bool Decode( ByteReader& r, MsgInput& m )
{
	m.newestTick = r.Read<uint32_t>();
	m.sequence = r.Read<uint8_t>();
	uint32_t ackBehind = 0, stateBehind = 0;
	if ( ReadVarint( r, ackBehind ) == false || ReadVarint( r, stateBehind ) == false )
	{
		return false;
	}
	m.ackTick = m.newestTick - uint32_t( UnZigZag32( ackBehind ) );
	m.stateAck = stateBehind == 0 ? 0u : m.newestTick - uint32_t( UnZigZag32( stateBehind - 1u ) );
	uint8_t n = r.Read<uint8_t>();
	if ( r.Ok() == false || n > kMaxInputsPerPacket || n > m.newestTick + 1 )
	{
		return false;
	}
	m.inputs.resize( n );
	for ( size_t i = 0; i < m.inputs.size(); ++i )
	{
		if ( i > 0 )
		{
			m.inputs[i] = m.inputs[i - 1];
		}
		if ( ( i == 0 ? ReadInput( r, m.inputs[i] ) : ReadInputDelta( r, m.inputs[i], false ) ) == false )
		{
			return false;
		}
	}
	return true;
}

// A physics event (M248): type u8, phase u8, after u16, a field mask u32, then the fields present.
enum PhysicsEventField : uint32_t
{
	PeMode = 1u << 0,
	PeKind = 1u << 1,
	PeSlot = 1u << 2,
	PeCount = 1u << 3,
	PeNetId = 1u << 4,
	PeOwner = 1u << 5,
	PeTicks = 1u << 6,
	PeMade = 1u << 7,
	PeAt = 1u << 8,
	PeVector = 1u << 9,
	PeHitAt = 1u << 10,
	PeHitVector = 1u << 11,
	PeTurn = 1u << 12,
	PeYaw = 1u << 13,
	PeMass = 1u << 14,
	PeBoard = 1u << 15,
	PeBody = 1u << 16,
	PeCommand = 1u << 17,
	PeBreaking = 1u << 18,
	PeLast = PeBreaking,
};
constexpr uint32_t kMaxEventBoard = 4096;
constexpr uint32_t kMaxEventBody = 1u << 20;
constexpr uint32_t kMaxFramePhysics = 4096;
constexpr uint32_t kMaxFramePushers = 4096;

bool IsZeroFloat( float f )
{
	return f == 0.0f && std::signbit( f ) == false;
}

void WritePhysicsEvent( ByteWriter& w, const PhysicsEvent& e )
{
	const bool identity = IsZeroFloat( e.turn[0] ) && IsZeroFloat( e.turn[1] ) && IsZeroFloat( e.turn[2] ) && e.turn[3] == 1.0f;
	uint32_t fields = 0;
	fields |= e.mode != 0 ? uint32_t( PeMode ) : 0u;
	fields |= e.kind != 0 ? uint32_t( PeKind ) : 0u;
	fields |= e.slot != 0 ? uint32_t( PeSlot ) : 0u;
	fields |= e.count != 0 ? uint32_t( PeCount ) : 0u;
	fields |= e.netId != 0 ? uint32_t( PeNetId ) : 0u;
	fields |= e.owner != 0 ? uint32_t( PeOwner ) : 0u;
	fields |= e.ticks != 0 ? uint32_t( PeTicks ) : 0u;
	fields |= e.made != 0 ? uint32_t( PeMade ) : 0u;
	fields |= IsZero( e.at ) ? 0u : uint32_t( PeAt );
	fields |= IsZero( e.vector ) ? 0u : uint32_t( PeVector );
	fields |= IsZero( e.hitAt ) ? 0u : uint32_t( PeHitAt );
	fields |= IsZero( e.hitVector ) ? 0u : uint32_t( PeHitVector );
	fields |= IsZero( e.breaking ) ? 0u : uint32_t( PeBreaking );
	fields |= identity ? 0u : uint32_t( PeTurn );
	fields |= IsZeroFloat( e.yaw ) ? 0u : uint32_t( PeYaw );
	fields |= IsZeroFloat( e.mass ) ? 0u : uint32_t( PeMass );
	fields |= e.board.empty() ? 0u : uint32_t( PeBoard );
	fields |= e.body.empty() ? 0u : uint32_t( PeBody );
	fields |= e.command.type != CommandType( 0 ) ? uint32_t( PeCommand ) : 0u;
	w.Write( uint8_t( e.type ) );
	w.Write( e.phase );
	w.Write( e.after );
	w.Write( fields );
	if ( fields & PeMode )
		w.Write( e.mode );
	if ( fields & PeKind )
		w.Write( e.kind );
	if ( fields & PeSlot )
		w.Write( e.slot );
	if ( fields & PeCount )
		w.Write( e.count );
	if ( fields & PeNetId )
		w.Write( e.netId );
	if ( fields & PeOwner )
		w.Write( e.owner );
	if ( fields & PeTicks )
		w.Write( e.ticks );
	if ( fields & PeMade )
		w.Write( e.made );
	if ( fields & PeAt )
		w.Write( e.at );
	if ( fields & PeVector )
		w.Write( e.vector );
	if ( fields & PeHitAt )
		w.Write( e.hitAt );
	if ( fields & PeHitVector )
		w.Write( e.hitVector );
	if ( fields & PeBreaking )
		w.Write( e.breaking );
	if ( fields & PeTurn )
	{
		for ( float f : e.turn )
		{
			w.Write( f );
		}
	}
	if ( fields & PeYaw )
		w.Write( e.yaw );
	if ( fields & PeMass )
		w.Write( e.mass );
	if ( fields & PeBoard )
	{
		const uint32_t n = std::min<uint32_t>( uint32_t( e.board.size() ), kMaxEventBoard );
		w.Write( n );
		for ( uint32_t i = 0; i < n; ++i )
		{
			w.Write( e.board[i] );
		}
	}
	if ( fields & PeBody )
	{
		const uint32_t n = std::min<uint32_t>( uint32_t( e.body.size() ), kMaxEventBody );
		w.Write( n );
		w.WriteBytes( e.body.data(), n );
	}
	if ( fields & PeCommand )
		WriteCommand( w, e.command );
}

bool ReadPhysicsEvent( ByteReader& r, PhysicsEvent& e )
{
	e = PhysicsEvent{};
	const uint8_t type = r.Read<uint8_t>();
	e.phase = r.Read<uint8_t>();
	e.after = r.Read<uint16_t>();
	const uint32_t fields = r.Read<uint32_t>();
	if ( r.Ok() == false || type > uint8_t( PhysicsEventType::Seat ) || e.phase > 2 || fields >= ( PeLast << 1 ) )
	{
		return false;
	}
	e.type = PhysicsEventType( type );
	if ( fields & PeMode )
		e.mode = r.Read<uint8_t>();
	if ( fields & PeKind )
		e.kind = r.Read<uint16_t>();
	if ( fields & PeSlot )
		e.slot = r.Read<PlayerSlot>();
	if ( fields & PeCount )
		e.count = r.Read<uint8_t>();
	if ( fields & PeNetId )
		e.netId = r.Read<uint32_t>();
	if ( fields & PeOwner )
		e.owner = r.Read<uint32_t>();
	if ( fields & PeTicks )
		e.ticks = r.Read<uint32_t>();
	if ( fields & PeMade )
		e.made = r.Read<uint32_t>();
	if ( fields & PeAt )
		e.at = r.Read<Float3>();
	if ( fields & PeVector )
		e.vector = r.Read<Float3>();
	if ( fields & PeHitAt )
		e.hitAt = r.Read<Float3>();
	if ( fields & PeHitVector )
		e.hitVector = r.Read<Float3>();
	if ( fields & PeBreaking )
		e.breaking = r.Read<Float3>();
	if ( fields & PeTurn )
	{
		for ( float& f : e.turn )
		{
			f = r.Read<float>();
		}
	}
	if ( fields & PeYaw )
		e.yaw = r.Read<float>();
	if ( fields & PeMass )
		e.mass = r.Read<float>();
	if ( fields & PeBoard )
	{
		const uint32_t n = r.Read<uint32_t>();
		if ( r.Ok() == false || n > kMaxEventBoard )
		{
			return false;
		}
		e.board.resize( n );
		for ( int32_t& v : e.board )
		{
			v = r.Read<int32_t>();
		}
	}
	if ( fields & PeBody )
	{
		const uint32_t n = r.Read<uint32_t>();
		const uint8_t* bytes = r.Ok() && n <= kMaxEventBody ? r.Take( n ) : nullptr;
		if ( bytes == nullptr )
		{
			return false;
		}
		e.body.assign( bytes, bytes + n );
	}
	if ( ( fields & PeCommand ) && ReadCommand( r, e.command ) == false )
	{
		return false;
	}
	return r.Ok();
}

// Pushers' places (M248): u16 count, then each: u8 flags (1: as a change since the last frame's
// place of the same NetId, 2: that change in int16s, 4: its size), its NetId as a varint after
// the previous one's (the list is in NetId order), its place (three int16s or int32s), its size
// (radius, half height: u16 each) when flag 4.
enum PusherFlags : uint8_t
{
	PushChange = 1, // a change against the place before: each axis that moved as a varint (M256)
	PushSize = 4,
	PushX = 8,
	PushY = 16,
	PushZ = 32,
};

uint32_t ZigZag32( int32_t v )
{
	return ( uint32_t( v ) << 1 ) ^ uint32_t( v >> 31 );
}
int32_t UnZigZag32( uint32_t v )
{
	return int32_t( v >> 1 ) ^ -int32_t( v & 1 );
}

void WriteVarint( ByteWriter& w, uint32_t v )
{
	while ( v >= 0x80 )
	{
		w.Write( uint8_t( v | 0x80 ) );
		v >>= 7;
	}
	w.Write( uint8_t( v ) );
}

bool ReadVarint( ByteReader& r, uint32_t& v )
{
	v = 0;
	for ( int shift = 0; shift < 35; shift += 7 )
	{
		const uint8_t b = r.Read<uint8_t>();
		if ( r.Ok() == false )
		{
			return false;
		}
		if ( shift == 28 && b > 0x0F )
		{
			return false; // More than 32 bits.
		}
		v |= uint32_t( b & 0x7F ) << shift;
		if ( ( b & 0x80 ) == 0 )
		{
			return true;
		}
	}
	return false;
}

const PusherPlace* PreviousPlace( const std::vector<PusherPlace>& previous, uint32_t netId )
{
	auto it = std::lower_bound( previous.begin(), previous.end(), netId, []( const PusherPlace& p, uint32_t id ) { return p.netId < id; } );
	return it != previous.end() && it->netId == netId ? &*it : nullptr;
}

bool FitsChange( int64_t v )
{
	return v >= -( int64_t( 1 ) << 24 ) && v <= ( int64_t( 1 ) << 24 );
}

// Where a pusher would be if it went on as it went (M256): its place before, and as far again as it
// went from the one before that (when it was there too); its place before alone else. A change is
// against this: one walking steadily changes by nothing.
void PredictPlace( const PusherPlace& was, const PusherPlace* before, int64_t out[3] )
{
	out[0] = before != nullptr ? 2 * int64_t( was.x ) - before->x : was.x;
	out[1] = before != nullptr ? 2 * int64_t( was.y ) - before->y : was.y;
	out[2] = before != nullptr ? 2 * int64_t( was.z ) - before->z : was.z;
}

// Encode the kind in the low two bits of a field number. Only a
// single-row addition carries a target. Both additions carry a signed amount.
static void WriteOperations( ByteWriter& w, const std::vector<IntegerOperation>& operations )
{
	w.Write( uint8_t( operations.size() ) );
	for ( const auto& op : operations )
	{
		WriteVarint( w, ( uint32_t( op.field ) << 2 ) | op.kind );
		if ( op.kind == IntegerOperation::Add )
		{
			w.Write( op.player );
			if ( op.player != kNoPlayer )
			{
				WriteVarint( w, op.generation );
			}
		}
		if ( op.kind == IntegerOperation::Add || op.kind == IntegerOperation::AddPlayers )
		{
			WriteVarint( w, ZigZag32( op.delta ) );
		}
	}
}

static bool ReadOperations( ByteReader& r, std::vector<IntegerOperation>& operations )
{
	const auto count = r.Read<uint8_t>();
	if ( !count || count > kMaxIntegerOperations )
	{
		return false;
	}
	operations.reserve( count );
	for ( unsigned i = 0; i < count; ++i )
	{
		uint32_t tag;
		if ( !ReadVarint( r, tag ) || ( tag >> 2 ) >= kFieldLimit )
		{
			return false;
		}
		IntegerOperation op{ IntegerOperation::Kind( tag & 3 ), uint16_t( tag >> 2 ) };
		if ( op.kind == IntegerOperation::Add )
		{
			op.player = r.Read<PlayerSlot>();
			if ( op.player > kNoPlayer || ( op.player != kNoPlayer && ( !ReadVarint( r, op.generation ) || !op.generation ) ) )
			{
				return false;
			}
		}
		if ( op.kind == IntegerOperation::Add || op.kind == IntegerOperation::AddPlayers )
		{
			uint32_t amount;
			if ( !ReadVarint( r, amount ) )
			{
				return false;
			}
			op.delta = UnZigZag32( amount );
		}
		operations.push_back( op );
	}
	return r.Ok();
}

// Frame layout: type, tick u32, flags u8 (1: inputs, 2: physics events, 4: pushers' places, 8: a
// physics checksum), eventCount varint, events (type u8, slot u16)*, commandCount u16, commands (type
// u8, field mask u8, the fields present)*; with inputs, changedMask u64, then the changed fields
// of each player whose bit is set, in slot order; with physics events, u16 count and each; with
// pushers, theirs; with a checksum, u64. Bit 16 appends changed integer results, bit 32 their checkpoint (u64).
enum FrameFlags : uint8_t
{
	FrameInputs = 1,
	FramePhysics = 2,
	FramePushers = 4,
	FrameChecksum = 8,
	FrameResults = 16,
	FrameResultDigest = 32,
	FrameOperations = 64, // ordered integer operations after the result tail
};

void FrameCodec::Reset( const InputArray& base, const std::vector<PusherPlace>* pushers, const std::vector<PusherPlace>* before )
{
	m_previous = base;
	// (As those frames were sent: no more than a frame carries.)
	auto take = []( const std::vector<PusherPlace>* from, std::vector<PusherPlace>& to ) {
		to.clear();
		if ( from != nullptr )
		{
			to.assign( from->begin(), from->begin() + std::ptrdiff_t( std::min<size_t>( from->size(), kMaxFramePushers ) ) );
		}
	};
	take( pushers, m_previousPushers );
	take( pushers != nullptr ? before : nullptr, m_beforePushers );
}

void FrameCodec::Encode( const InputFrame& frame, std::vector<uint8_t>& out )
{
	Begin( out, MsgType::Frame );
	ByteWriter w( out );
	EncodeBody( frame, w );
}

bool FrameCodec::Decode( ByteReader& r, InputFrame& frame )
{
	return DecodeBody( r, frame );
}

void FrameCodec::EncodeBody( const InputFrame& frame, ByteWriter& w, bool withInputs, uint64_t checksum )
{
	w.Write( frame.tick );
	const size_t physics = std::min<size_t>( frame.physics.size(), kMaxFramePhysics );
	const size_t pushers = std::min<size_t>( frame.pushers.size(), kMaxFramePushers );
	w.Write( uint8_t( ( withInputs ? FrameInputs : 0 ) | ( physics > 0 ? FramePhysics : 0 ) | ( pushers > 0 ? FramePushers : 0 ) |
					  ( frame.results.empty() ? 0 : FrameResults ) | ( checksum != 0 ? FrameChecksum : 0 ) |
					  ( frame.resultDigest ? FrameResultDigest : 0 ) | ( frame.operations.empty() ? 0 : FrameOperations ) ) );
	WriteVarint( w, uint32_t( frame.events.size() ) ); // (a byte until M252's review: 256 joining at once broke the frame)
	for ( const PlayerEvent& e : frame.events )
	{
		w.Write( uint8_t( e.type ) );
		w.Write( e.slot );
	}
	size_t commands = std::min( frame.commands.size(), kMaxCommandsPerFrame );
	w.Write( uint16_t( commands ) );
	for ( size_t i = 0; i < commands; ++i )
	{
		WriteCommand( w, frame.commands[i] );
	}

	if ( withInputs )
	{
		// Which slots' inputs changed: a bit each, in as many bytes as the highest one needs.
		uint8_t changed[( kMaxPlayers + 7 ) / 8] = {};
		int bytes = 0;
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			if ( !( frame.inputs[i] == m_previous[i] ) )
			{
				changed[i / 8] |= uint8_t( 1u << ( i % 8 ) );
				bytes = i / 8 + 1;
			}
		}
		w.Write( uint8_t( bytes ) );
		for ( int b = 0; b < bytes; ++b )
		{
			w.Write( changed[b] );
		}
		for ( int i = 0; i < bytes * 8 && i < kMaxPlayers; ++i )
		{
			if ( changed[i / 8] & ( 1u << ( i % 8 ) ) )
			{
				WriteInputDelta( w, frame.inputs[i], m_previous[i] );
			}
		}
		m_previous = frame.inputs;
	}

	if ( physics > 0 )
	{
		w.Write( uint16_t( physics ) );
		for ( size_t i = 0; i < physics; ++i )
		{
			WritePhysicsEvent( w, frame.physics[i] );
		}
	}
	if ( pushers > 0 )
	{
		w.Write( uint16_t( pushers ) );
		uint32_t lastId = 0;
		for ( size_t i = 0; i < pushers; ++i )
		{
			const PusherPlace& p = frame.pushers[i];
			const PusherPlace* was = PreviousPlace( m_previousPushers, p.netId );
			int64_t at[3] = { 0, 0, 0 };
			if ( was != nullptr )
			{
				PredictPlace( *was, PreviousPlace( m_beforePushers, p.netId ), at );
			}
			const int64_t dx = int64_t( p.x ) - at[0];
			const int64_t dy = int64_t( p.y ) - at[1];
			const int64_t dz = int64_t( p.z ) - at[2];
			// (A change unless it was not there before, or went further than a change says: a jump.)
			const bool fits = was != nullptr && FitsChange( dx ) && FitsChange( dy ) && FitsChange( dz );
			const bool size = was == nullptr || was->radius != p.radius || was->halfHeight != p.halfHeight;
			const uint8_t axes = fits ? uint8_t( ( dx != 0 ? PushX : 0 ) | ( dy != 0 ? PushY : 0 ) | ( dz != 0 ? PushZ : 0 ) ) : uint8_t( 0 );
			w.Write( uint8_t( ( fits ? PushChange : 0 ) | ( size ? PushSize : 0 ) | axes ) );
			WriteVarint( w, p.netId - lastId );
			lastId = p.netId;
			if ( fits )
			{
				for ( const int64_t d : { dx, dy, dz } )
				{
					if ( d != 0 )
					{
						WriteVarint( w, ZigZag32( int32_t( d ) ) );
					}
				}
			}
			else
			{
				w.Write( p.x );
				w.Write( p.y );
				w.Write( p.z );
			}
			if ( size )
			{
				w.Write( p.radius );
				w.Write( p.halfHeight );
			}
		}
	}
	m_beforePushers.swap( m_previousPushers );
	m_previousPushers.assign( frame.pushers.begin(), frame.pushers.begin() + std::ptrdiff_t( pushers ) );
	if ( checksum != 0 )
	{
		w.Write( checksum );
	}
	if ( !frame.results.empty() )
	{
		WriteResults( w, frame.results );
	}
	if ( frame.resultDigest )
	{
		w.Write( frame.resultDigest );
	}
	if ( !frame.operations.empty() )
	{
		WriteOperations( w, frame.operations );
	}
}

bool FrameCodec::DecodeBody( ByteReader& r, InputFrame& frame, uint64_t* checksum )
{
	frame.tick = r.Read<uint32_t>();
	const uint8_t flags = r.Read<uint8_t>();
	if ( flags > ( FrameInputs | FramePhysics | FramePushers | FrameChecksum | FrameResults | FrameResultDigest | FrameOperations ) )
	{
		return false;
	}
	// (Each slot joins or leaves at most a few times a tick: more is not a frame.)
	uint32_t eventCount = 0;
	if ( ReadVarint( r, eventCount ) == false || eventCount > 4u * uint32_t( kMaxPlayers ) )
	{
		return false;
	}
	frame.events.clear();
	for ( uint32_t i = 0; i < eventCount && r.Ok(); ++i )
	{
		uint8_t type = r.Read<uint8_t>();
		PlayerSlot slot = r.Read<PlayerSlot>();
		if ( ( type != uint8_t( PlayerEventType::Join ) && type != uint8_t( PlayerEventType::Leave ) ) || slot >= kMaxPlayers )
		{
			return false;
		}
		frame.events.push_back( { PlayerEventType( type ), slot } );
	}

	uint16_t commandCount = r.Read<uint16_t>();
	if ( r.Ok() == false || commandCount > kMaxCommandsPerFrame )
	{
		return false;
	}
	frame.commands.resize( commandCount );
	for ( SimCommand& c : frame.commands )
	{
		if ( ReadCommand( r, c ) == false )
		{
			return false;
		}
	}

	frame.inputs = m_previous;
	if ( flags & FrameInputs )
	{
		uint8_t changed[( kMaxPlayers + 7 ) / 8] = {};
		const uint8_t bytes = r.Read<uint8_t>();
		if ( bytes > sizeof( changed ) )
		{
			return false;
		}
		for ( int b = 0; b < bytes; ++b )
		{
			changed[b] = r.Read<uint8_t>();
		}
		for ( int i = 0; i < bytes * 8 && i < kMaxPlayers && r.Ok(); ++i )
		{
			if ( ( changed[i / 8] & ( 1u << ( i % 8 ) ) ) == 0 )
			{
				continue;
			}
			if ( ReadInputDelta( r, frame.inputs[i], true ) == false )
			{
				return false;
			}
		}
	}

	frame.physics.clear();
	if ( flags & FramePhysics )
	{
		const uint16_t count = r.Read<uint16_t>();
		if ( r.Ok() == false || count > kMaxFramePhysics )
		{
			return false;
		}
		frame.physics.resize( count );
		for ( PhysicsEvent& e : frame.physics )
		{
			if ( ReadPhysicsEvent( r, e ) == false )
			{
				return false;
			}
		}
	}
	frame.pushers.clear();
	if ( flags & FramePushers )
	{
		const uint16_t count = r.Read<uint16_t>();
		if ( r.Ok() == false || count > kMaxFramePushers )
		{
			return false;
		}
		frame.pushers.resize( count );
		uint32_t lastId = 0;
		for ( PusherPlace& p : frame.pushers )
		{
			const uint8_t pf = r.Read<uint8_t>();
			uint32_t step = 0;
			if ( ReadVarint( r, step ) == false || ( pf & ~( PushChange | PushSize | PushX | PushY | PushZ ) ) != 0 ||
				 ( &p != frame.pushers.data() && step == 0 ) || ( ( pf & PushChange ) == 0 && ( pf & ( PushX | PushY | PushZ ) ) != 0 ) )
			{
				return false;
			}
			p.netId = lastId + step;
			lastId = p.netId;
			const PusherPlace* was = PreviousPlace( m_previousPushers, p.netId );
			// (A change is against a place had before: none, corrupt.)
			if ( ( pf & PushChange ) != 0 && was == nullptr )
			{
				return false;
			}
			if ( pf & PushChange )
			{
				int32_t* at[3] = { &p.x, &p.y, &p.z };
				int64_t from[3];
				PredictPlace( *was, PreviousPlace( m_beforePushers, p.netId ), from );
				const uint8_t bits[3] = { PushX, PushY, PushZ };
				for ( int i = 0; i < 3; ++i )
				{
					uint32_t v = 0;
					if ( ( pf & bits[i] ) != 0 && ReadVarint( r, v ) == false )
					{
						return false;
					}
					*at[i] = int32_t( int64_t( from[i] ) + ( ( pf & bits[i] ) != 0 ? UnZigZag32( v ) : 0 ) );
				}
			}
			else
			{
				p.x = r.Read<int32_t>();
				p.y = r.Read<int32_t>();
				p.z = r.Read<int32_t>();
			}
			if ( pf & PushSize )
			{
				p.radius = r.Read<uint16_t>();
				p.halfHeight = r.Read<uint16_t>();
			}
			else if ( was != nullptr )
			{
				p.radius = was->radius;
				p.halfHeight = was->halfHeight;
			}
			else
			{
				return false;
			}
		}
	}
	const uint64_t sum = ( flags & FrameChecksum ) ? r.Read<uint64_t>() : 0;
	frame.results.clear();
	if ( ( flags & FrameResults ) && !ReadResults( r, frame.results, false ) )
	{
		return false;
	}
	frame.resultDigest = ( flags & FrameResultDigest ) ? r.Read<uint64_t>() : 0;
	frame.operations.clear();
	if ( ( flags & FrameOperations ) && !ReadOperations( r, frame.operations ) )
	{
		return false;
	}
	if ( ( flags & FrameResultDigest ) && !frame.resultDigest )
	{
		return false;
	}
	if ( r.Ok() == false )
	{
		return false;
	}
	if ( checksum != nullptr )
	{
		*checksum = sum;
	}
	m_previous = frame.inputs;
	m_beforePushers.swap( m_previousPushers );
	m_previousPushers = frame.pushers;
	return true;
}

bool IsSendableCommand( const SimCommand& c )
{
	auto finite = []( const Float3& f ) { return std::isfinite( f.x ) && std::isfinite( f.y ) && std::isfinite( f.z ); };
	return uint8_t( c.type ) >= 1 && uint8_t( c.type ) <= kLastCommandType && finite( c.a ) && finite( c.b ) && finite( c.c );
}

void EncodeFrameBatch( const InputArray& base, const InputFrame* const* frames, size_t count, std::vector<uint8_t>& out,
					   bool withInputs, const uint64_t* checksums, const std::vector<PusherPlace>* basePushers,
					   const std::vector<PusherPlace>* beforePushers )
{
	Begin( out, MsgType::FrameBatch );
	ByteWriter w( out );
	count = std::min( count, kMaxBatchFrames );
	w.Write( count > 0 ? frames[0]->tick : uint32_t( 0 ) );
	w.Write( uint8_t( count ) );
	FrameCodec codec;
	codec.Reset( base, basePushers, beforePushers );
	for ( size_t i = 0; i < count; ++i )
	{
		codec.EncodeBody( *frames[i], w, withInputs, checksums != nullptr ? checksums[i] : 0 );
	}
}

bool ReadFrameBatchHeader( ByteReader& r, uint32_t& firstTick, uint32_t& count )
{
	firstTick = r.Read<uint32_t>();
	count = r.Read<uint8_t>();
	return r.Ok() && count > 0 && count <= kMaxBatchFrames;
}

bool ReadFrameBatchBody( ByteReader& r, const InputArray& base, uint32_t firstTick, uint32_t count,
						 std::vector<InputFrame>& out, std::vector<uint64_t>* checksums, const std::vector<PusherPlace>* basePushers,
						 const std::vector<PusherPlace>* beforePushers )
{
	FrameCodec codec;
	codec.Reset( base, basePushers, beforePushers );
	out.resize( count );
	if ( checksums != nullptr )
	{
		checksums->assign( count, 0 );
	}
	for ( uint32_t i = 0; i < count; ++i )
	{
		if ( codec.DecodeBody( r, out[i], checksums != nullptr ? &( *checksums )[i] : nullptr ) == false || out[i].tick != firstTick + i )
		{
			return false;
		}
	}
	return true;
}

} // namespace cb::net
