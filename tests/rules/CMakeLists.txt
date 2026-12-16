# Keep the declaration compiler out of the shipped server, client and ordinary test builds.
include(FetchContent)
set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_WEB OFF CACHE BOOL "" FORCE)
FetchContent_Declare(luau
	GIT_REPOSITORY https://github.com/luau-lang/luau.git
	GIT_TAG d87dca357ec377579c12e68651356f7d08fbedfb # 0.750
	SOURCE_SUBDIR skip_default_targets
)
FetchContent_MakeAvailable(luau)
add_subdirectory("${luau_SOURCE_DIR}" "${luau_BINARY_DIR}" EXCLUDE_FROM_ALL)

add_library(cb_rule_data STATIC rules.cpp schedule.cpp ../materials/material_stream.cpp)
target_link_libraries(cb_rule_data PUBLIC cb_net)
cb_target_warnings(cb_rule_data)

add_library(cb_rule_host STATIC server.cpp)
target_link_libraries(cb_rule_host PUBLIC cb_rule_data PRIVATE Luau.Compiler Luau.VM)
cb_target_warnings(cb_rule_host)

add_executable(cb_rulec main.cpp)
target_link_libraries(cb_rulec PRIVATE cb_rule_host)
cb_target_warnings(cb_rulec)

set(schedule_examples farming countdown)
set(generated_rules)
foreach(module IN ITEMS server thruster factory chains dynamic ${schedule_examples})
	set(output "${CMAKE_CURRENT_BINARY_DIR}/${module}.cbrules")
	add_custom_command(OUTPUT "${output}"
		COMMAND cb_rulec "${CMAKE_CURRENT_SOURCE_DIR}/${module}.luau" "${output}"
		DEPENDS cb_rulec "${module}.luau" VERBATIM)
	list(APPEND generated_rules "${output}")
endforeach()
add_custom_target(cb_generate_rules ALL DEPENDS ${generated_rules})
set(public_rules "${CMAKE_CURRENT_BINARY_DIR}/server.cbrules")
set(thruster_rules "${CMAKE_CURRENT_BINARY_DIR}/thruster.cbrules")

add_executable(cb_schedule test_schedule.cpp)
target_link_libraries(cb_schedule PRIVATE cb_rule_data)
cb_target_warnings(cb_schedule)
add_dependencies(cb_schedule cb_generate_rules)
foreach(module IN LISTS schedule_examples)
	add_test(NAME rule_${module} COMMAND cb_schedule
		"${CMAKE_CURRENT_BINARY_DIR}/${module}.cbrules" "${CMAKE_CURRENT_SOURCE_DIR}/${module}.txt")
endforeach()

add_executable(cb_factory test_factory.cpp)
target_link_libraries(cb_factory PRIVATE cb_rule_data)
if(WIN32)
	target_link_libraries(cb_factory PRIVATE psapi)
endif()
cb_target_warnings(cb_factory)
add_dependencies(cb_factory cb_generate_rules)
add_test(NAME rule_factory COMMAND cb_factory "${CMAKE_CURRENT_BINARY_DIR}/factory.cbrules")

add_executable(cb_chains test_chains.cpp)
target_link_libraries(cb_chains PRIVATE cb_rule_data)
cb_target_warnings(cb_chains)
add_dependencies(cb_chains cb_generate_rules)
add_test(NAME rule_chains COMMAND cb_chains "${CMAKE_CURRENT_BINARY_DIR}/chains.cbrules")

add_executable(cb_recovery test_recovery.cpp)
target_link_libraries(cb_recovery PRIVATE cb_rule_data)
if(WIN32)
	target_link_libraries(cb_recovery PRIVATE psapi)
endif()
cb_target_warnings(cb_recovery)
add_dependencies(cb_recovery cb_generate_rules)
add_test(NAME rule_recovery COMMAND cb_recovery "${CMAKE_CURRENT_BINARY_DIR}/dynamic.cbrules" check 42)
add_test(NAME rule_recovery_live COMMAND cb_recovery "${CMAKE_CURRENT_BINARY_DIR}/dynamic.cbrules" live 42)
set_tests_properties(rule_recovery_live PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)

