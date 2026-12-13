# What the simulation's data means, without the simulation: components, the map format, the mod
# schema, the baked state machines. Everything that only reads or draws the world links this
# (animation, presentation, the Godot viewer) and never steps a world. (The physics arena is here
# for the map format: reading a map builds each hull once, to refuse one Box3D cannot make.)
add_library(cb_sim_data STATIC
	anim_controller.cpp
	anim_graph.cpp
	kind_file.cpp
	level.cpp
	level_surface.cpp
	map.cpp
	mod_schema.cpp
	motions.cpp
	move_params.cpp
	physics_arena.cpp
	reflect.cpp
	world_lifetime.cpp
)
target_include_directories(cb_sim_data PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cb_sim_data PUBLIC box3d flecs::flecs_static cb_expr)
cb_target_warnings(cb_sim_data)

# The simulation itself: the world, physics, snapshots, rollback.
add_library(cb_sim STATIC
	box3d_shim.c
	fingerprint.cpp
	mover.cpp
	physics_threads.cpp
	rollback.cpp
	simulation.cpp
	physics_inputs.cpp
	stand_ins.cpp
	puppets.cpp
	hybrid_session.cpp
)

target_link_libraries(cb_sim PUBLIC cb_sim_data)

# The shim reads Box3D's internal headers.
set_source_files_properties(box3d_shim.c PROPERTIES INCLUDE_DIRECTORIES "${CB_BOX3D_SOURCE_DIR}/src")

cb_target_warnings(cb_sim)
