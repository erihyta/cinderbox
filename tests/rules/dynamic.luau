-- Same five roles as chains.luau, with server-confirmed player controls.
local r = rules
r.graph { copies = 2000, ticks = 60 }

local function field(node, name, limit, initial)
    return r.integer { node = node, name = name, initial = initial or 0, min = 0, max = limit }
end
local clock = field("extractor", "clock", 12)
local raw = field("extractor", "raw", 2)
local power = field("extractor", "power", 1, 1)
local linked = field("hopper", "linked", 1, 1)
local stock = field("hopper", "stock", 2)
local press = field("press", "pressTicks", 2)
local cutter = field("cutter", "cutterTicks", 1)
local plates = field("warehouse", "plates", 1000000)
local strips = field("warehouse", "strips", 1000000)
local shipped = field("warehouse", "shipped", 1000000)

local function collect(timer, product)
    r.stage { when = { r.eq(timer, 1) }, apply = { r.set(timer, 0), r.add(product, 1) } }
end
collect(press, plates)
collect(cutter, strips)
r.stage { when = { r.eq(press, 2) }, apply = { r.sub(press, 1) } }
local function consume(timer, duration)
    r.stage {
        when = { r.ge(clock, 2), r.eq(timer, 0), r.ge(stock, 1) },
        apply = { r.sub(stock, 1), r.set(timer, duration) },
    }
end
consume(press, 2)
consume(cutter, 1)
r.stage {
    when = { r.eq(linked, 1), r.ge(raw, 1), r.lt(stock, 2) },
    apply = { r.sub(raw, 1), r.add(stock, 1) },
}
r.stage {
    when = { r.eq(power, 1), r.lt(clock, 9), r.lt(raw, 2) },
    apply = { r.add(raw, 1) },
}
r.stage { apply = { r.add(clock, 1) } }
r.stage { when = { r.eq(clock, 12) }, apply = { r.set(clock, 0) } }

r.on { event = "stop", apply = { r.set(power, 0) } }
r.on { event = "start", apply = { r.set(power, 1) } }
r.on { event = "disconnect", apply = { r.set(linked, 0) } }
r.on { event = "connect", apply = { r.set(linked, 1) } }
r.on { event = "supply", when = { r.lt(raw, 2) }, apply = { r.add(raw, 1) } }
r.on { event = "dispatch", apply = { r.add(shipped, plates), r.set(plates, 0) } }
r.on { event = "dispatch", apply = { r.add(shipped, strips), r.set(strips, 0) } }
