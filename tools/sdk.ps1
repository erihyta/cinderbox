# The Cinderbox SDK: the Godot project a mod's look is made in (sdk\), and the projects made from it.
#
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Setup             put the extension into sdk\, to open it in Godot
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -New <mod>         make server_mods\<mod>\client from it
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -New <mod> -Map    a map to start from instead (no C++)
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Terrain <mod>     Terrain3D and its tools into an existing project
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Update <mod>      refresh an existing project's SDK parts
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Extensions        copy the SDK's parts (the built extension) into every mod's, character's and the SDK's project
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Starters          rebuild sdk\starters' animation packs
#
# The SDK's own parts of a project are in its addons\cinderbox (tools\sdk_parts.ps1): the viewer extension
# (build it first: cmake --build --preset godot-export) and the placeholder skeleton with its clips.
#
# -New gives the project its own files, made from sdk\starters with the mod's name in them:
#   scenes\prefabs\<mod>.tscn                      the item: a CbItem with its body, grips and a muzzle
#   scenes\vfx\reactions_<mod>.tscn                world reactions
#   scenes\ui\hud_<mod>.tscn                       its HUD
#   scenes\animations\<mod>_animations.tscn        an animation pack: the default tree in full, replacing the upper body
#   scenes\motions\<mod>_moves.tscn                a motion set: a key that moves the player
#   rules\<mod>.cbsheet, reactions_<mod>.cbsheet,  their rules sheets: a reaction and a prediction, a world
#     <mod>_moves.cbsheet                          reaction, an ability
#   assets\                                        what is brought in: sounds, clips, models
# and the server's half, which declares exactly the names those scenes use:
#   server_mods\<mod>\<mod>.cpp                   the rules (C++, compiled into the server)
# With -Map it makes scenes\<mod>.tscn alone: a small map (a floor, a ramp, crates, a wall that breaks, where
# players appear), baked: Test mod plays it at once. Terrain3D is in the project, to sculpt a terrain with.
# Files that are already there are kept: -New on an existing project only adds what is missing.
#
# Then: open the project in Godot, author, and publish with tools\publish_mod.ps1 -Mod <mod>.

