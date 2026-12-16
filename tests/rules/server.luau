-- Server build input. These local helpers never travel to an observer.
local function bonus(base: number): number
	return base * 2
end

rules.teamAward { points = bonus(5), delivery = "shared" }

rules.contact {
	field = "condition",
	wear = 1,
	visibility = "public",
	delivery = "shared",
}

rules.material {
	source = "condition",
	below = 30,
	normal = "steel",
	worn = "rust",
}
