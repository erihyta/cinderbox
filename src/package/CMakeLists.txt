# The package's reader (step 6b, M298; docs/step6b-plan.md §4, §5): plain C++, no Godot types, so
# the game, the server, the store and the tools read a package the same way, and a fuzzer runs it alone.
#
#   cb_package        the format, its reader and its writer, a project folder cooked (M299), and SHA-256
#                  (which the server's workshop checks use too)
#   cb_package_tool   cb_package check | dump | sample
#   cb_store       what enters a store, checked: the reader and the store's limits (M305.2)
# (The reader's fuzz target, cb_package_fuzz, is with the others in tests/fuzz.)
add_library(cb_package STATIC package_format.cpp scene_format.cpp approved_kinds.cpp package_cook.cpp package_load.cpp package_sample.cpp package_store.cpp sha256.cpp)
target_include_directories(cb_package PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cb_package PUBLIC cb_project PRIVATE cb_ozz_check miniz)
set_target_properties(cb_package PROPERTIES POSITION_INDEPENDENT_CODE ON)
cb_target_warnings(cb_package)

add_executable(cb_package_tool cb_package.cpp)
set_target_properties(cb_package_tool PROPERTIES OUTPUT_NAME cb_package)
target_link_libraries(cb_package_tool PRIVATE cb_package)
cb_target_warnings(cb_package_tool)

add_executable(cb_store cb_store.cpp)
target_link_libraries(cb_store PRIVATE cb_package)
cb_target_warnings(cb_store)
