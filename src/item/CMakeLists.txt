# The cooked item's reader (step 6b, M298; docs/step6b-plan.md §4, §5): plain C++, no Godot types, so
# the game, the server, the store and the tools read an item the same way, and a fuzzer runs it alone.
#
#   cb_item        the format, its reader and its writer, a project folder cooked (M299), and SHA-256
#                  (which the server's workshop checks use too)
#   cb_item_tool   cb_item check | dump | sample
#   cb_store       what enters a store, checked: the reader and the store's limits (M305.2)
#   cb_item_fuzz   the reader under libFuzzer (-DCB_FUZZ=ON: clang, with -DCB_SANITIZE=address,undefined)
add_library(cb_item STATIC item_format.cpp item_cook.cpp item_sample.cpp item_store.cpp sha256.cpp)
target_include_directories(cb_item PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cb_item PRIVATE ozz_animation)
set_target_properties(cb_item PROPERTIES POSITION_INDEPENDENT_CODE ON)
cb_target_warnings(cb_item)

add_executable(cb_item_tool cb_item.cpp)
set_target_properties(cb_item_tool PROPERTIES OUTPUT_NAME cb_item)
target_link_libraries(cb_item_tool PRIVATE cb_item)
cb_target_warnings(cb_item_tool)

add_executable(cb_store cb_store.cpp)
target_link_libraries(cb_store PRIVATE cb_item)
cb_target_warnings(cb_store)

option(CB_FUZZ "Build the item reader's fuzz target (clang)" OFF)
if(CB_FUZZ)
	target_compile_options(cb_item PRIVATE -fsanitize=fuzzer-no-link)
	add_executable(cb_item_fuzz fuzz_item.cpp)
	target_link_libraries(cb_item_fuzz PRIVATE cb_item)
	target_compile_options(cb_item_fuzz PRIVATE -fsanitize=fuzzer)
	target_link_options(cb_item_fuzz PRIVATE -fsanitize=fuzzer)
endif()
