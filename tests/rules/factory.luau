-- One machine. Production decisions live here. The load driver supplies
-- confirmed events for groups of machines with different duty cycles.
local r = rules
local capacity = 40
local stored = r.integer { name = "stored", initial = 0, min = 0, max = capacity }
local shipped = r.integer { name = "shipped", initial = 0, min = 0, max = 1000000 }
local power = r.integer { name = "power", initial = 1, min = 0, max = 1 }

r.every {
    ticks = 60,
    when = { r.eq(power, 1), r.lt(stored, capacity) },
    apply = { r.add(stored, 1) },
}
r.on { event = "dispatch", apply = { r.add(shipped, stored), r.set(stored, 0) } }
r.on { event = "stop", apply = { r.set(power, 0) } }
r.on { event = "start", apply = { r.set(power, 1) } }
