# What a package holds, fed broken (docs/testing.md, Fuzzing).
#
#   cb_fuzz_inside    what is inside a package, one entry for each kind of file (inside.h): the fuzz
#                     target's and the tests' short run (cb_tests inside_mutations)
#
# With -DCB_FUZZ=ON (clang; CI adds -DCB_SANITIZE=address,undefined):
#
#   cb_package_fuzz      the package reader: a .cbpackage file, its container and every chunk it decodes itself
#   cb_inside_fuzz    what is inside: sheets, expressions, motions, state machines, characters and
#                     animation packs, item bodies, ozz archives
#   cb_inside_seeds   writes cb_inside_fuzz's first corpus from what ships: cb_inside_seeds DIR
add_library(cb_fuzz_inside STATIC inside.cpp)
target_include_directories(cb_fuzz_inside PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cb_fuzz_inside PRIVATE cb_server_core cb_sheet cb_sheet_bake cb_anim cb_ozz_check cb_package ozz_animation)
target_compile_definitions(cb_fuzz_inside PRIVATE CB_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
cb_target_warnings(cb_fuzz_inside)

if(CB_FUZZ)
	add_executable(cb_package_fuzz fuzz_package.cpp)
	target_link_libraries(cb_package_fuzz PRIVATE cb_package)

	add_executable(cb_inside_fuzz fuzz_inside.cpp)
	target_link_libraries(cb_inside_fuzz PRIVATE cb_fuzz_inside)

	foreach(target cb_package_fuzz cb_inside_fuzz)
		target_compile_options(${target} PRIVATE -fsanitize=fuzzer)
		target_link_options(${target} PRIVATE -fsanitize=fuzzer)
		cb_target_warnings(${target})
	endforeach()

	add_executable(cb_inside_seeds inside_seeds.cpp)
	target_link_libraries(cb_inside_seeds PRIVATE cb_fuzz_inside)
	cb_target_warnings(cb_inside_seeds)
endif()
