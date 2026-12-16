extends SceneTree
## Test adapter only. The two pack resources contain no scripts or expressions.
## Input is the native observer's material selection, never its condition values.

const STEEL := preload("res://pack/steel.tres")
const RUST := preload("res://pack/rust.tres")
const MODES := ["results", "shared", "private"]
const EXPECTED := [
	[1, 1], [1, 1], [2, 1], [2, 0], [2, 0], [0, 0],
	[0, 0], [2, 2], [2, 2], [1, 2], [2, 2],
]


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	if args.size() != 1 or not FileAccess.file_exists(args[0]):
		printerr("Expected a trace from cb_materials --trace FILE")
		quit(1)
		return
	var lines := FileAccess.get_file_as_string(args[0]).strip_edges().split("\n")
	if lines.size() != MODES.size() * EXPECTED.size():
		printerr("Unexpected material trace length")
		quit(1)
		return
	var shared_mesh := BoxMesh.new()
	var items: Array[MeshInstance3D] = []
	for i in 2:
		var item := MeshInstance3D.new()
		item.mesh = shared_mesh
		root.add_child(item)
		items.append(item)
	var assets: Array[Material] = [null, STEEL, RUST]
	for mode in MODES.size():
		for frame in EXPECTED.size():
			var row := lines[mode * EXPECTED.size() + frame].strip_edges().split(",")
			if row.size() != 4 or row[0] != MODES[mode] or row[1] != str(frame):
				printerr("Unexpected mode or frame in ", row)
				quit(1)
				return
			for i in 2:
				var key := row[i + 2]
				if key not in ["0", "1", "2"]:
					printerr("Unknown material handle ", key)
					quit(1)
					return
				items[i].visible = key != "0"
				items[i].material_override = assets[int(key)]
			for i in 2:
				var wanted: int = EXPECTED[frame][i]
				if (items[i].visible != (wanted != 0)
						or items[i].get_active_material(0) != assets[wanted]
						or shared_mesh.material != null):
					printerr("Material mismatch at ", row, " instance ", i)
					quit(1)
					return
	print("Material bindings OK: 3 observer modes, 11 frames, 2 mesh instances")
	quit(0)
