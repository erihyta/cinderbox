-- A repeating countdown with a pause switch. Same library and native runner.
local r = rules
local left = r.integer { name = "left", initial = 3, min = 0, max = 3 }
local paused = r.integer { name = "paused", initial = 0, min = 0, max = 1 }
local rounds = r.integer { name = "rounds", initial = 0, min = 0, max = 1000 }

r.every {
	ticks = 2,
	when = { r.eq(paused, 0), r.ge(left, 1) },
	apply = { r.sub(left, 1) },
}
r.every {
	ticks = 2,
	when = { r.eq(paused, 0), r.eq(left, 0) },
	apply = { r.set(left, 3), r.add(rounds, 1) },
}
r.on { event = "pause", apply = { r.set(paused, 1) } }
r.on { event = "resume", apply = { r.set(paused, 0) } }
