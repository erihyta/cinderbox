-- Each copy is a connected line. Stages run in declaration order.
-- Read both sides of a transfer before committing either write.
local r = rules
r.graph { copies = 2000, ticks = 60 }

local function register(node, name, limit)
    return r.integer { node = node, name = name, initial = 0, min = 0, max = limit }
end
local clock = register("extractor", "clock", 12)
local raw = register("extractor", "raw", 2)
local made = register("extractor", "made", 1000000)
local stock = register("hopper", "stock", 2)
local press = register("press", "pressTicks", 2)
local cutter = register("cutter", "cutterTicks", 1)
local plates = register("warehouse", "plates", 1000000)
local strips = register("warehouse", "strips", 1000000)

-- Collect finished work before admitting new inputs.
local function collect(timer, product)
    r.stage { when = { r.eq(timer, 1) }, apply = { r.set(timer, 0), r.add(product, 1) } }
end
collect(press, plates)
collect(cutter, strips)
r.stage { when = { r.eq(press, 2) }, apply = { r.sub(press, 1) } }

-- Processors lose power for the first two seconds of every twelve.
-- The press gets first choice. The cutter can take a second unit if available.
local function consume(timer, duration)
    r.stage {
        when = { r.ge(clock, 2), r.eq(timer, 0), r.ge(stock, 1) },
        apply = { r.sub(stock, 1), r.set(timer, duration) },
    }
end
consume(press, 2)
consume(cutter, 1)

-- Limited transfer rate and a bounded buffer propagate backpressure.
r.stage {
    when = { r.ge(raw, 1), r.lt(stock, 2) },
    apply = { r.sub(raw, 1), r.add(stock, 1) },
}
-- The extractor loses power for the last three seconds.
r.stage {
    when = { r.lt(clock, 9), r.lt(raw, 2) },
    apply = { r.add(raw, 1), r.add(made, 1) },
}
r.stage { apply = { r.add(clock, 1) } }
r.stage { when = { r.eq(clock, 12) }, apply = { r.set(clock, 0) } }
