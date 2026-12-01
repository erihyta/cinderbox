#pragma once

// ozz's own archives (a skeleton, a clip), checked before ozz reads them. ozz's loader trusts what it
// reads: its counts size what it allocates, a joint's name is read to its terminating zero, and a
// clip's keys say which key comes before which, so a made-up archive could make it read past what it
// has, or loop. These bytes come from items other people make, so every archive is checked here
// first, in plain code that reads nothing it has not counted:
//
//   - its layout: the endianness byte (little), the tag, the version (a skeleton's 2, a clip's 7),
//     and counts that add up to exactly its size;
//   - a skeleton: 1 to 1024 joints, each name ending inside the names, each parent before its child,
//     finite rest poses;
//   - a clip: a finite duration above 0, 1 to 1024 tracks, sorted time points from 0 to 1, no seek
//     frames (ozz's "iframes": the character bake never makes them), and keys that chain as
//     sampling walks them: each track's first key at time 0, its second right after, and every later
//     key following the track's latest, never before it in time; translations and scales finite,
//     rotations whole.
//
// What passes is what the character bake writes (ozz's builders): ozz then loads it, and samples it
// at any time, within what it holds.

#include <cstddef>
#include <cstdint>
#include <string>

namespace cb::anim
{

enum class OzzKind
{
	None,
	Skeleton,
	Animation,
};

// What the archive holds, when it passes; None with `why` when it does not.
OzzKind CheckOzz( const uint8_t* data, size_t size, std::string& why );

inline OzzKind CheckOzz( const std::string& bytes, std::string& why )
{
	return CheckOzz( reinterpret_cast<const uint8_t*>( bytes.data() ), bytes.size(), why );
}

} // namespace cb::anim
