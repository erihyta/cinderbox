extends SceneTree
## Checks what the editor says about a rules sheet as it is typed (cue_names.h: SheetProblems,
## Completions, WordKind), through CbNames, against the project's names file.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_sheet_editor.gd

var _failures := 0


func _check(what: String, ok: bool, detail = "") -> void:
	print("  %-62s %s  %s" % [what, "ok" if ok else "FAIL", "" if ok else str(detail)])
	if not ok:
		_failures += 1


func _initialize() -> void:
	var names := CbNames.new()
	_check("the project has a names file", names.is_known())
	var problems: Dictionary = names.sheet_problems("cbsheet 2\nreactions brawl\n\non brawl.jab.hitt    sound x\n\non\n")
	_check("a name nobody declares, at its line, with the closest", problems.has(4) and String(problems[4]).contains("brawl.jab.hit?"), problems)
	_check("a line that cannot be read, at its line", problems.has(6) and String(problems[6]).contains("on EVENT"), problems)
	_check("a good sheet says nothing", names.sheet_problems("cbsheet 2\nreactions brawl\n\non brawl.jab.hit    sound x\n").is_empty(),
		names.sheet_problems("cbsheet 2\nreactions brawl\n\non brawl.jab.hit    sound x\n"))
	# Versions 0 and 1 are not read.
	var old: Dictionary = names.sheet_problems("on brawl.jab.hit\n    sound res://x.wav\n")
	_check("version 0: said at its first line", old.has(1) and String(old[1]).contains("no longer read"), old)
	var one: Dictionary = names.sheet_problems("cbsheet 1\nreact on brawl.jab.hit\n\tsound x\n")
	_check("version 1: said at its first line", one.size() == 1 and one.has(1) and String(one[1]).contains("version 1 is no longer read"), one)
	var offered: PackedStringArray = names.complete("brawl.co")
	_check("names offered: brawl.co -> brawl.combo ...", offered.has("brawl.combo") and offered.has("brawl.combo_left"), offered)
	_check("... an item's kind too", names.complete("brawl.d").has("brawl.dash_strike"), names.complete("brawl.d"))
	_check("... and the sheet's own words", names.complete("sou").has("sound") and names.complete("pre").has("predict") and names.complete("abi").has("ability"))
	_check("a word, a name, a number, a name nobody declares", names.word_kind("sound") == "word" and names.word_kind("brawl.combo") == "name"
		and names.word_kind("3.5") == "number" and names.word_kind("brawl.nope") == "unknown", [
			names.word_kind("sound"), names.word_kind("brawl.combo"), names.word_kind("3.5"), names.word_kind("brawl.nope")])
	_check("its words: ability, starts, push, movement, reactions, tuning, toward, first", names.word_kind("ability") == "word"
		and names.word_kind("starts") == "word" and names.word_kind("push") == "word" and names.word_kind("movement") == "word"
		and names.word_kind("reactions") == "word" and names.word_kind("tuning") == "word" and names.word_kind("toward") == "word"
		and names.word_kind("first") == "word")
	_check("version 1's alone are not: react, create, impulse, known", names.word_kind("react") != "word" and names.word_kind("create") != "word"
		and names.word_kind("impulse") != "word" and names.word_kind("known") != "word")
	# A line where it may not stand, marked as it is typed; the formatter the editor's Format Sheet runs.
	var misplaced: Dictionary = names.sheet_problems("cbsheet 2\nplayer brawl.moves\ninputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n" +
		"\t\tfor each p in players in sphere 2 m\n\t\t\tlaunch carried along aim, speed 3 m/s\n")
	_check("a line where it may not stand, at its line, as it is typed", misplaced.has(9) and String(misplaced[9]).contains("cannot stand in a for each"), misplaced)
	var formatted := names.format_sheet("cbsheet 2\nreactions brawl\n\n\non brawl.jab.hit\n    sound x   \non brawl.slam.hit\n\tsound x")
	_check("Format: its indentation in tabs, one blank line at most, no spaces at the ends",
		formatted == "cbsheet 2\nreactions brawl\n\non brawl.jab.hit\n\tsound x\non brawl.slam.hit\n\tsound x\n", formatted)
	_check("Format: formatted again, the same", names.format_sheet(formatted) == formatted)
	print("sheet editor: ", "ok" if _failures == 0 else "%d FAILED" % _failures)
	quit(0 if _failures == 0 else 1)
