# How a mod's Godot project is laid out, for what reads one without Godot (the cook, the sheets, the
# tools) and for the extension.
add_library(cb_project INTERFACE)
target_include_directories(cb_project INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
