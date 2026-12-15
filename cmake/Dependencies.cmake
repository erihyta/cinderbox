# Third-party dependencies, pinned to exact commits. Changing any of these can change simulation
# results, so bump them deliberately and re-run the cross-build determinism check.

include(FetchContent)

# One C runtime for everything on the MSVC ABI (godot-cpp would otherwise switch later targets to
# the static CRT through a cache variable): the DLL one, or in a fuzz build the static one, which
# libFuzzer on Windows is built with.
if(CB_FUZZ)
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)
	set(CB_OZZ_RT_DLL OFF)
else()
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL" CACHE STRING "" FORCE)
	set(CB_OZZ_RT_DLL ON)
endif()

# Dependencies are downloaded and built inside each build directory (the FetchContent default,
# <build>/_deps). Do not share this directory between presets: FetchContent also puts the
# dependencies' build trees there, so different compilers would overwrite each other's objects.

# --- flecs v4.1.6 ---
set(FLECS_STATIC ON CACHE BOOL "" FORCE)
set(FLECS_SHARED OFF CACHE BOOL "" FORCE)
set(FLECS_PIC ON CACHE BOOL "" FORCE)
set(FLECS_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(flecs
	GIT_REPOSITORY https://github.com/SanderMertens/flecs.git
	GIT_TAG fb55f3c25660425cfe1bc4cf5e6bff8b3f18a9b8 # v4.1.6
	GIT_SHALLOW FALSE
)

# --- Box3D (main @ 2026-08-29) ---
# Local patches (cmake/patches/):
# - box3d-snapshot-padding.patch: snapshots zero struct padding, union bytes past the active member,
#   and geometry pointers, so a snapshot holds only simulation state (it used to carry stack bytes
#   and a heap address to every joining client).
# - box3d-neon-minmax.patch: ARM64 min/max return the same zero sign as x64 (SSE semantics), so
#   clamped impulses stay bit-identical across architectures.
# - box3d-snapshot-sections.patch: a snapshot notes where each of its sections begins, so a test
#   can say which part of two snapshots that should be equal differs (cbx_SnapSections).
# - box3d-snapshot-free-contacts.patch: a free contact slot's cache is zeroed in a snapshot (a mesh
#   contact's freed triangle cache left its address there: CI's macOS build saw it, M247).
# - box3d-mesh-cache-zero.patch: a mesh contact's new triangle cache is zeroed whole, not only its
#   union's first member (the rest held stack bytes: CI's Linux clang saw them, M250).
# - box3d-snapshot-surfaces.patch: a snapshot names a triangle mesh or a height field by its header
#   (its hash, its size) instead of copying it: both ends have the level's (level_surface.h).
# - box3d-manifold-blocks.patch: memory for contacts of many triangles is taken as they come. It was taken
#   for 512 contacts of each number of triangles up to the most seen: a box on bumpy ground of small
#   triangles took 52 MB, or ended the server.
set(BOX3D_DISABLE_SIMD OFF CACHE BOOL "" FORCE)
set(BOX3D_DOUBLE_PRECISION OFF CACHE BOOL "" FORCE)
find_package(Git REQUIRED)
FetchContent_Declare(box3d
	GIT_REPOSITORY https://github.com/erincatto/box3d.git
	GIT_TAG 47d7f7cc7e091142c08d11dc7d2e493c5d34f536
	GIT_SHALLOW FALSE
	PATCH_COMMAND "${CMAKE_COMMAND}" -DGIT=${GIT_EXECUTABLE}
		-DPATCH=${CMAKE_CURRENT_LIST_DIR}/patches/box3d-snapshot-padding.patch
		-P ${CMAKE_CURRENT_LIST_DIR}/ApplyPatch.cmake
	COMMAND "${CMAKE_COMMAND}" -DGIT=${GIT_EXECUTABLE}
		-DPATCH=${CMAKE_CURRENT_LIST_DIR}/patches/box3d-neon-minmax.patch
		-P ${CMAKE_CURRENT_LIST_DIR}/ApplyPatch.cmake
	COMMAND "${CMAKE_COMMAND}" -DGIT=${GIT_EXECUTABLE}
		-DPATCH=${CMAKE_CURRENT_LIST_DIR}/patches/box3d-snapshot-sections.patch
		-P ${CMAKE_CURRENT_LIST_DIR}/ApplyPatch.cmake
	COMMAND "${CMAKE_COMMAND}" -DGIT=${GIT_EXECUTABLE}
		-DPATCH=${CMAKE_CURRENT_LIST_DIR}/patches/box3d-snapshot-free-contacts.patch
		-P ${CMAKE_CURRENT_LIST_DIR}/ApplyPatch.cmake
	COMMAND "${CMAKE_COMMAND}" -DGIT=${GIT_EXECUTABLE}
		-DPATCH=${CMAKE_CURRENT_LIST_DIR}/patches/box3d-mesh-cache-zero.patch
		-P ${CMAKE_CURRENT_LIST_DIR}/ApplyPatch.cmake
	COMMAND "${CMAKE_COMMAND}" -DGIT=${GIT_EXECUTABLE}
		-DPATCH=${CMAKE_CURRENT_LIST_DIR}/patches/box3d-snapshot-surfaces.patch
		-P ${CMAKE_CURRENT_LIST_DIR}/ApplyPatch.cmake
	COMMAND "${CMAKE_COMMAND}" -DGIT=${GIT_EXECUTABLE}
		-DPATCH=${CMAKE_CURRENT_LIST_DIR}/patches/box3d-manifold-blocks.patch
		-P ${CMAKE_CURRENT_LIST_DIR}/ApplyPatch.cmake
)

# --- ENet v1.3.18 (networking) ---
FetchContent_Declare(enet
	GIT_REPOSITORY https://github.com/lsalzman/enet.git
	GIT_TAG 2662c0de09e36f2a2030ccc2c528a3e4c9e8138a # v1.3.18
	GIT_SHALLOW FALSE
)

# --- ozz-animation 0.17.0 (scalar math so poses are bit-exact everywhere) ---
set(ozz_build_simd_ref ON CACHE BOOL "" FORCE)
set(ozz_build_tools OFF CACHE BOOL "" FORCE)
set(ozz_build_gltf OFF CACHE BOOL "" FORCE)
set(ozz_build_fbx OFF CACHE BOOL "" FORCE)
set(ozz_build_data OFF CACHE BOOL "" FORCE)
set(ozz_build_samples OFF CACHE BOOL "" FORCE)
set(ozz_build_howtos OFF CACHE BOOL "" FORCE)
set(ozz_build_tests OFF CACHE BOOL "" FORCE)
set(ozz_build_postfix OFF CACHE BOOL "" FORCE)
set(ozz_build_msvc_rt_dll ${CB_OZZ_RT_DLL} CACHE BOOL "" FORCE) # match the rest of the project's CRT
FetchContent_Declare(ozz
	GIT_REPOSITORY https://github.com/guillaumeblanc/ozz-animation.git
	GIT_TAG 744eb9d99f606eda849acb0b1204f7a3dc20bca1 # 0.17.0
	GIT_SHALLOW FALSE
)

# --- miniz 3.1.2 (the server reads a character's package, a zip) ---
FetchContent_Declare(miniz
	GIT_REPOSITORY https://github.com/richgel999/miniz.git
	GIT_TAG 77d0dce8627735138c51770d1799a1ef48f2117d # 3.1.2
	GIT_SHALLOW FALSE
)

# --- Recast & Detour v1.6.0 (the server's navigation mesh: ROADMAP.md step 9; server only) ---
set(RECASTNAVIGATION_DEMO OFF CACHE BOOL "" FORCE)
set(RECASTNAVIGATION_TESTS OFF CACHE BOOL "" FORCE)
set(RECASTNAVIGATION_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(recastnavigation
	GIT_REPOSITORY https://github.com/recastnavigation/recastnavigation.git
	GIT_TAG 6dc1667f580357e8a2154c28b7867bea7e8ad3a7 # v1.6.0
	GIT_SHALLOW FALSE
)

FetchContent_MakeAvailable(flecs box3d enet ozz miniz)
# Every simulation has two Box3D worlds (the physics world and the characters', M247), and tests,
# bots and a server run many simulations in one process: room for 256 of them.
target_compile_definitions(box3d PUBLIC B3_MAX_WORLDS=512)
# (Its CMakeLists asks for a CMake older than 3.5, which CMake 4 refuses: for it alone, taken as 3.5.)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
FetchContent_MakeAvailable(recastnavigation)
unset(CMAKE_POLICY_VERSION_MINIMUM)

# ozz's scalar math is chosen by a definition that ozz sets for its own sources only. Its math is
# mostly inline, so whoever includes its headers needs the definition too: without it our own code
# (the leg turn, the aim chain, hitboxes, retargeting) compiled the platform's SIMD versions, SSE
# on x64 and NEON on ARM64, which do not round alike. Found by the pose hash on macOS (M62).
target_compile_definitions(ozz_base PUBLIC OZZ_BUILD_SIMD_REF)

# flecs counts its allocations in plain globals, which worlds on several threads (the tests'
# clients) raced on (ThreadSanitizer, M270); nothing here reads the counts.
target_compile_definitions(flecs_static PRIVATE FLECS_DISABLE_COUNTERS)

# Under UBSan (CB_SANITIZE, M270): the dependencies' idioms that are undefined only on paper, left
# alone: ENet takes a field's offset through a null pointer (its whole UBSan is off: leaving out
# the null check alone did not quiet it), ozz and Box3D copy nothing from no buffer. Our own code
# is held to all of it.
if(CB_SANITIZE MATCHES "undefined")
	target_compile_options(enet PRIVATE -fno-sanitize=undefined)
	target_compile_options(ozz_base PRIVATE -fno-sanitize=nonnull-attribute)
	target_compile_options(box3d PRIVATE -fno-sanitize=nonnull-attribute)
endif()

# The dependencies' headers are system headers to our code: what they warn of (miniz's unused
# static functions, in every file that includes it) is not ours, and our warnings are errors in CI
# (M272). (The SYSTEM property needs CMake 3.25; older ones take it as a name and ignore it.)
foreach(t flecs_static box3d enet miniz ozz_base ozz_animation ozz_animation_offline Recast Detour)
	if(TARGET ${t})
		set_property(TARGET ${t} PROPERTY SYSTEM TRUE)
	endif()
endforeach()

# ozz builds with warnings-as-errors; a newer compiler must not break our build.
foreach(t ozz_base ozz_animation ozz_animation_offline ozz_options ozz_geometry)
	if(TARGET ${t})
		set_target_properties(${t} PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
	endif()
endforeach()
# --- godot-cpp 4.5 (API 4.5, runs in Godot 4.5 and later; the project targets 4.8) ---
if(CB_BUILD_GODOT)
	set(GODOTCPP_TARGET "${CB_GODOT_TARGET}" CACHE STRING "" FORCE)
	set(GODOTCPP_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
	set(GODOTCPP_USE_STATIC_CPP OFF CACHE BOOL "" FORCE)
	set(GODOTCPP_SYSTEM_HEADERS ON CACHE BOOL "" FORCE)
	FetchContent_Declare(godotcpp
		GIT_REPOSITORY https://github.com/godotengine/godot-cpp.git
		GIT_TAG e83fd0904c13356ed1d4c3d09f8bb9132bdc6b77 # godot-4.5-stable
		GIT_SHALLOW FALSE
	)
	FetchContent_MakeAvailable(godotcpp)

	# Clang with the GNU driver targeting the MSVC ABI: godot-cpp only treats cl/clang-cl as MSVC.
	# It needs the MSVC-specific method binding (member pointer sizes differ), and the GNU link
	# flags it adds for clang (-lstdc++, --no-undefined) do not apply to lld-link.
	if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC"
	   AND NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
		target_compile_definitions(godot-cpp PUBLIC TYPED_METHOD_BIND NOMINMAX)
		set_property(TARGET godot-cpp PROPERTY INTERFACE_LINK_OPTIONS "")
		set_property(TARGET godot-cpp PROPERTY LINK_OPTIONS "")
	endif()

	# --- Terrain3D 1.1.0 (MIT), as its makers built it: a map's terrain (src/godot/terrain.h) ---
	# The game gets its library, and its sea's shader; the SDK, and every mod's project that asks for it (tools\sdk_parts.ps1),
	# its editor tools too. (The download is kept beside the build directories: it is 45 MB.)
	FetchContent_Declare(terrain3d
		URL https://github.com/TokisanGames/Terrain3D/releases/download/v1.1.0-stable/Terrain3D_v1.1.0-stable.zip
		URL_HASH SHA256=51b78bc758f5759cbc8eaaab14e5cf4e8661717e265fdd760f5abf945f15b243
		DOWNLOAD_DIR "${CMAKE_BINARY_DIR}/../downloads"
	)
	FetchContent_MakeAvailable(terrain3d)
	set(CB_TERRAIN3D "${terrain3d_SOURCE_DIR}/addons/terrain_3d")
	if(WIN32)
		set(CB_TERRAIN3D_LIBS "${CB_TERRAIN3D}/bin/libterrain.windows.debug.x86_64.dll" "${CB_TERRAIN3D}/bin/libterrain.windows.release.x86_64.dll")
	elseif(APPLE)
		set(CB_TERRAIN3D_LIBS "${CB_TERRAIN3D}/bin/libterrain.macos.debug.framework" "${CB_TERRAIN3D}/bin/libterrain.macos.release.framework")
	else()
		set(CB_TERRAIN3D_LIBS "${CB_TERRAIN3D}/bin/libterrain.linux.debug.x86_64.so" "${CB_TERRAIN3D}/bin/libterrain.linux.release.x86_64.so")
	endif()
	# (Copied only when they differ: a library a running game or editor holds stays.)
	set(CB_TERRAIN3D_GAME "${PROJECT_SOURCE_DIR}/godot/addons/terrain_3d")
	set(CB_TERRAIN3D_SDK "${PROJECT_SOURCE_DIR}/sdk/addons/terrain_3d")
	file(COPY "${CB_TERRAIN3D}/LICENSE.txt" "${CB_TERRAIN3D}/terrain.gdextension" "${CB_TERRAIN3D}/terrain.gdextension.uid" DESTINATION "${CB_TERRAIN3D_GAME}")
	file(COPY "${CB_TERRAIN3D}/icons/terrain3d.svg" "${CB_TERRAIN3D}/icons/terrain3d.svg.import" DESTINATION "${CB_TERRAIN3D_GAME}/icons")
	file(COPY "${CB_TERRAIN3D}/extras/shaders/ocean_shader.gdshader" "${CB_TERRAIN3D}/extras/shaders/ocean_shader.gdshader.uid" DESTINATION "${CB_TERRAIN3D_GAME}/extras/shaders")
	file(COPY "${CB_TERRAIN3D}/" DESTINATION "${CB_TERRAIN3D_SDK}" PATTERN "bin" EXCLUDE PATTERN "csharp" EXCLUDE)
	foreach(to IN ITEMS "${CB_TERRAIN3D_GAME}" "${CB_TERRAIN3D_SDK}")
		file(COPY ${CB_TERRAIN3D_LIBS} DESTINATION "${to}/bin")
	endforeach()
	# (Godot learns of an extension when a project is imported: the game's, imported before this one came, is told.)
	set(CB_EXTENSIONS "${PROJECT_SOURCE_DIR}/godot/.godot/extension_list.cfg")
	if(EXISTS "${CB_EXTENSIONS}")
		file(READ "${CB_EXTENSIONS}" listed)
		if(NOT listed MATCHES "terrain_3d")
			file(APPEND "${CB_EXTENSIONS}" "res://addons/terrain_3d/terrain.gdextension\n")
		endif()
	endif()
endif()

# Box3D internal headers are needed by the physics snapshot shim (see src/sim/box3d_shim.c).
set(CB_BOX3D_SOURCE_DIR "${box3d_SOURCE_DIR}" CACHE INTERNAL "")
