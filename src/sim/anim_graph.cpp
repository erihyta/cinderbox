#include "anim_graph.h"

#include "events.h"
#include "expr.h"
#include "motions.h"
#include "puppet.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace cb
{

namespace
{

constexpr int kMaxExprStack = 32;
constexpr float kMaxStateTime = kMaxAnimStateTime;
constexpr float kMinClipLength = 1.0f / 1024.0f;

const char* const kBuiltinNames[AnimExpr::BuiltinCount] = {
	"speed",	  "forward_speed", "vertical_speed", "grounded",	"airborne_time", "jumped",
	"aiming",	  "backward",	   "state_time",	 "move_forward", "move_right",	"linked",	  "link_distance",
	"time",		  "distance",	   "reach",			 "player",		 "holding",		"mouse_x",	  "mouse_y",
	"wheel",	  "character",	   "driven",		 "drive_forward", "drive_right", "wheel_ahead", "wheel_side",
};

thread_local const std::vector<AnimCurve>* t_curveNames = nullptr;

// --- Expressions ----------------------------------------------------------------------------------
// The language is the shared one (expr/expr.h). The simulation runs its own copy of a program with
// every name resolved once, against the schema, to where its value lives.

class ExprCompiler
{
public:
	ExprCompiler( const std::string& text, const ModSchema& schema, AnimExpr& out, std::string& warnings )
		: m_text( text ), m_schema( schema ), m_out( out ), m_warnings( warnings )
	{
	}

	bool Compile( std::string& error )
	{
		m_out.steps.clear();
		m_out.text = m_text;
		expr::Program program;
		if ( expr::Compile( m_text, program, error ) == false )
		{
			return false;
		}
		static_assert( expr::kMaxStack <= kMaxExprStack, "the simulation's stack holds any program the parser accepts" );
		for ( const expr::Step& s : program.steps )
		{
			AnimExpr::Step step;
			switch ( s.op )
			{
				case expr::Op::Const:
					step.op = AnimExpr::Op::Const;
					step.value = s.value;
					break;
				case expr::Op::Name:
					step.op = AnimExpr::Op::Var;
					Resolve( program.names[s.name], step );
					break;
				case expr::Op::Known:
				{
					// Whether a mod declared the name: the schema says, once.
					AnimExpr::Step probe;
					std::string quiet;
					std::swap( quiet, m_warnings );
					Resolve( program.names[s.name], probe );
					std::swap( quiet, m_warnings );
					step.op = AnimExpr::Op::Const;
					step.value = probe.kind != AnimExpr::VarKind::Zero ? 1.0f : 0.0f;
					break;
				}
				case expr::Op::Curve:
				{
					// The curve by its name, among those the motion being compiled has.
					const std::string& name = program.curves[s.name];
					step.op = AnimExpr::Op::Curve;
					bool found = false;
					for ( size_t i = 0; t_curveNames != nullptr && i < t_curveNames->size() && found == false; ++i )
					{
						if ( ( *t_curveNames )[i].name == name )
						{
							step.index = uint16_t( i );
							found = true;
						}
					}
					if ( found == false )
					{
						error = "'" + m_text + "': no curve named " + name + ( t_curveNames == nullptr ? " (curves are a motion's)" : " in this motion" );
						return false;
					}
					break;
				}
				default:
					step.op = Translate( s.op );
					break;
			}
			m_out.steps.push_back( step );
		}
		return true;
	}

private:
	static AnimExpr::Op Translate( expr::Op op )
	{
		switch ( op )
		{
			case expr::Op::Not:
				return AnimExpr::Op::Not;
			case expr::Op::Negate:
				return AnimExpr::Op::Negate;
			case expr::Op::Add:
				return AnimExpr::Op::Add;
			case expr::Op::Sub:
				return AnimExpr::Op::Sub;
			case expr::Op::Mul:
				return AnimExpr::Op::Mul;
			case expr::Op::Div:
				return AnimExpr::Op::Div;
			case expr::Op::Less:
				return AnimExpr::Op::Less;
			case expr::Op::LessEqual:
				return AnimExpr::Op::LessEqual;
			case expr::Op::Greater:
				return AnimExpr::Op::Greater;
			case expr::Op::GreaterEqual:
				return AnimExpr::Op::GreaterEqual;
			case expr::Op::Equal:
				return AnimExpr::Op::Equal;
			case expr::Op::NotEqual:
				return AnimExpr::Op::NotEqual;
			case expr::Op::And:
				return AnimExpr::Op::And;
			default:
				return AnimExpr::Op::Or;
		}
	}

	void Resolve( const std::string& name, AnimExpr::Step& step )
	{
		for ( int b = 0; b < AnimExpr::BuiltinCount; ++b )
		{
			if ( name == kBuiltinNames[b] )
			{
				step.kind = AnimExpr::VarKind::Builtin;
				step.index = uint8_t( b );
				return;
			}
		}
		if ( name.rfind( "item:", 0 ) == 0 )
		{
			// A field of the motion's item (M287).
			const BoardField* own = m_schema.FindField( name.substr( 5 ) );
			step.kind = own != nullptr && own->scope == BoardScope::Entity ? AnimExpr::VarKind::ItemField : AnimExpr::VarKind::Zero;
			step.index = own != nullptr ? own->slot : 0;
			step.type = own != nullptr ? own->type : BoardType::Int;
			if ( step.kind == AnimExpr::VarKind::Zero && m_warnings.find( "'" + name + "'" ) == std::string::npos )
			{
				m_warnings += "'" + name + "': no mod declares the field (it reads as 0); ";
			}
			return;
		}
		if ( name.rfind( "$other:", 0 ) == 0 )
		{
			// What a find found, or a cast holds (M290): its field, or its status.
			const std::string own = name.substr( 7 );
			const BoardField* field = m_schema.FindField( own );
			const int status = m_schema.FindStatus( own );
			step.kind = status >= 0 ? AnimExpr::VarKind::TargetStatus
						: field != nullptr && field->scope != BoardScope::Private ? AnimExpr::VarKind::TargetField
																				: AnimExpr::VarKind::Zero;
			step.index = uint16_t( status >= 0 ? status : field != nullptr ? field->slot : 0 );
			step.type = field != nullptr ? field->type : BoardType::Int;
			if ( step.kind == AnimExpr::VarKind::Zero && m_warnings.find( "'" + name + "'" ) == std::string::npos )
			{
				m_warnings += "'" + name + "': no mod declares the field or status (it reads as 0); ";
			}
			return;
		}
		if ( name.rfind( "scale:", 0 ) == 0 || name.rfind( "static:", 0 ) == 0 )
		{
			// A body's: the one a field of the player's names, or what a find found (found).
			const bool scale = name[1] == 'c';
			const std::string whose = name.substr( scale ? 6 : 7 );
			const BoardField* field = whose == "found" ? nullptr : m_schema.FindField( whose );
			step.kind = whose == "found" || ( field != nullptr && field->scope == BoardScope::Entity && field->type == BoardType::Int )
							? ( scale ? AnimExpr::VarKind::BodyScale : AnimExpr::VarKind::BodyStatic )
							: AnimExpr::VarKind::Zero;
			step.index = whose == "found" ? AnimExpr::kTargetBody : field != nullptr ? field->slot : 0;
			if ( step.kind == AnimExpr::VarKind::Zero && m_warnings.find( "'" + name + "'" ) == std::string::npos )
			{
				m_warnings += "'" + name + "': no mod declares the field, a whole number of the player's (it reads as 0); ";
			}
			return;
		}
		if ( name.rfind( "distance:", 0 ) == 0 )
		{
			// How far a body a field of the player's names is, at where its line met it.
			const std::string whose = name.substr( 9 );
			const BoardField* field = m_schema.FindField( whose );
			const bool known = field != nullptr && field->scope == BoardScope::Entity && field->type == BoardType::Int;
			step.kind = known ? AnimExpr::VarKind::BodyDistance : AnimExpr::VarKind::Zero;
			step.index = known ? field->slot : 0;
			const char* const axes[] = { ".at.x", ".at.y", ".at.z" };
			for ( int k = 0; k < 3; ++k )
			{
				const BoardField* at = m_schema.FindField( whose + axes[k] );
				step.at[k] = at != nullptr && at->scope == BoardScope::Entity && at->type == BoardType::Float ? int16_t( at->slot ) : int16_t( -1 );
			}
			if ( known == false && m_warnings.find( "'" + name + "'" ) == std::string::npos )
			{
				m_warnings += "'" + name + "': no mod declares the field, a whole number of the player's (it reads as 0); ";
			}
			return;
		}
		if ( name.rfind( "remaining.", 0 ) == 0 )
		{
			const int status = m_schema.FindStatus( name.substr( 10 ) );
			step.kind = status >= 0 ? AnimExpr::VarKind::StatusRemaining : AnimExpr::VarKind::Zero;
			step.index = uint16_t( status >= 0 ? status : 0 );
			if ( status < 0 && m_warnings.find( "'" + name + "'" ) == std::string::npos )
			{
				m_warnings += "'" + name + "': no mod declares the status (it reads as 0); ";
			}
			return;
		}
		for ( const char* state : { "ready.", "cooldown.", "uses." } )
		{
			if ( name.rfind( state, 0 ) == 0 )
			{
				// A motion's state (M287).
				step.kind = AnimExpr::VarKind::Zero;
				if ( ListingMotionNames() )
				{
					return;
				}
				const int motion = FindMotionByName( m_schema, name.substr( std::string( state ).size() ) );
				if ( motion >= 0 && motion < 65535 )
				{
					step.kind = state[0] == 'r' ? AnimExpr::VarKind::MotionReady : state[0] == 'c' ? AnimExpr::VarKind::MotionCooldown : AnimExpr::VarKind::MotionUses;
					step.index = uint16_t( motion );
				}
				else if ( m_warnings.find( "'" + name + "'" ) == std::string::npos )
				{
					m_warnings += "'" + name + "': " + ( motion == -2 ? std::string( "several motions have that name: say the set too" ) : std::string( "no motion of that name" ) ) +
								  " (it reads as 0); ";
				}
				return;
			}
		}
		if ( name.rfind( "motion.", 0 ) == 0 )
		{
			step.kind = AnimExpr::VarKind::Zero;
			if ( ListingMotionNames() )
			{
				return;
			}
			int motion = FindMotionByName( m_schema, name.substr( 7 ) );
			if ( motion >= 0 && motion < 65535 )
			{
				step.kind = AnimExpr::VarKind::MotionOn;
				step.index = uint16_t( motion );
			}
			else if ( m_warnings.find( "'" + name + "'" ) == std::string::npos )
			{
				m_warnings += "'" + name + "': " +
							  ( motion == -2 ? "several motions have that node name: say the set too (motion.<set>.<node>)" : "no motion of that name" ) +
							  " (it reads as 0); ";
			}
			return;
		}
		if ( name.rfind( "using.", 0 ) == 0 )
		{
			int kind = m_schema.FindItemKind( name.substr( 6 ) );
			step.kind = kind >= 0 && kind < 256 ? AnimExpr::VarKind::UsingKind : AnimExpr::VarKind::Zero;
			step.index = uint8_t( kind >= 0 && kind < 256 ? kind : 0 );
			if ( step.kind == AnimExpr::VarKind::Zero && m_warnings.find( "'" + name + "'" ) == std::string::npos )
			{
				m_warnings += "'" + name + "': no mod declares the item kind (it reads as 0); ";
			}
			return;
		}
		if ( name.rfind( "carried.", 0 ) == 0 )
		{
			int kind = m_schema.FindItemKind( name.substr( 8 ) );
			step.kind = kind >= 0 && kind < 256 ? AnimExpr::VarKind::CarriedKind : AnimExpr::VarKind::Zero;
			step.index = uint8_t( kind >= 0 && kind < 256 ? kind : 0 );
			if ( step.kind == AnimExpr::VarKind::Zero && m_warnings.find( "'" + name + "'" ) == std::string::npos )
			{
				m_warnings += "'" + name + "': no mod declares the item kind (it reads as 0); ";
			}
			return;
		}
		if ( name.rfind( "held.", 0 ) == 0 || name.rfind( "pressed.", 0 ) == 0 )
		{
			const bool pressed = name[0] == 'p';
			std::string action = name.substr( pressed ? 8 : 5 );
			const ModAction* declared = m_schema.FindAction( action );
			step.kind = pressed ? AnimExpr::VarKind::PressedAction : AnimExpr::VarKind::HeldAction;
			if ( action == "jump" )
			{
				step.index = uint8_t( kMotionActionJump );
			}
			else if ( action == "sprint" )
			{
				step.index = uint8_t( kMotionActionSprint );
			}
			else if ( declared != nullptr )
			{
				step.index = declared->bit;
			}
			else
			{
				step.kind = AnimExpr::VarKind::Zero;
				if ( m_warnings.find( "'" + name + "'" ) == std::string::npos )
				{
					m_warnings += "'" + name + "': no mod declares the action (it reads as 0); ";
				}
			}
			return;
		}
		if ( const int status = m_schema.FindStatus( name ); status >= 0 )
		{
			step.kind = AnimExpr::VarKind::Status;
			step.index = uint16_t( status );
			return;
		}
		const BoardField* field = m_schema.FindField( name );
		if ( field != nullptr && field->scope == BoardScope::Private )
		{
			// The simulation never has a private value, so a state machine cannot read one.
			step.kind = AnimExpr::VarKind::Zero;
			if ( m_warnings.find( "'" + name + "'" ) == std::string::npos )
			{
				m_warnings += "'" + name + "' is a private field: a state machine cannot read it (it reads as 0); ";
			}
			return;
		}
		if ( field != nullptr )
		{
			step.kind = field->scope == BoardScope::Global ? AnimExpr::VarKind::GlobalField : AnimExpr::VarKind::EntityField;
			step.index = field->slot;
			step.type = field->type;
			return;
		}
		int event = m_schema.FindEvent( name );
		if ( event >= 0 && event < 65536 )
		{
			step.kind = AnimExpr::VarKind::Event;
			step.index = uint16_t( event );
			return;
		}
		int stance = m_schema.FindStance( name );
		if ( stance >= 0 && stance < kMaxStances )
		{
			step.kind = AnimExpr::VarKind::Stance;
			step.index = uint8_t( stance + 1 );
			return;
		}
		int kind = m_schema.FindItemKind( name );
		if ( kind >= 0 && kind < 256 )
		{
			step.kind = AnimExpr::VarKind::HeldKind;
			step.index = uint8_t( kind );
			return;
		}
		step.kind = AnimExpr::VarKind::Zero;
		if ( m_warnings.find( "'" + name + "'" ) == std::string::npos )
		{
			m_warnings += "unknown name '" + name + "' (no mod declares it; it reads as 0); ";
		}
	}

	const std::string& m_text;
	const ModSchema& m_schema;
	AnimExpr& m_out;
	std::string& m_warnings;
};

float ReadVar( const AnimExpr::Step& step, const AnimGraphInputs& in, float stateTime )
{
	switch ( step.kind )
	{
		case AnimExpr::VarKind::Builtin:
			return step.index == AnimExpr::StateTime ? stateTime : in.builtins[step.index];
		case AnimExpr::VarKind::Stance:
			if ( in.state != nullptr )
			{
				for ( uint8_t stance : in.state->stances )
				{
					if ( stance == step.index )
					{
						return 1.0f;
					}
				}
			}
			return 0.0f;
		case AnimExpr::VarKind::Event:
		{
			uint32_t kept = std::min( in.eventCount, kModEventHistory );
			for ( uint32_t i = 0; in.events != nullptr && i < kept; ++i )
			{
				const ModEventRecord& e = in.events[( in.eventCount - 1 - i ) % kModEventHistory];
				const bool lastTicksLate = in.hearLate && e.tick + 1 == in.tick;
				if ( e.tick != in.tick && lastTicksLate == false )
				{
					break; // newest first: the rest are older
				}
				if ( lastTicksLate && e.late == 0 )
				{
					continue; // (heard on its own tick)
				}
				if ( e.type == step.index && e.netIdA == in.netId )
				{
					return e.value != 0 ? float( e.value ) : 1.0f;
				}
			}
			return 0.0f;
		}
		case AnimExpr::VarKind::EntityField:
		case AnimExpr::VarKind::GlobalField:
		{
			const BoardValues* board = step.kind == AnimExpr::VarKind::EntityField ? in.board : in.globalBoard;
			int32_t value = board != nullptr ? ( *board )[size_t( step.index )] : 0;
			switch ( step.type )
			{
				case BoardType::Float:
					return BoardToFloat( value );
				case BoardType::Bool:
					return value != 0 ? 1.0f : 0.0f;
				case BoardType::Int:
					return float( value );
			}
			return 0.0f;
		}
		case AnimExpr::VarKind::HeldKind:
			for ( uint32_t i = 0; in.heldKinds != nullptr && i < in.heldCount; ++i )
			{
				if ( in.heldKinds[i] == step.index )
				{
					return 1.0f;
				}
			}
			return 0.0f;
		case AnimExpr::VarKind::MotionOn:
			for ( uint32_t i = 0; in.motionsOn != nullptr && i < in.motionsOnCount; ++i )
			{
				if ( in.motionsOn[i] == step.index )
				{
					return 1.0f;
				}
			}
			return 0.0f;
		case AnimExpr::VarKind::ItemField:
		{
			if ( in.itemBoard == nullptr || size_t( step.index ) >= in.itemBoard->size() )
			{
				return 0.0f;
			}
			const int32_t value = ( *in.itemBoard )[size_t( step.index )];
			return step.type == BoardType::Float ? BoardToFloat( value ) : step.type == BoardType::Bool ? ( value != 0 ? 1.0f : 0.0f ) : float( value );
		}
		case AnimExpr::VarKind::Status:
		case AnimExpr::VarKind::StatusRemaining:
		{
			for ( int k = 0; in.statuses != nullptr && k < kMaxStatuses; ++k )
			{
				const MotionStatus& s = in.statuses[k];
				if ( s.endTick > in.tick && s.status == step.index )
				{
					return step.kind == AnimExpr::VarKind::Status ? 1.0f : float( s.endTick - in.tick ) / float( std::max( 1u, in.tickRate ) );
				}
			}
			return 0.0f;
		}
		case AnimExpr::VarKind::TargetField:
		{
			if ( in.targetBoard == nullptr || size_t( step.index ) >= in.targetBoard->size() )
			{
				return 0.0f;
			}
			const int32_t value = ( *in.targetBoard )[size_t( step.index )];
			return step.type == BoardType::Float ? BoardToFloat( value ) : step.type == BoardType::Bool ? ( value != 0 ? 1.0f : 0.0f ) : float( value );
		}
		case AnimExpr::VarKind::TargetStatus:
			for ( int k = 0; in.targetStatuses != nullptr && k < kMaxStatuses; ++k )
			{
				if ( in.targetStatuses[k].endTick > in.tick && in.targetStatuses[k].status == step.index )
				{
					return 1.0f;
				}
			}
			return 0.0f;
		case AnimExpr::VarKind::BodyScale:
		case AnimExpr::VarKind::BodyStatic:
		{
			const uint32_t netId = step.index == AnimExpr::kTargetBody ? in.targetNetId
								   : in.board != nullptr && size_t( step.index ) < in.board->size() ? uint32_t( ( *in.board )[size_t( step.index )] )
																									: 0u;
			return in.body != nullptr && netId != 0 ? in.body( in.bodyUser, uint8_t( step.kind ), netId ) : 0.0f;
		}
		case AnimExpr::VarKind::BodyDistance:
		{
			const size_t size = in.board != nullptr ? in.board->size() : 0;
			const uint32_t netId = size_t( step.index ) < size ? uint32_t( ( *in.board )[size_t( step.index )] ) : 0u;
			if ( netId == 0 || in.bodyPoint == nullptr || in.hasAimFrom == false )
			{
				return 0.0f;
			}
			float local[3] = {};
			bool kept = true;
			for ( int k = 0; k < 3; ++k )
			{
				kept = kept && step.at[k] >= 0 && size_t( step.at[k] ) < size;
				local[k] = kept ? BoardToFloat( ( *in.board )[size_t( step.at[k] )] ) : 0.0f;
			}
			float point[3] = {};
			if ( in.bodyPoint( in.bodyUser, netId, kept ? local : nullptr, point ) == false )
			{
				return 0.0f;
			}
			const float dx = point[0] - in.aimFrom[0], dy = point[1] - in.aimFrom[1], dz = point[2] - in.aimFrom[2];
			return std::sqrt( dx * dx + dy * dy + dz * dz );
		}
		case AnimExpr::VarKind::MotionReady:
		case AnimExpr::VarKind::MotionCooldown:
		case AnimExpr::VarKind::MotionUses:
			return in.motionState != nullptr ? in.motionState( in.motionUser, step.kind, step.index ) : 0.0f;
		case AnimExpr::VarKind::UsingKind:
			for ( uint32_t i = 0; in.usingKinds != nullptr && i < in.usingCount; ++i )
			{
				if ( in.usingKinds[i] == step.index )
				{
					return 1.0f;
				}
			}
			return 0.0f;
		case AnimExpr::VarKind::CarriedKind:
			for ( uint32_t i = 0; in.carriedKinds != nullptr && i < in.carriedCount; ++i )
			{
				if ( in.carriedKinds[i] == step.index )
				{
					return 1.0f;
				}
			}
			return 0.0f;
		case AnimExpr::VarKind::HeldAction:
			if ( in.input == nullptr )
			{
				return 0.0f;
			}
			if ( step.index == kMotionActionJump )
			{
				return ( in.input->buttons & BtnJump ) != 0 ? 1.0f : 0.0f;
			}
			if ( step.index == kMotionActionSprint )
			{
				return ( in.input->buttons & BtnSprint ) != 0 ? 1.0f : 0.0f;
			}
			return step.index < kMaxActions && ( in.input->actions & ( ActionBits( 1 ) << step.index ) ) != 0 ? 1.0f : 0.0f;
		case AnimExpr::VarKind::PressedAction:
			if ( step.index == kMotionActionJump )
			{
				return ( in.pressedButtons & BtnJump ) != 0 ? 1.0f : 0.0f;
			}
			if ( step.index == kMotionActionSprint )
			{
				return ( in.pressedButtons & BtnSprint ) != 0 ? 1.0f : 0.0f;
			}
			return step.index < kMaxActions && ( in.pressedActions & ( ActionBits( 1 ) << step.index ) ) != 0 ? 1.0f : 0.0f;
		case AnimExpr::VarKind::Zero:
			return 0.0f;
	}
	return 0.0f;
}

// --- graph.cfg ------------------------------------------------------------------------------------

std::vector<std::string> SplitTabs( const std::string& line )
{
	std::vector<std::string> out;
	size_t start = 0;
	while ( true )
	{
		size_t tab = line.find( '\t', start );
		out.push_back( line.substr( start, tab == std::string::npos ? std::string::npos : tab - start ) );
		if ( tab == std::string::npos )
		{
			return out;
		}
		start = tab + 1;
	}
}

bool ToFloat( const std::string& text, float& out )
{
	return ParseAnimFloat( text.data(), text.size(), out );
}

bool ToInt( const std::string& text, int& out )
{
	if ( text.empty() || text.size() > 9 )
	{
		return false;
	}
	int value = 0;
	size_t i = 0;
	bool negative = text[0] == '-';
	if ( negative )
	{
		i = 1;
	}
	if ( i >= text.size() )
	{
		return false;
	}
	for ( ; i < text.size(); ++i )
	{
		if ( std::isdigit( static_cast<unsigned char>( text[i] ) ) == 0 )
		{
			return false;
		}
		value = value * 10 + ( text[i] - '0' );
	}
	out = negative ? -value : value;
	return true;
}

int FindState( const AnimGraphLayer& layer, const std::string& name )
{
	for ( size_t i = 0; i < layer.states.size(); ++i )
	{
		if ( layer.states[i].name == name )
		{
			return int( i );
		}
	}
	return -1;
}

// --- Running --------------------------------------------------------------------------------------

} // namespace

namespace
{

void Weights1D( const AnimGraphState& state, float blend, AnimBlendWeights& out )
{
	const auto& p = state.points;
	if ( blend <= p.front().position )
	{
		out[0] = 1.0f;
		return;
	}
	if ( blend >= p.back().position )
	{
		out[p.size() - 1] = 1.0f;
		return;
	}
	for ( size_t i = 0; i + 1 < p.size(); ++i )
	{
		float a = p[i].position, b = p[i + 1].position;
		if ( blend >= a && blend <= b )
		{
			float t = b > a ? ( blend - a ) / ( b - a ) : 0.0f;
			out[i] = 1.0f - t;
			out[i + 1] += t;
			return;
		}
	}
}

// Inside a triangle: barycentric weights. Outside them all: the closest point on any triangle's
// edge, split between that edge's ends. That is how Godot's BlendSpace2D blends.
void Weights2D( const AnimGraphState& state, float x, float y, AnimBlendWeights& out )
{
	const auto& p = state.points;
	if ( state.triangles.empty() )
	{
		// Fewer than three points: the nearest one plays.
		size_t best = 0;
		float bestDistance = 0.0f;
		for ( size_t i = 0; i < p.size(); ++i )
		{
			float dx = p[i].position - x, dy = p[i].y - y;
			float d = dx * dx + dy * dy;
			if ( i == 0 || d < bestDistance )
			{
				best = i;
				bestDistance = d;
			}
		}
		out[best] = 1.0f;
		return;
	}
	for ( const auto& t : state.triangles )
	{
		const auto& a = p[size_t( t[0] )];
		const auto& b = p[size_t( t[1] )];
		const auto& c = p[size_t( t[2] )];
		float v0x = b.position - a.position, v0y = b.y - a.y;
		float v1x = c.position - a.position, v1y = c.y - a.y;
		float v2x = x - a.position, v2y = y - a.y;
		float d00 = v0x * v0x + v0y * v0y, d01 = v0x * v1x + v0y * v1y, d11 = v1x * v1x + v1y * v1y;
		float d20 = v2x * v0x + v2y * v0y, d21 = v2x * v1x + v2y * v1y;
		float denominator = d00 * d11 - d01 * d01;
		if ( denominator == 0.0f )
		{
			continue;
		}
		float wb = ( d11 * d20 - d01 * d21 ) / denominator;
		float wc = ( d00 * d21 - d01 * d20 ) / denominator;
		float wa = 1.0f - wb - wc;
		if ( wa >= 0.0f && wb >= 0.0f && wc >= 0.0f )
		{
			out[size_t( t[0] )] += wa;
			out[size_t( t[1] )] += wb;
			out[size_t( t[2] )] += wc;
			return;
		}
	}
	float bestDistance = -1.0f;
	int bestA = 0, bestB = 0;
	float bestT = 0.0f;
	for ( const auto& t : state.triangles )
	{
		for ( int e = 0; e < 3; ++e )
		{
			int ia = t[size_t( e )], ib = t[size_t( ( e + 1 ) % 3 )];
			const auto& a = p[size_t( ia )];
			const auto& b = p[size_t( ib )];
			float ex = b.position - a.position, ey = b.y - a.y;
			float length = ex * ex + ey * ey;
			float along = length > 0.0f ? ( ( x - a.position ) * ex + ( y - a.y ) * ey ) / length : 0.0f;
			along = std::clamp( along, 0.0f, 1.0f );
			float cx = a.position + ex * along - x, cy = a.y + ey * along - y;
			float d = cx * cx + cy * cy;
			if ( bestDistance < 0.0f || d < bestDistance )
			{
				bestDistance = d;
				bestA = ia;
				bestB = ib;
				bestT = along;
			}
		}
	}
	out[size_t( bestA )] += 1.0f - bestT;
	out[size_t( bestB )] += bestT;
}

} // namespace

void AnimGraphWeights( const AnimGraphState& state, float x, float y, AnimBlendWeights& out )
{
	out.fill( 0.0f );
	if ( state.points.empty() )
	{
		return;
	}
	if ( state.blend == false || state.points.size() == 1 )
	{
		out[0] = 1.0f;
	}
	else if ( state.planar )
	{
		Weights2D( state, x, y, out );
	}
	else
	{
		Weights1D( state, x, out );
	}
}

namespace
{

// Advances a state's clock by dt. Returns true when it came round (a loop, or a blend space's
// cycle); `ended` is set when a one-shot clip is within `window` seconds of its end.
bool Advance( const AnimGraph& graph, const AnimGraphState& state, float blend, float blendY, float& time, float dt, float window,
			  bool& ended )
{
	ended = false;
	if ( state.points.empty() )
	{
		return false;
	}
	if ( state.blend )
	{
		// Phase-synced: every clip at the same fraction of its cycle, like the feet of walk and run.
		float rate = 0.0f;
		AnimBlendWeights weights;
		AnimGraphWeights( state, blend, blendY, weights );
		for ( size_t i = 0; i < state.points.size(); ++i )
		{
			float w = weights[i];
			if ( w > 0.0f )
			{
				rate += w / graph.clips[size_t( state.points[i].clip )].length;
			}
		}
		time += rate * dt;
		bool wrapped = false;
		while ( time >= 1.0f )
		{
			time -= 1.0f;
			wrapped = true;
		}
		return wrapped;
	}
	const AnimGraphClip& clip = graph.clips[size_t( state.points[0].clip )];
	time += dt;
	if ( clip.loops )
	{
		bool wrapped = false;
		while ( time >= clip.length )
		{
			time -= clip.length;
			wrapped = true;
		}
		return wrapped;
	}
	if ( time >= clip.length )
	{
		time = clip.length;
	}
	ended = time >= clip.length - window;
	return false;
}

void FireMarkers( const AnimGraph& graph, const AnimGraphState& state, float from, float to, bool wrapped, bool entered,
				  std::vector<int>& markers )
{
	if ( state.blend || state.points.empty() )
	{
		return; // markers play from single-clip states
	}
	const AnimGraphClip& clip = graph.clips[size_t( state.points[0].clip )];
	for ( const AnimGraphClip::Marker& m : clip.markers )
	{
		if ( m.event < 0 )
		{
			continue;
		}
		// Where the marker sits on the state's clock (a backward clip plays from its end).
		float at = state.points[0].backward ? clip.length - m.time : m.time;
		bool after = at > from || ( entered && at >= from );
		bool crossed = wrapped ? ( after || at <= to ) : ( after && at <= to );
		if ( crossed )
		{
			markers.push_back( m.event );
		}
	}
}

} // namespace

bool ParseAnimFloat( const char* text, size_t length, float& out )
{
	return expr::ParseFloat( text, length, out );
}

int AnimGraph::FindClip( const std::string& name ) const
{
	for ( size_t i = 0; i < clips.size(); ++i )
	{
		if ( clips[i].name == name )
		{
			return int( i );
		}
	}
	return -1;
}

bool AnimGraph::EmitsEvent( int event ) const
{
	for ( const AnimGraphClip& clip : clips )
	{
		for ( const AnimGraphClip::Marker& m : clip.markers )
		{
			if ( m.event == event && event >= 0 )
			{
				return true;
			}
		}
	}
	return false;
}

AnimGraphPacks CompileAnimPacks( const ModSchema& schema, std::string& warnings )
{
	AnimGraphPacks packs;
	for ( const AnimPackInfo& pack : schema.animPacks )
	{
		std::shared_ptr<const AnimGraph> graph;
		if ( pack.graph.empty() == false )
		{
			std::string error;
			graph = CompileAnimGraph( pack.graph, schema, error, warnings );
			if ( graph == nullptr )
			{
				warnings += "animation pack " + pack.name + ": " + error + "; ";
			}
		}
		packs.push_back( graph );
	}
	return packs;
}

bool CompileAnimExpr( const std::string& text, const ModSchema& schema, AnimExpr& out, std::string& error, std::string& warnings )
{
	ExprCompiler compiler( text, schema, out, warnings );
	return compiler.Compile( error );
}

std::shared_ptr<const AnimGraph> CompileAnimGraph( const std::string& text, const ModSchema& schema, std::string& error,
												   std::string& warnings )
{
	auto graph = std::make_shared<AnimGraph>();
	graph->text = text;
	struct PendingTransition
	{
		size_t layer;
		int line;
		std::vector<std::string> fields;
	};
	std::vector<PendingTransition> transitions;
	std::vector<std::pair<size_t, std::string>> starts;

	int lineNumber = 0;
	size_t start = 0;
	bool header = false;
	while ( start <= text.size() )
	{
		size_t end = text.find( '\n', start );
		std::string line = text.substr( start, end == std::string::npos ? std::string::npos : end - start );
		start = end == std::string::npos ? text.size() + 1 : end + 1;
		++lineNumber;
		if ( line.empty() == false && line.back() == '\r' )
		{
			line.pop_back();
		}
		if ( line.empty() || line[0] == '#' )
		{
			continue;
		}
		std::vector<std::string> f = SplitTabs( line );
		auto fail = [&]( const std::string& why ) {
			error = "graph.cfg line " + std::to_string( lineNumber ) + ": " + why;
			return nullptr;
		};
		const std::string& kind = f[0];
		if ( header == false )
		{
			if ( kind != "cinderbox_graph" || f.size() < 2 || f[1] != "1" )
			{
				return fail( "not a version 1 graph" );
			}
			header = true;
			continue;
		}
		if ( kind == "clip" )
		{
			AnimGraphClip clip;
			if ( f.size() < 4 || ToFloat( f[2], clip.length ) == false )
			{
				return fail( "clip needs a name, a length and a loop flag" );
			}
			clip.name = f[1];
			clip.length = std::max( clip.length, kMinClipLength );
			clip.loops = f[3] == "1";
			if ( graph->FindClip( clip.name ) >= 0 )
			{
				return fail( "clip '" + clip.name + "' twice" );
			}
			graph->clips.push_back( std::move( clip ) );
		}
		else if ( kind == "marker" )
		{
			int clip = f.size() >= 4 ? graph->FindClip( f[1] ) : -1;
			AnimGraphClip::Marker marker;
			if ( clip < 0 || ToFloat( f[2], marker.time ) == false )
			{
				return fail( "marker needs a known clip, a time and a name" );
			}
			marker.name = f[3];
			marker.event = schema.FindEvent( marker.name );
			graph->clips[size_t( clip )].markers.push_back( marker );
		}
		else if ( kind == "layer" )
		{
			if ( f.size() < 2 || graph->layers.size() >= size_t( kLayerLimit ) )
			{
				return fail( "a layer needs a name, and there are at most " + std::to_string( kLayerLimit ) );
			}
			AnimGraphLayer layer;
			layer.name = f[1];
			graph->layers.push_back( std::move( layer ) );
		}
		else if ( graph->layers.empty() )
		{
			return fail( "'" + kind + "' before any layer" );
		}
		else if ( kind == "add" )
		{
			graph->layers.back().additive = true;
		}
		else if ( kind == "shot" )
		{
			AnimGraphLayer& layer = graph->layers.back();
			std::string why;
			if ( f.size() < 4 || ToFloat( f[1], layer.fadeIn ) == false || ToFloat( f[2], layer.fadeOut ) == false )
			{
				return fail( "shot needs a fade in, a fade out and a request" );
			}
			if ( CompileAnimExpr( f[3], schema, layer.request, why, warnings ) == false )
			{
				return fail( why );
			}
			layer.shot = true;
			layer.fadeIn = std::max( layer.fadeIn, 0.0f );
			layer.fadeOut = std::max( layer.fadeOut, 0.0f );
		}
		else if ( kind == "mask" )
		{
			graph->layers.back().mask.assign( f.begin() + 1, f.end() );
		}
		else if ( kind == "weight" )
		{
			std::string why;
			if ( CompileAnimExpr( f.size() > 1 ? f[1] : "", schema, graph->layers.back().weight, why, warnings ) == false )
			{
				return fail( why );
			}
		}
		else if ( kind == "state" )
		{
			AnimGraphLayer& layer = graph->layers.back();
			if ( f.size() < 4 || int( layer.states.size() ) >= kMaxGraphStates || FindState( layer, f[1] ) >= 0 )
			{
				return fail( "bad or repeated state, or too many states (at most " + std::to_string( kMaxGraphStates ) + ")" );
			}
			AnimGraphState state;
			state.name = f[1];
			if ( f[2] == "clip" )
			{
				int clip = graph->FindClip( f[3] );
				if ( clip < 0 )
				{
					return fail( "state '" + state.name + "' plays an unknown clip '" + f[3] + "'" );
				}
				state.points.push_back( { 0.0f, 0.0f, clip, f.size() > 4 && f[4] == "1" } );
			}
			else if ( f[2] == "blend" )
			{
				state.blend = true;
				std::string why;
				if ( CompileAnimExpr( f[3], schema, state.input, why, warnings ) == false )
				{
					return fail( why );
				}
			}
			else if ( f[2] == "blend2d" )
			{
				state.blend = true;
				state.planar = true;
				std::string why;
				if ( f.size() < 5 || CompileAnimExpr( f[3], schema, state.input, why, warnings ) == false ||
					 CompileAnimExpr( f[4], schema, state.inputY, why, warnings ) == false )
				{
					return fail( why.empty() ? std::string( "a 2D blend state needs two inputs" ) : why );
				}
			}
			else
			{
				return fail( "state kind '" + f[2] + "'" );
			}
			layer.states.push_back( std::move( state ) );
		}
		else if ( kind == "point" )
		{
			AnimGraphLayer& layer = graph->layers.back();
			AnimGraphState::Point point;
			if ( layer.states.empty() || layer.states.back().blend == false || f.size() < 3 ||
				 ToFloat( f[1], point.position ) == false || ( point.clip = graph->FindClip( f[2] ) ) < 0 )
			{
				return fail( "point needs a blend state before it, a position and a known clip" );
			}
			point.backward = f.size() > 3 && f[3] == "1";
			layer.states.back().points.push_back( point );
		}
		else if ( kind == "point2" )
		{
			AnimGraphLayer& layer = graph->layers.back();
			AnimGraphState::Point point;
			if ( layer.states.empty() || layer.states.back().planar == false || f.size() < 4 || ToFloat( f[1], point.position ) == false ||
				 ToFloat( f[2], point.y ) == false || ( point.clip = graph->FindClip( f[3] ) ) < 0 )
			{
				return fail( "point2 needs a 2D blend state before it, x, y and a known clip" );
			}
			point.backward = f.size() > 4 && f[4] == "1";
			layer.states.back().points.push_back( point );
		}
		else if ( kind == "triangle" )
		{
			AnimGraphLayer& layer = graph->layers.back();
			std::array<int, 3> t{};
			if ( layer.states.empty() || layer.states.back().planar == false || f.size() < 4 || ToInt( f[1], t[0] ) == false ||
				 ToInt( f[2], t[1] ) == false || ToInt( f[3], t[2] ) == false )
			{
				return fail( "triangle needs a 2D blend state before it and three point numbers" );
			}
			layer.states.back().triangles.push_back( t );
		}
		else if ( kind == "speed" )
		{
			AnimGraphLayer& layer = graph->layers.back();
			std::string why;
			if ( layer.states.empty() )
			{
				return fail( "speed needs a state before it" );
			}
			if ( CompileAnimExpr( f.size() > 1 ? f[1] : "", schema, layer.states.back().speed, why, warnings ) == false )
			{
				return fail( why );
			}
		}
		else if ( kind == "start" )
		{
			starts.push_back( { graph->layers.size() - 1, f.size() > 1 ? f[1] : "" } );
		}
		else if ( kind == "transition" )
		{
			transitions.push_back( { graph->layers.size() - 1, lineNumber, f } );
		}
		else
		{
			return fail( "unknown line '" + kind + "'" );
		}
	}
	if ( header == false || graph->layers.empty() )
	{
		error = "graph.cfg has no layers";
		return nullptr;
	}
	if ( graph->layers[0].shot || graph->layers[0].additive )
	{
		error = "the first layer is the base: it cannot be a one-shot or added";
		return nullptr;
	}

	for ( const auto& [layerIndex, name] : starts )
	{
		AnimGraphLayer& layer = graph->layers[layerIndex];
		layer.start = FindState( layer, name );
		if ( layer.start < 0 )
		{
			error = "layer '" + layer.name + "' starts in an unknown state '" + name + "'";
			return nullptr;
		}
	}
	for ( const PendingTransition& t : transitions )
	{
		AnimGraphLayer& layer = graph->layers[t.layer];
		const auto& f = t.fields;
		int from = f.size() >= 7 ? FindState( layer, f[1] ) : -1;
		AnimGraphTransition transition;
		transition.to = f.size() >= 7 ? FindState( layer, f[2] ) : -1;
		if ( from < 0 || transition.to < 0 || ToInt( f[3], transition.priority ) == false || ToFloat( f[4], transition.xfade ) == false ||
			 ( f[5] != "immediate" && f[5] != "at_end" ) )
		{
			error = "graph.cfg line " + std::to_string( t.line ) + ": transition needs two states of its layer, a priority, a crossfade and a switch mode";
			return nullptr;
		}
		transition.xfade = std::max( transition.xfade, 0.0f );
		transition.atEnd = f[5] == "at_end";
		// The crossfade's curve: its samples, with commas between them.
		for ( size_t at = 0; f.size() > 8 && at < f[8].size(); )
		{
			const size_t comma = f[8].find( ',', at );
			const size_t stop = comma == std::string::npos ? f[8].size() : comma;
			float v = 0.0f;
			if ( ParseAnimFloat( f[8].data() + at, stop - at, v ) == false )
			{
				error = "graph.cfg line " + std::to_string( t.line ) + ": a crossfade curve is numbers with commas between them";
				return nullptr;
			}
			transition.curve.push_back( std::clamp( v, 0.0f, 1.0f ) );
			at = stop + 1;
		}
		if ( transition.curve.size() == 1 )
		{
			transition.curve.clear(); // (one sample says nothing about a fade)
		}
		std::string why;
		if ( CompileAnimExpr( f.size() > 7 ? f[7] : "", schema, transition.condition, why, warnings ) == false )
		{
			error = "graph.cfg line " + std::to_string( t.line ) + ": " + why;
			return nullptr;
		}
		layer.states[size_t( from )].transitions.push_back( std::move( transition ) );
	}
	for ( AnimGraphLayer& layer : graph->layers )
	{
		if ( layer.states.empty() )
		{
			error = "layer '" + layer.name + "' has no states";
			return nullptr;
		}
		if ( layer.shot && ( layer.states.size() != 1 || layer.states[0].transitions.empty() == false ) )
		{
			error = "one-shot layer '" + layer.name + "' plays one state, with no transitions";
			return nullptr;
		}
		for ( AnimGraphState& state : layer.states )
		{
			if ( state.points.empty() || state.points.size() > size_t( kMaxBlendPoints ) )
			{
				error = "state '" + state.name + "' has no clips, or more than " + std::to_string( kMaxBlendPoints );
				return nullptr;
			}
			for ( const auto& t : state.triangles )
			{
				for ( int i : t )
				{
					if ( i < 0 || size_t( i ) >= state.points.size() )
					{
						error = "state '" + state.name + "' has a triangle with a point it does not have";
						return nullptr;
					}
				}
			}
			if ( state.planar == false )
			{
				// A 1D space's points in order (a 2D space's triangles refer to them as declared).
				std::stable_sort( state.points.begin(), state.points.end(),
								  []( const AnimGraphState::Point& a, const AnimGraphState::Point& b ) { return a.position < b.position; } );
			}
			// Godot tries lower priorities first; equal ones keep their order.
			std::stable_sort( state.transitions.begin(), state.transitions.end(),
							  []( const AnimGraphTransition& a, const AnimGraphTransition& b ) { return a.priority < b.priority; } );
		}
	}
	// An event that leads into a state starts it over when the layer is already there.
	for ( AnimGraphLayer& layer : graph->layers )
	{
		for ( size_t from = 0; from < layer.states.size(); ++from )
		{
			for ( const AnimGraphTransition& t : layer.states[from].transitions )
			{
				bool onEvent = false;
				for ( const AnimExpr::Step& step : t.condition.steps )
				{
					onEvent |= step.op == AnimExpr::Op::Var && step.kind == AnimExpr::VarKind::Event;
				}
				if ( onEvent == false || t.atEnd || size_t( t.to ) == from )
				{
					continue;
				}
				std::vector<AnimGraphTransition>& restarts = layer.states[size_t( t.to )].restarts;
				bool have = false;
				for ( const AnimGraphTransition& r : restarts )
				{
					have |= r.condition.text == t.condition.text;
				}
				if ( have == false )
				{
					restarts.push_back( t );
				}
			}
		}
	}
	for ( const AnimGraphClip& clip : graph->clips )
	{
		for ( const AnimGraphClip::Marker& m : clip.markers )
		{
			if ( m.event < 0 && warnings.find( "'" + m.name + "'" ) == std::string::npos )
			{
				warnings += "marker '" + m.name + "' on " + clip.name + " emits nothing (no mod declares that event); ";
			}
		}
	}
	return graph;
}

float SampleAnimCurve( const AnimCurve& curve, float x )
{
	const size_t count = curve.samples.size();
	if ( count == 0 )
	{
		return 0.0f;
	}
	if ( count == 1 || curve.max <= curve.min )
	{
		return curve.samples.front();
	}
	// (Not a NaN's way: a comparison that fails goes to the start.)
	float t = ( x - curve.min ) / ( curve.max - curve.min );
	t = t > 0.0f ? ( t < 1.0f ? t : 1.0f ) : 0.0f;
	float at = t * float( count - 1 );
	size_t i = std::min( size_t( at ), count - 2 );
	float f = at - float( i );
	return curve.samples[i] + ( curve.samples[i + 1] - curve.samples[i] ) * f;
}

void SetAnimCurveNames( const std::vector<AnimCurve>* curves )
{
	t_curveNames = curves;
}

float EvaluateAnimExpr( const AnimExpr& expr, const AnimGraphInputs& in, float stateTime )
{
	float stack[kMaxExprStack];
	int top = 0;
	for ( const AnimExpr::Step& s : expr.steps )
	{
		switch ( s.op )
		{
			case AnimExpr::Op::Const:
				stack[top++] = s.value;
				continue;
			case AnimExpr::Op::Var:
				stack[top++] = ReadVar( s, in, stateTime );
				continue;
			case AnimExpr::Op::Not:
				stack[top - 1] = stack[top - 1] != 0.0f ? 0.0f : 1.0f;
				continue;
			case AnimExpr::Op::Negate:
				stack[top - 1] = -stack[top - 1];
				continue;
			case AnimExpr::Op::Curve:
				stack[top - 1] =
					in.curves != nullptr && s.index < in.curves->size() ? SampleAnimCurve( ( *in.curves )[s.index], stack[top - 1] ) : 0.0f;
				continue;
			default:
				break;
		}
		float b = stack[--top];
		float a = stack[top - 1];
		float r = 0.0f;
		switch ( s.op )
		{
			case AnimExpr::Op::Add:
				r = a + b;
				break;
			case AnimExpr::Op::Sub:
				r = a - b;
				break;
			case AnimExpr::Op::Mul:
				r = a * b;
				break;
			case AnimExpr::Op::Div:
				r = b != 0.0f ? a / b : 0.0f;
				break;
			case AnimExpr::Op::Less:
				r = a < b ? 1.0f : 0.0f;
				break;
			case AnimExpr::Op::LessEqual:
				r = a <= b ? 1.0f : 0.0f;
				break;
			case AnimExpr::Op::Greater:
				r = a > b ? 1.0f : 0.0f;
				break;
			case AnimExpr::Op::GreaterEqual:
				r = a >= b ? 1.0f : 0.0f;
				break;
			case AnimExpr::Op::Equal:
				r = a == b ? 1.0f : 0.0f;
				break;
			case AnimExpr::Op::NotEqual:
				r = a != b ? 1.0f : 0.0f;
				break;
			case AnimExpr::Op::And:
				r = ( a != 0.0f && b != 0.0f ) ? 1.0f : 0.0f;
				break;
			case AnimExpr::Op::Or:
				r = ( a != 0.0f || b != 0.0f ) ? 1.0f : 0.0f;
				break;
			default:
				break;
		}
		stack[top - 1] = r;
	}
	return top > 0 ? stack[top - 1] : 0.0f;
}

int OverlayLayerOf( const AnimGraph& character, const AnimGraph& pack, int nth )
{
	for ( size_t i = 0; i < pack.layers.size(); ++i )
	{
		bool known = false;
		for ( const AnimGraphLayer& own : character.layers )
		{
			known |= own.name == pack.layers[i].name;
		}
		if ( known == false && nth-- == 0 )
		{
			return int( i );
		}
	}
	return -1;
}

int OverlayCount( const AnimGraph& character, const AnimGraph& pack )
{
	int count = 0;
	while ( OverlayLayerOf( character, pack, count ) >= 0 )
	{
		++count;
	}
	return count;
}

const AnimGraphLayer& ResolveLayer( const AnimGraph& character, const AnimGraphPacks& packs, size_t l, uint8_t source,
									const AnimGraph*& owner, int nth )
{
	owner = &character;
	if ( l >= character.layers.size() )
	{
		static const AnimGraphLayer kNothing;
		if ( source == 0 || size_t( source - 1 ) >= packs.size() || !packs[size_t( source - 1 )] )
		{
			return kNothing;
		}
		const AnimGraph& pack = *packs[size_t( source - 1 )];
		int overlay = OverlayLayerOf( character, pack, nth );
		if ( overlay < 0 )
		{
			return kNothing;
		}
		owner = &pack;
		return pack.layers[size_t( overlay )];
	}
	const AnimGraphLayer& own = character.layers[l];
	if ( source == 0 || size_t( source - 1 ) >= packs.size() || !packs[size_t( source - 1 )] )
	{
		return own;
	}
	const AnimGraph& pack = *packs[size_t( source - 1 )];
	for ( const AnimGraphLayer& layer : pack.layers )
	{
		if ( layer.name == own.name )
		{
			owner = &pack;
			return layer;
		}
	}
	return own;
}

namespace
{

bool LayerReads( const AnimGraphLayer& layer, AnimExpr::VarKind kind, int index )
{
	auto reads = [&]( const AnimExpr& expr ) {
		for ( const AnimExpr::Step& step : expr.steps )
		{
			if ( step.op == AnimExpr::Op::Var && step.kind == kind && int( step.index ) == index )
			{
				return true;
			}
		}
		return false;
	};
	if ( reads( layer.weight ) )
	{
		return true;
	}
	for ( const AnimGraphState& state : layer.states )
	{
		if ( reads( state.input ) || reads( state.inputY ) )
		{
			return true;
		}
		for ( const AnimGraphTransition& t : state.transitions )
		{
			if ( reads( t.condition ) )
			{
				return true;
			}
		}
	}
	return false;
}

} // namespace

bool UpperLayersRead( const AnimGraph& character, const AnimGraphPacks& packs, AnimExpr::VarKind kind, int index )
{
	if ( character.UpperLayersRead( kind, index ) )
	{
		return true;
	}
	const std::string base = character.layers.empty() ? std::string() : character.layers[0].name;
	for ( const auto& pack : packs )
	{
		for ( const AnimGraphLayer& layer : pack ? pack->layers : std::vector<AnimGraphLayer>{} )
		{
			if ( layer.name != base && LayerReads( layer, kind, index ) )
			{
				return true;
			}
		}
	}
	return false;
}

bool AnimGraph::Reads( AnimExpr::VarKind kind, int index ) const
{
	auto reads = [&]( const AnimExpr& expr ) {
		return std::any_of( expr.steps.begin(), expr.steps.end(),
							[&]( const AnimExpr::Step& s ) { return s.op == AnimExpr::Op::Var && s.kind == kind && int( s.index ) == index; } );
	};
	for ( const AnimGraphLayer& layer : layers )
	{
		if ( LayerReads( layer, kind, index ) || reads( layer.request ) )
		{
			return true;
		}
		for ( const AnimGraphState& state : layer.states )
		{
			if ( reads( state.speed ) ||
				 std::any_of( state.restarts.begin(), state.restarts.end(), [&]( const AnimGraphTransition& t ) { return reads( t.condition ); } ) )
			{
				return true;
			}
		}
	}
	return false;
}

bool AnimGraph::UpperLayersRead( AnimExpr::VarKind kind, int index ) const
{
	auto reads = [&]( const AnimExpr& expr ) {
		for ( const AnimExpr::Step& step : expr.steps )
		{
			if ( step.op == AnimExpr::Op::Var && step.kind == kind && int( step.index ) == index )
			{
				return true;
			}
		}
		return false;
	};
	for ( size_t l = 1; l < layers.size(); ++l )
	{
		if ( reads( layers[l].weight ) || reads( layers[l].request ) )
		{
			return true;
		}
		for ( const AnimGraphState& state : layers[l].states )
		{
			if ( reads( state.input ) || reads( state.inputY ) || reads( state.speed ) )
			{
				return true;
			}
			for ( const AnimGraphTransition& t : state.transitions )
			{
				if ( reads( t.condition ) )
				{
					return true;
				}
			}
		}
	}
	return false;
}

namespace
{

// A OneShot's layer: fired on the request's rising edge, played once, faded in and out.
void UpdateShot( const AnimGraph& graph, const AnimGraphLayer& layer, AnimGraphLayerState& L, const AnimGraphInputs& in, float dt,
				 std::vector<int>& markers )
{
	const AnimGraphState& state = layer.states[0];
	const bool request = EvaluateAnimExpr( layer.request, in, L.stateTime ) != 0.0f;
	const bool fired = request && L.previousBlendY == 0.0f;
	L.previousBlendY = request ? 1.0f : 0.0f;
	L.state = L.previous = 0;
	L.fadeLength = 0.0f;
	if ( fired )
	{
		L.previousBlend = 1.0f; // playing, from the start (a shot already playing starts over)
		L.time = 0.0f;
		L.stateTime = 0.0f;
	}
	if ( L.previousBlend == 0.0f )
	{
		L.weight = 0.0f;
		return;
	}
	if ( state.blend )
	{
		L.blend = EvaluateAnimExpr( state.input, in, L.stateTime );
		L.blendY = state.planar ? EvaluateAnimExpr( state.inputY, in, L.stateTime ) : 0.0f;
	}
	const bool entered = L.stateTime == 0.0f;
	const float before = L.time;
	const float speed = AnimStateSpeed( state, in, L.stateTime );
	bool ended = false;
	const bool wrapped = Advance( graph, state, L.blend, L.blendY, L.time, dt * speed, 0.0f, ended );
	L.stateTime = std::min( L.stateTime + dt, kMaxStateTime );
	FireMarkers( graph, state, before, L.time, wrapped, entered, markers );
	// Once through: the clip's end (a looping one's first round, a blend space's cycle).
	const float length = state.blend ? 1.0f : graph.clips[size_t( state.points[0].clip )].length;
	if ( wrapped || ( state.blend == false && L.time >= length ) )
	{
		L.previousBlend = 0.0f;
		L.weight = 0.0f;
		L.time = 0.0f;
		return;
	}
	// In over fadeIn (from wherever it was: a shot fired again does not drop out), out over the
	// last fadeOut seconds at its speed.
	const float rise = layer.fadeIn > 0.0f ? L.weight + dt / layer.fadeIn : 1.0f;
	float left = 1.0f;
	if ( layer.fadeOut > 0.0f )
	{
		const float secondsLeft = state.blend ? 1.0f : ( speed > 0.0f ? ( length - L.time ) / speed : layer.fadeOut );
		left = secondsLeft / layer.fadeOut;
	}
	L.weight = std::clamp( std::min( rise, left ), 0.0f, 1.0f );
}

} // namespace

float AnimStateSpeed( const AnimGraphState& state, const AnimGraphInputs& inputs, float stateTime )
{
	return state.speed.Empty() ? 1.0f : std::clamp( EvaluateAnimExpr( state.speed, inputs, stateTime ), 0.0f, kMaxStateSpeed );
}

float AnimGraphFadeIn( const AnimGraphLayer& layer, const AnimGraphLayerState& L )
{
	if ( L.fadeLength <= 0.0f )
	{
		return 1.0f;
	}
	const float t = std::min( L.stateTime / L.fadeLength, 1.0f );
	if ( L.state >= layer.states.size() || L.previous >= layer.states.size() )
	{
		return t;
	}
	// The transition that started this fade: from the state before, or a restart of this one.
	const std::vector<AnimGraphTransition>& from = L.previous == L.state ? layer.states[L.state].restarts : layer.states[L.previous].transitions;
	for ( const AnimGraphTransition& transition : from )
	{
		if ( ( L.previous == L.state || size_t( transition.to ) == L.state ) && transition.xfade == L.fadeLength )
		{
			const std::vector<float>& c = transition.curve;
			if ( c.size() < 2 )
			{
				return t;
			}
			const float at = t * float( c.size() - 1 );
			const size_t i = std::min( size_t( at ), c.size() - 2 );
			return c[i] + ( c[i + 1] - c[i] ) * ( at - float( i ) );
		}
	}
	return t;
}

uint8_t AnimGraphVia( const AnimGraphLayer& layer, const AnimGraphLayerState& L )
{
	if ( L.fadeLength <= 0.0f || L.state >= layer.states.size() || L.previous >= layer.states.size() )
	{
		return 0xFF;
	}
	// (As AnimGraphFadeIn finds it: a restart of this state, or a transition from the one before.)
	if ( L.previous == L.state )
	{
		const std::vector<AnimGraphTransition>& restarts = layer.states[L.state].restarts;
		for ( size_t i = 0; i < restarts.size() && i < 0x7F; ++i )
		{
			if ( restarts[i].xfade == L.fadeLength )
			{
				return uint8_t( 0x80 | i );
			}
		}
		return 0xFF;
	}
	const std::vector<AnimGraphTransition>& from = layer.states[L.previous].transitions;
	for ( size_t i = 0; i < from.size() && i < 0x7F; ++i )
	{
		if ( size_t( from[i].to ) == L.state && from[i].xfade == L.fadeLength )
		{
			return uint8_t( i );
		}
	}
	return 0xFF;
}

float AnimGraphViaFade( const AnimGraphLayer& layer, uint8_t state, uint8_t previous, uint8_t via )
{
	if ( via == 0xFF || state >= layer.states.size() || previous >= layer.states.size() )
	{
		return 0.0f;
	}
	const std::vector<AnimGraphTransition>& list = ( via & 0x80 ) ? layer.states[state].restarts : layer.states[previous].transitions;
	const size_t i = via & 0x7F;
	return i < list.size() ? list[i].xfade : 0.0f;
}

namespace
{

// The most a layer that follows another simulation's catches up at once (a far puppet's late news).
constexpr uint32_t kMostCatchUpTicks = 240;

// A OneShot's layer as another simulation says it plays (UpdateShot, with the shot fired where
// `stamp` says instead of by its request).
void FollowShot( const AnimGraph& graph, const AnimGraphLayer& layer, AnimGraphLayerState& L, const AnimGraphInputs& in, float dt,
				 std::vector<int>& markers, const PuppetLayer& stamp )
{
	const AnimGraphState& state = layer.states[0];
	L.state = L.previous = 0;
	L.fadeLength = 0.0f;
	const bool plays = stamp.state != 0xFF && stamp.via == 1 && stamp.start <= in.tick;
	const uint32_t ago = plays ? in.tick - stamp.start : 0; // (its clock at the end of this tick, in ticks)
	const bool playing = L.previousBlend != 0.0f;
	const bool fired = plays && ( playing == false || uint32_t( std::lround( L.stateTime / dt ) ) + 1 != ago );
	if ( fired == false && stamp.state != 0xFF && stamp.via == 0 && playing )
	{
		L.previousBlend = 0.0f; // (over there: over here too)
		L.weight = 0.0f;
		L.time = 0.0f;
		return;
	}
	const float length = state.blend ? 1.0f : graph.clips[size_t( state.points[0].clip )].length;
	if ( fired )
	{
		L.previousBlend = 1.0f;
		L.time = 0.0f;
		L.stateTime = 0.0f;
		L.weight = 0.0f;
		for ( uint32_t k = 1; k < ago && k < kMostCatchUpTicks; ++k )
		{
			bool ended = false;
			const bool wrapped = Advance( graph, state, L.blend, L.blendY, L.time, dt * AnimStateSpeed( state, in, L.stateTime ), 0.0f, ended );
			L.stateTime = std::min( L.stateTime + dt, kMaxStateTime );
			L.weight = layer.fadeIn > 0.0f ? std::min( 1.0f, L.weight + dt / layer.fadeIn ) : 1.0f;
			if ( wrapped || ( state.blend == false && L.time >= length ) )
			{
				L.previousBlend = 0.0f;
				L.weight = 0.0f;
				L.time = 0.0f;
				return;
			}
		}
	}
	if ( L.previousBlend == 0.0f )
	{
		L.weight = 0.0f;
		return;
	}
	if ( state.blend )
	{
		L.blend = EvaluateAnimExpr( state.input, in, L.stateTime );
		L.blendY = state.planar ? EvaluateAnimExpr( state.inputY, in, L.stateTime ) : 0.0f;
	}
	const bool entered = L.stateTime == 0.0f;
	const float before = L.time;
	const float speed = AnimStateSpeed( state, in, L.stateTime );
	bool ended = false;
	const bool wrapped = Advance( graph, state, L.blend, L.blendY, L.time, dt * speed, 0.0f, ended );
	L.stateTime = std::min( L.stateTime + dt, kMaxStateTime );
	FireMarkers( graph, state, before, L.time, wrapped, entered, markers );
	if ( wrapped || ( state.blend == false && L.time >= length ) )
	{
		L.previousBlend = 0.0f;
		L.weight = 0.0f;
		L.time = 0.0f;
		return;
	}
	const float rise = layer.fadeIn > 0.0f ? L.weight + dt / layer.fadeIn : 1.0f;
	float left = 1.0f;
	if ( layer.fadeOut > 0.0f )
	{
		const float secondsLeft = state.blend ? 1.0f : ( speed > 0.0f ? ( length - L.time ) / speed : layer.fadeOut );
		left = secondsLeft / layer.fadeOut;
	}
	L.weight = std::clamp( std::min( rise, left ), 0.0f, 1.0f );
}

// A layer that follows another simulation's (`stamp`), after this tick's advance: when that one's
// state is not the one here, or began on another tick, this one takes it, as it began there and
// caught up to now (its clock from then; fading from the state it was in, if that is the one).
void FollowLayer( const AnimGraph& graph, const AnimGraphLayer& layer, AnimGraphLayerState& L, AnimGraphInputs& in, float dt,
				  const PuppetLayer& stamp )
{
	if ( stamp.state == 0xFF || stamp.state >= layer.states.size() || stamp.start > in.tick )
	{
		return;
	}
	// (Begun long ago, start 0: in that state, whatever its clock says.)
	const bool longAgo = stamp.start == 0;
	const uint32_t ago = longAgo ? kMostCatchUpTicks : in.tick - stamp.start;
	if ( L.state == stamp.state && ( longAgo || uint32_t( std::lround( L.stateTime / dt ) ) == ago ) )
	{
		return;
	}
	const uint8_t previous = stamp.previous < layer.states.size() ? stamp.previous : stamp.state;
	const bool fromHere = L.state == previous;
	const AnimGraphState& next = layer.states[stamp.state];
	const AnimGraphState& fading = layer.states[previous];
	L.previousTime = fromHere ? L.time : 0.0f;
	L.previousBlend = fromHere ? L.blend : ( fading.blend ? EvaluateAnimExpr( fading.input, in, 0.0f ) : 0.0f );
	L.previousBlendY = fromHere ? L.blendY : ( fading.planar ? EvaluateAnimExpr( fading.inputY, in, 0.0f ) : 0.0f );
	L.previous = previous;
	L.state = stamp.state;
	L.time = 0.0f;
	L.stateTime = 0.0f;
	L.fadeLength = AnimGraphViaFade( layer, stamp.state, previous, stamp.via );
	L.blend = next.blend ? EvaluateAnimExpr( next.input, in, 0.0f ) : 0.0f;
	L.blendY = next.planar ? EvaluateAnimExpr( next.inputY, in, 0.0f ) : 0.0f;
	for ( uint32_t k = 0; k < ago && k < kMostCatchUpTicks; ++k )
	{
		bool ended = false;
		Advance( graph, next, L.blend, L.blendY, L.time, dt * AnimStateSpeed( next, in, L.stateTime ), 0.0f, ended );
		if ( L.stateTime < L.fadeLength )
		{
			Advance( graph, fading, L.previousBlend, L.previousBlendY, L.previousTime, dt * AnimStateSpeed( fading, in, L.stateTime ), 0.0f,
					 ended );
		}
		L.stateTime = std::min( L.stateTime + dt, kMaxStateTime );
	}
	// (Past the most it catches up: its clock where it would be.)
	L.stateTime = std::min( float( ago ) * dt, kMaxStateTime );
}

} // namespace

void UpdateAnimGraph( AnimState& s, const AnimGraph& character, const AnimGraphPacks& packs, AnimGraphInputs& in, float dt,
					  std::vector<int>& markers, const PuppetLayer* follow, size_t followCount )
{
	in.state = &s;
	// (All the layers at once: a layer is held by reference below, and the list must not move.)
	// (Only as many as the state has room for: a simulation's state is sized by its config.)
	size_t slots = std::min( LayerSlots( character ), std::max( s.graph.size(), character.layers.size() ) );
	if ( s.graph.size() < slots )
	{
		s.graph.resize( slots );
	}
	for ( size_t l = 0; l < slots; ++l )
	{
		AnimGraphLayerState& L = s.graph[l];
		// Following another simulation's layers (a puppet, M254): their states and when they began
		// are its, never this one's transitions; everything else (clocks, blends, weights) runs here.
		const PuppetLayer* stamp = follow != nullptr && l < followCount ? &follow[l] : nullptr;
		if ( stamp != nullptr && stamp->state != 0xFF && stamp->source != L.source )
		{
			L = AnimGraphLayerState{};
			L.source = stamp->source; // (another pack's layer there: from its start, then as it is)
		}
		const AnimGraph* owner = nullptr;
		const AnimGraphLayer& layer = ResolveLayer( character, packs, l, L.source, owner, OverlayNth( character, s.graph, l ) );
		const AnimGraph& graph = *owner; // the clips this layer plays
		if ( layer.states.empty() )
		{
			// An overlay slot no pack fills: nothing plays, and it starts over when one does.
			L.started = 0;
			L.weight = 0.0f;
			continue;
		}
		if ( L.started == 0 || L.state >= layer.states.size() || L.previous >= layer.states.size() )
		{
			uint8_t source = L.source;
			L = AnimGraphLayerState{};
			L.source = source;
			L.started = 1;
			L.state = L.previous = uint8_t( layer.start );
			const AnimGraphState& first = layer.states[size_t( layer.start )];
			L.blend = L.previousBlend = first.blend ? EvaluateAnimExpr( first.input, in, 0.0f ) : 0.0f;
			L.blendY = L.previousBlendY = first.planar ? EvaluateAnimExpr( first.inputY, in, 0.0f ) : 0.0f;
			L.weight = ( l == 0 || layer.weight.Empty() ) ? 1.0f : std::clamp( EvaluateAnimExpr( layer.weight, in, 0.0f ), 0.0f, 1.0f );
		}

		if ( layer.shot )
		{
			if ( stamp != nullptr )
			{
				FollowShot( graph, layer, L, in, dt, markers, *stamp );
			}
			else
			{
				UpdateShot( graph, layer, L, in, dt, markers );
			}
			continue;
		}
		// The layer's weight eases toward its expression, like a stance fading in.
		if ( l > 0 )
		{
			float target = layer.weight.Empty() ? 1.0f : std::clamp( EvaluateAnimExpr( layer.weight, in, L.stateTime ), 0.0f, 1.0f );
			float step = dt / kStanceFadeSeconds;
			L.weight += std::clamp( target - L.weight, -step, step );
		}

		const AnimGraphState& state = layer.states[L.state];
		if ( state.blend )
		{
			L.blend = EvaluateAnimExpr( state.input, in, L.stateTime );
			L.blendY = state.planar ? EvaluateAnimExpr( state.inputY, in, L.stateTime ) : 0.0f;
		}
		bool entered = L.stateTime == 0.0f;
		float before = L.time;
		bool ended = false, previousEnded = false;
		const float speed = AnimStateSpeed( state, in, L.stateTime );
		bool wrapped = Advance( graph, state, L.blend, L.blendY, L.time, dt * speed, 0.0f, ended );
		if ( L.stateTime < L.fadeLength )
		{
			const AnimGraphState& fading = layer.states[L.previous];
			Advance( graph, fading, L.previousBlend, L.previousBlendY, L.previousTime, dt * AnimStateSpeed( fading, in, L.stateTime ), 0.0f,
					 previousEnded );
		}
		L.stateTime = std::min( L.stateTime + dt, kMaxStateTime );
		FireMarkers( graph, state, before, L.time, wrapped, entered, markers );
		if ( stamp != nullptr )
		{
			FollowLayer( graph, layer, L, in, dt, *stamp );
			continue;
		}

		bool switched = false;
		for ( const AnimGraphTransition& t : state.transitions )
		{
			if ( t.atEnd )
			{
				bool ready = wrapped;
				if ( state.blend == false && graph.clips[size_t( state.points[0].clip )].loops == false )
				{
					float length = graph.clips[size_t( state.points[0].clip )].length;
					ready = L.time >= length - t.xfade * speed; // (the fade in real seconds, the clip on its own clock)
				}
				if ( ready == false )
				{
					continue;
				}
			}
			if ( t.condition.Empty() == false && EvaluateAnimExpr( t.condition, in, L.stateTime ) == 0.0f )
			{
				continue;
			}
			const AnimGraphState& next = layer.states[size_t( t.to )];
			L.previous = L.state;
			L.previousTime = L.time;
			L.previousBlend = L.blend;
			L.previousBlendY = L.blendY;
			L.state = uint8_t( t.to );
			L.time = 0.0f; // the state starts over (Godot's reset; this has no memory of where it was)
			L.stateTime = 0.0f;
			L.fadeLength = t.xfade;
			L.blend = next.blend ? EvaluateAnimExpr( next.input, in, 0.0f ) : 0.0f;
			L.blendY = next.planar ? EvaluateAnimExpr( next.inputY, in, 0.0f ) : 0.0f;
			switched = true;
			break;
		}
		if ( switched )
		{
			continue;
		}
		// Staying: an event that leads here starts the state over (the next shot's recoil), fading
		// from where it was.
		for ( const AnimGraphTransition& t : state.restarts )
		{
			if ( EvaluateAnimExpr( t.condition, in, L.stateTime ) == 0.0f )
			{
				continue;
			}
			L.previous = L.state;
			L.previousTime = L.time;
			L.previousBlend = L.blend;
			L.previousBlendY = L.blendY;
			L.time = 0.0f;
			L.stateTime = 0.0f;
			L.fadeLength = t.xfade;
			break;
		}
	}
}

} // namespace cb
