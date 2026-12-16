-- One plot at 60 ticks per second. 0 is empty, 1 is planted, 3 is ripe.
local r = rules
local function stock(name: string, initial: number, capacity: number)
	return r.integer { name = name, initial = initial, min = 0, max = capacity }
end

local seeds = stock("seeds", 3, 10)
local water = stock("water", 3, 4)
local stage = stock("stage", 0, 3)
local bin = stock("bin", 0, 2)
local collected = stock("collected", 0, 20)
local second = 60

r.every {
	ticks = second,
	when = { r.eq(stage, 0), r.ge(seeds, 1) },
	apply = { r.sub(seeds, 1), r.set(stage, 1) },
}

r.every {
	ticks = second,
	when = { r.ge(stage, 1), r.lt(stage, 3), r.ge(water, 1) },
	apply = { r.sub(water, 1), r.add(stage, 1) },
}

-- A full bin leaves the crop ripe. It costs no further water.
r.every {
	ticks = second,
	when = { r.eq(stage, 3), r.eq(bin, 0) },
	apply = { r.set(stage, 0), r.add(bin, 2) },
}

r.on { event = "refill", apply = { r.set(water, 4) } }
r.on {
	event = "collect",
	when = { r.ge(bin, 1), r.lt(collected, 20) },
	apply = { r.add(collected, bin), r.set(bin, 0) },
}