add_executable(cb_chains_live test_chains_live.cpp)
target_link_libraries(cb_chains_live PRIVATE cb_rule_data)
cb_target_warnings(cb_chains_live)
add_dependencies(cb_chains_live cb_generate_rules)
foreach(profile IN ITEMS clean loss)
	add_test(NAME rule_chains_${profile} COMMAND cb_chains_live
		"${CMAKE_CURRENT_BINARY_DIR}/chains.cbrules" ${profile} 42)
	set_tests_properties(rule_chains_${profile} PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
endforeach()

add_executable(cb_factory_live test_factory_live.cpp)
target_link_libraries(cb_factory_live PRIVATE cb_rule_data)
cb_target_warnings(cb_factory_live)
add_dependencies(cb_factory_live cb_generate_rules)
foreach(profile IN ITEMS clean loss)
	add_test(NAME rule_factory_${profile} COMMAND cb_factory_live
		"${CMAKE_CURRENT_BINARY_DIR}/factory.cbrules" ${profile} 42)
	set_tests_properties(rule_factory_${profile} PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
endforeach()

add_executable(cb_thruster test_thruster.cpp)
target_link_libraries(cb_thruster PRIVATE cb_rule_data cb_sim cb_sheet_bake)
cb_target_warnings(cb_thruster)
add_dependencies(cb_thruster cb_generate_rules)
add_test(NAME rule_thruster COMMAND cb_thruster
	"${PROJECT_SOURCE_DIR}/server_mods/props/client/rules/thruster.cbsheet" "${thruster_rules}"
	"${CMAKE_CURRENT_BINARY_DIR}/thruster-trace.bin")

add_library(cb_rule_stream STATIC ../selective_scores.cpp)
target_link_libraries(cb_rule_stream PUBLIC cb_rule_data)
cb_target_warnings(cb_rule_stream)

add_executable(cb_rule_tests test_server.cpp)
target_link_libraries(cb_rule_tests PRIVATE cb_rule_host cb_rule_stream)
cb_target_warnings(cb_rule_tests)
add_dependencies(cb_rule_tests cb_generate_rules)

set(recording "${CMAKE_CURRENT_BINARY_DIR}/messages.bin")
add_test(NAME rule_declarations COMMAND cb_rule_tests "${CMAKE_CURRENT_SOURCE_DIR}/server.luau" "${recording}")
set_tests_properties(rule_declarations PROPERTIES FIXTURES_SETUP rule_recording TIMEOUT 20)

# The observer runs in a separate process. No source module or Luau dependency.
add_executable(cb_rule_view test_view.cpp)
target_link_libraries(cb_rule_view PRIVATE cb_rule_stream)
cb_target_warnings(cb_rule_view)
add_dependencies(cb_rule_view cb_generate_rules)
set(generated_trace "${CMAKE_CURRENT_BINARY_DIR}/materials.csv")
add_test(NAME rule_observer COMMAND cb_rule_view "${public_rules}" "${recording}" "${generated_trace}")
set_tests_properties(rule_observer PROPERTIES FIXTURES_REQUIRED rule_recording FIXTURES_SETUP generated_trace)
add_test(NAME rule_trace COMMAND "${CMAKE_COMMAND}" -E compare_files "${material_trace}" "${generated_trace}")
set_tests_properties(rule_trace PROPERTIES FIXTURES_REQUIRED "material_trace;generated_trace")
if(CB_TEST_GODOT)
	add_test(NAME rule_godot COMMAND "${CB_TEST_GODOT}" --headless
		--path "${CMAKE_CURRENT_SOURCE_DIR}/../materials/view" --script res://check.gd -- "${generated_trace}")
	set_tests_properties(rule_godot PROPERTIES FIXTURES_REQUIRED generated_trace TIMEOUT 60)
	set_tests_properties(rule_godot PROPERTIES RESOURCE_LOCK material_view)
endif()
