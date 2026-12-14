# Server gameplay mods, compiled into cb_server.
#
# Every folder here that contains <name>/<name>.cpp is a mod with rules of its own. That file defines
#     std::unique_ptr<cb::mods::ServerMod> CreateMod_<name>();
# and every .cpp in the folder is compiled with it. Adding a mod is adding a folder and
# re-running CMake; the registry below is generated from what it finds.
#
# A mod may have no C++ at all: a folder with a client/ project alone is a mod whose package is all of it
# (its items, its kinds, its sheets, its HUDs: src/server/package_mod.h). One that brings a map (its
# client/.cinderbox/maps has baked maps) runs only when that map is played (cb_server --map <name>), or
# when --mods names it.
#
# A mod whose folder has a file named "disabled" is compiled in but does not run unless the server
# is started with it by name (cb_server --mods a,b,<name>): a way to switch a mod off without
# deleting it. Tests run every compiled mod.
#
# A mod with a look has a client/ Godot project next to its code. tools\publish_mod.ps1 packs it into
# a package and records the package's SHA-256 in <name>/package.cfg; the build copies that
# to bin/packages/<name>.package, which cb_server reads to tell clients which package they need.

file(GLOB CB_MOD_ENTRIES LIST_DIRECTORIES true RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*")
list(SORT CB_MOD_ENTRIES)
# Adding or removing a "disabled" file changes the registry too: the build has to notice it (the
# glob above only sees the mod folders themselves).
file(GLOB CB_MOD_DISABLED CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*/disabled")
file(GLOB CB_MOD_MAPS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*/client/.cinderbox/maps/*.cbmap")

set(CB_MOD_SOURCES "")
set(CB_MOD_DECLARATIONS "")
set(CB_MOD_TABLE "")
set(CB_MOD_PACKAGE_COMMANDS "")
foreach(entry ${CB_MOD_ENTRIES})
	set(has_code false)
	if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${entry}/${entry}.cpp")
		set(has_code true)
	endif()
	if(has_code OR EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${entry}/client/project.godot")
		set(on_by_default true)
		if(has_code)
			file(GLOB mod_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${entry}/*.cpp")
			list(APPEND CB_MOD_SOURCES ${mod_sources})
			string(APPEND CB_MOD_DECLARATIONS "std::unique_ptr<cb::mods::ServerMod> CreateMod_${entry}();\n")
		else()
			string(APPEND CB_MOD_DECLARATIONS "static std::unique_ptr<cb::mods::ServerMod> CreateMod_${entry}()\n{\n\treturn cb::mods::MakePackageMod( \"${entry}\" );\n}\n")
			file(GLOB mod_maps "${CMAKE_CURRENT_SOURCE_DIR}/${entry}/client/.cinderbox/maps/*.cbmap")
			if(mod_maps)
				set(on_by_default false)
			endif()
		endif()
		set(has_client false)
		if(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/${entry}/client")
			set(has_client true)
			set(item "${CMAKE_CURRENT_SOURCE_DIR}/${entry}/package.cfg")
			if(EXISTS "${item}")
				list(APPEND CB_MOD_PACKAGE_COMMANDS COMMAND ${CMAKE_COMMAND} -E copy_if_different "${item}" "${CMAKE_BINARY_DIR}/bin/packages/${entry}.package")
			else()
				message(WARNING "server mod '${entry}' has client content but no published package: run tools/publish_mod.ps1 -Mod ${entry}")
			endif()
		endif()
		if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${entry}/disabled")
			set(on_by_default false)
		endif()
		string(APPEND CB_MOD_TABLE "\t\t{ \"${entry}\", &CreateMod_${entry}, ${has_client}, ${on_by_default} },\n")
	endif()
endforeach()

# Character packages (characters/<name>/client, published with tools\publish_mod.ps1 -Character <name>)
# are announced the same way when a server runs them with --character <name>.
file(GLOB CB_CHARACTER_ENTRIES LIST_DIRECTORIES true RELATIVE "${PROJECT_SOURCE_DIR}/characters" CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/characters/*")
foreach(entry ${CB_CHARACTER_ENTRIES})
	set(item "${PROJECT_SOURCE_DIR}/characters/${entry}/package.cfg")
	if(EXISTS "${item}")
		list(APPEND CB_MOD_PACKAGE_COMMANDS COMMAND ${CMAKE_COMMAND} -E copy_if_different "${item}" "${CMAKE_BINARY_DIR}/bin/packages/${entry}.package")
	endif()
endforeach()

# Characters that ship with the game (godot/characters/<name>/, baked in the editor): the server reads
# their baked files from bin/characters/<name>/.
file(GLOB CB_GAME_CHARACTER_FILES CONFIGURE_DEPENDS
	"${PROJECT_SOURCE_DIR}/godot/characters/*/anim.cfg"
	"${PROJECT_SOURCE_DIR}/godot/characters/*/hitboxes.cfg"
	"${PROJECT_SOURCE_DIR}/godot/characters/*/graph.cfg"
	"${PROJECT_SOURCE_DIR}/godot/characters/*/*.ozz")
foreach(file ${CB_GAME_CHARACTER_FILES})
	get_filename_component(character_dir "${file}" DIRECTORY)
	get_filename_component(character "${character_dir}" NAME)
	get_filename_component(file_name "${file}" NAME)
	list(APPEND CB_MOD_PACKAGE_COMMANDS COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/characters/${character}")
	list(APPEND CB_MOD_PACKAGE_COMMANDS COMMAND ${CMAKE_COMMAND} -E copy_if_different "${file}" "${CMAKE_BINARY_DIR}/bin/characters/${character}/${file_name}")
endforeach()

configure_file(registry.cpp.in "${CMAKE_CURRENT_BINARY_DIR}/registry.cpp" @ONLY)

add_library(cb_server_mods STATIC ${CB_MOD_SOURCES} "${CMAKE_CURRENT_BINARY_DIR}/registry.cpp")
target_include_directories(cb_server_mods PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cb_server_mods PUBLIC cb_server_core)
cb_target_warnings(cb_server_mods)

# Runs on every build, so publishing a package and building is all it takes.
add_custom_target(cb_server_packages ALL
	COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/items"
	${CB_MOD_PACKAGE_COMMANDS}
	COMMENT "Copying published package manifests"
	VERBATIM
)
