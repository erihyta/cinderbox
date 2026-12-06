# ozz's archives checked before ozz reads them (ozz_check.h): the package reader's and the loader's.
add_library(cb_ozz_check STATIC ozz_check.cpp)
target_include_directories(cb_ozz_check PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(cb_ozz_check PROPERTIES POSITION_INDEPENDENT_CODE ON)
cb_target_warnings(cb_ozz_check)

add_library(cb_anim STATIC
	anim_set.cpp
	hitboxes.cpp
	joint_math.cpp
	pose.cpp
	profile.cpp
	retarget.cpp
)
target_include_directories(cb_anim PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cb_anim PUBLIC cb_sim_data ozz_animation PRIVATE ozz_animation_offline cb_ozz_check)
cb_target_warnings(cb_anim)