param(
	[switch]$Setup,
	[string]$New = "",
	[switch]$Map,
	[string]$Update = "",
	[string]$Terrain = "",
	[switch]$Starters,
	[switch]$Extensions,
	[string]$Godot = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$sdk = Join-Path $root "sdk"
$game = Join-Path $root "godot"

. (Join-Path $PSScriptRoot "godot.ps1")
if ($Setup -or $Starters -or $New -or $Update -or $Terrain) { $Godot = Find-Godot $Godot }

. (Join-Path $PSScriptRoot "sdk_parts.ps1")

function Import([string]$project) {
	& $Godot --headless --path $project --import | Out-Null
}

# A starter, with the mod's name in it. Kept if the mod already has that file.
function Starter([string]$name, [string]$target, [string]$mod) {
	if (Test-Path $target) {
		Write-Host "  kept $target"
		return
	}
	$source = Join-Path $sdk "starters\$name"
	if (-not (Test-Path $source)) { throw "no starter $source (run tools\sdk.ps1 -Starters)" }
	New-Item -ItemType Directory -Force (Split-Path -Parent $target) | Out-Null
	$text = [System.IO.File]::ReadAllText($source).Replace("MODNAME", $mod)
	# A copy is a file of its own: Godot gives it a new id.
	$text = [regex]::Replace($text, '^(\[gd_scene[^\]]*?) uid="uid://[a-z0-9]+"', '$1')
	[System.IO.File]::WriteAllText($target, $text)
	Write-Host "  made $target"
}

if ($Setup -or $Starters) {
	Copy-SdkExtension $sdk
	Import $sdk
	if ($Starters) {
		& $Godot --headless --path $sdk --script (Join-Path $game "addons\cinderbox_maps\make_sdk_starters.gd")
		if ($LASTEXITCODE -ne 0) { throw "the starter packs could not be built (see above)" }
	}
	Write-Host "the SDK is ready: open $sdk in Godot"
}

if ($New) {
	if ($New -notmatch '^[a-z][a-z0-9_]*$') { throw "a mod's name is lower case letters, digits and _ (it is its folder and the start of its names)" }
	$project = Join-Path $root "server_mods\$New\client"
	New-Item -ItemType Directory -Force $project | Out-Null
	if (-not (Test-Path (Join-Path $project "project.godot"))) {
		$text = [System.IO.File]::ReadAllText((Join-Path $sdk "project.godot")).Replace('"Cinderbox SDK"', "`"Cinderbox mod: $New`"")
		[System.IO.File]::WriteAllText((Join-Path $project "project.godot"), $text)
	}
}

if ($New -and $Map) {
	Starter "map.tscn" (Join-Path $project "scenes\$New.tscn") $New
	Enable-SdkTerrain $project
	Copy-SdkExtension $project
	Copy-SdkTerrain $project
	Import $project
	# (Baked, so the server's build knows a map's mod: it runs only when its map is played.)
	& $Godot --headless --path $project --script (Join-Path $game "addons\cinderbox_maps\bake_mod.gd")
	if ($LASTEXITCODE -ne 0) { throw "the map could not be baked (see above)" }
	Write-Host "made ${project}."
	Write-Host "next: open it in Godot and press Test mod (or tools\test_mod.ps1 -Mod $New)."
} elseif ($New) {
	Starter "item.tscn" (Join-Path $project "scenes\prefabs\$New.tscn") $New
	Starter "item.cbsheet" (Join-Path $project "rules\$New.cbsheet") $New
	Starter "reactions.tscn" (Join-Path $project "scenes\vfx\reactions_$New.tscn") $New
	Starter "reactions.cbsheet" (Join-Path $project "rules\reactions_$New.cbsheet") $New
	Starter "hud.tscn" (Join-Path $project "scenes\ui\hud_$New.tscn") $New
	# The starter pack is for a mod that has none of its own yet.
	if (-not (Get-ChildItem (Join-Path $project "scenes\animations") -Filter "*.tscn" -ErrorAction SilentlyContinue)) {
		Starter "animation_pack.tscn" (Join-Path $project "scenes\animations\${New}_animations.tscn") $New
	}
	Starter "motion_set.tscn" (Join-Path $project "scenes\motions\${New}_moves.tscn") $New
	Starter "motion_set.cbsheet" (Join-Path $project "rules\${New}_moves.cbsheet") $New
	# The server's half: the rules, declaring exactly the names the starter scenes use. Kept if the mod
	# has one already.
	$code = Join-Path $root "server_mods\$New\$New.cpp"
	if (Test-Path $code) {
		Write-Host "  kept $code"
	} else {
		$class = -join (($New -split "_") | Where-Object { $_ } | ForEach-Object { $_.Substring(0, 1).ToUpper() + $_.Substring(1) })
		$text = [System.IO.File]::ReadAllText((Join-Path $sdk "starters\server_mod.cpp")).Replace("MODCLASS", $class).Replace("MODNAME", $New)
		[System.IO.File]::WriteAllText($code, $text)
		Write-Host "  made $code"
	}
	foreach ($folder in @("assets\sfx", "assets\clips")) { New-Item -ItemType Directory -Force (Join-Path $project $folder) | Out-Null }
	Copy-SdkExtension $project
	Copy-SdkPlaceholder $project -Force
	Import $project
	Write-Host "made ${project} and server_mods\$New\$New.cpp."
	Write-Host "next: build the server (cmake --build --preset clang-release: it finds the new mod, and the editor then knows its names),"
	Write-Host "      publish the look (tools\publish_mod.ps1 -Mod $New), build once more (the server learns the item), and run."
}

if ($Update) {
	$project = if (Test-Path (Join-Path $Update "project.godot")) { (Resolve-Path $Update).Path } else { Join-Path $root "server_mods\$Update\client" }
	if (-not (Test-Path (Join-Path $project "project.godot"))) { throw "no project at $project" }
	Copy-SdkExtension $project
	Copy-SdkPlaceholder $project -Force
	Copy-SdkTerrain $project
	Import $project
	Write-Host "updated $project"
}

if ($Terrain) {
	$project = Join-Path $root "server_mods\$Terrain\client"
	if (-not (Test-Path (Join-Path $project "project.godot"))) { throw "no project at $project" }
	Enable-SdkTerrain $project
	Copy-SdkTerrain $project
	Import $project
	Write-Host "Terrain3D is in ${project}: open it in Godot and add a Terrain3D node to its map"
}

# The extension alone, into every project that has a copy of it (each mod's and character's look,
# the player mods' projects in mods_src, and the SDK): after the extension was built again, so their
# editors (and their cooks) know the nodes as they are now.
if ($Extensions) {
	$projects = @($sdk)
	foreach ($parent in @("server_mods", "characters")) {
		$projects += Get-ChildItem (Join-Path $root $parent) -Directory -ErrorAction SilentlyContinue |
			ForEach-Object { Join-Path $_.FullName "client" } | Where-Object { Test-Path (Join-Path $_ "project.godot") }
	}
	$projects += Get-ChildItem (Join-Path $root "mods_src") -Directory -ErrorAction SilentlyContinue |
		ForEach-Object { $_.FullName } | Where-Object { Test-Path (Join-Path $_ "project.godot") }
	foreach ($project in $projects) {
		Copy-SdkExtension $project
		if ($project -ne $sdk) { Copy-SdkPlaceholder $project }
		Copy-SdkTerrain $project
		Write-Host "extension -> $project"
	}
}

if (-not ($Setup -or $Starters -or $New -or $Update -or $Terrain -or $Extensions)) {
	Write-Host "pass -Setup, -New <mod>, -Update <mod>, -Terrain <mod>, -Extensions or -Starters (see the top of this file)"
}
