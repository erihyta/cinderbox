-- The owning player's key starts and stops acceleration in the prop's local frame.
rules.heldForce {
	entity = "props.thruster",
	key = "Y",
	axis = "facing",
	acceleration = 160, -- m/s²
}
