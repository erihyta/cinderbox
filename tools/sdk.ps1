# The Cinderbox SDK: the Godot project a mod's look is made in (sdk\), and the projects made from it.
#
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Setup             put the extension into sdk\, to open it in Godot
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -New <mod>         make server_mods\<mod>\client from it
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Update <mod>      refresh an existing project's SDK parts
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Extensions        copy the built extension into every mod's, character's and the SDK's project
#   powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Starters          rebuild sdk\starters' animation packs
#
# An SDK project's own parts (copied in, git-ignored in a mod's project, never packed into the mod):
#   cinderbox.gdextension, bin\    the Cinderbox viewer extension (build it first: cmake --build --preset godot-export)
#   placeholder\                   the placeholder: a humanoid skeleton (no model) and its locomotion clips
#
# -New gives the project its own files, made from sdk\starters with the mod's name in them:
#   prefabs\<mod>.tscn, .cbsheet                   the item: a CbItem with its body, grips and a muzzle; its
#                                                  sheet: a reaction and a prediction
#   vfx\reactions_<mod>.tscn, .cbsheet             world reactions: a reaction (its sheet)
#   ui\hud_<mod>.tscn                              its HUD
#   animation_packs\<mod>_animations.tscn          an animation pack: the default tree in full, replacing the upper body
#   motion_sets\<mod>_moves.tscn, .cbsheet          a motion: a key that moves the player (its sheet)
# and the server's half, which declares exactly the names those scenes use:
#   server_mods\<mod>\<mod>.cpp                   the rules (C++, compiled into the server)
# Files that are already there are kept: -New on an existing project only adds what is missing.
#
# Then: open the project in Godot, author, and publish with tools\publish_mod.ps1 -Mod <mod>.

param(
	[switch]$Setup,
	[string]$New = "",
	[string]$Update = "",
	[switch]$Starters,
	[switch]$Extensions,
	[string]$Godot = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$sdk = Join-Path $root "sdk"
$game = Join-Path $root "godot"

if (-not $Godot) {
	$Godot = Join-Path $env:LOCALAPPDATA "cinderbox-build\tools\godot\Godot_v4.7.2-stable_win64_console.exe"
}

# The extension, into a project. Only the viewer: the peer extension (simulation, networking) is
# the game's alone.
function Extension([string]$project) {
	$bin = Join-Path $game "bin"
	$extension = Join-Path $game "cinderbox.gdextension"
	if (-not (Test-Path $extension) -or -not (Get-ChildItem $bin -Filter "libcinderbox.*" -ErrorAction SilentlyContinue)) {
		throw "the extension is not built (godot\bin is empty): cmake --build --preset godot-export"
	}
	Copy-Item $extension (Join-Path $project "cinderbox.gdextension") -Force
	$projectBin = Join-Path $project "bin"
	New-Item -ItemType Directory -Force $projectBin | Out-Null
	foreach ($pattern in @("libcinderbox.*.dll", "libcinderbox.*.so", "libcinderbox.*.dylib")) {
		# A library the open editor has loaded cannot be replaced: close the project to update it.
		try { Copy-Item (Join-Path $bin $pattern) $projectBin -Force -ErrorAction Stop } catch { Write-Warning "bin was not updated (the project is open in Godot?)" }
	}
	Remove-Item (Join-Path $projectBin "libcinderbox_peer.*") -Force -ErrorAction SilentlyContinue
}

# The placeholder (a skeleton and its clips), into a mod's project (sdk\ has it already: it is the
# template's). What earlier SDKs put there goes.
function Placeholder([string]$project) {
	$to = Join-Path $project "placeholder"
	New-Item -ItemType Directory -Force $to | Out-Null
	Copy-Item (Join-Path $sdk "placeholder\*") $to -Force -Recurse
	foreach ($old in @("placeholder\mannequin.glb", "placeholder\mannequin.glb.import", "placeholder\bone_map.tres", "bone_maps")) {
		Remove-Item (Join-Path $project $old) -Recurse -Force -ErrorAction SilentlyContinue
	}
}

function Import([string]$project) {
	if (-not (Test-Path $Godot)) { throw "Godot not found at $Godot; pass -Godot" }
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
	Extension $sdk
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
	$text = [System.IO.File]::ReadAllText((Join-Path $sdk "project.godot")).Replace('"Cinderbox SDK"', "`"Cinderbox item: $New`"")
	[System.IO.File]::WriteAllText((Join-Path $project "project.godot"), $text)
	Copy-Item (Join-Path $sdk "export_presets.cfg") $project -Force
	Starter "item.tscn" (Join-Path $project "prefabs\$New.tscn") $New
	Starter "item.cbsheet" (Join-Path $project "prefabs\$New.cbsheet") $New
	Starter "reactions.tscn" (Join-Path $project "vfx\reactions_$New.tscn") $New
	Starter "reactions.cbsheet" (Join-Path $project "vfx\reactions_$New.cbsheet") $New
	Starter "hud.tscn" (Join-Path $project "ui\hud_$New.tscn") $New
	# The starter pack is for a mod that has none of its own yet.
	if (-not (Get-ChildItem (Join-Path $project "animation_packs") -Filter "*.tscn" -ErrorAction SilentlyContinue)) {
		Starter "animation_pack.tscn" (Join-Path $project "animation_packs\${New}_animations.tscn") $New
	}
	Starter "motion_set.tscn" (Join-Path $project "motion_sets\${New}_moves.tscn") $New
	Starter "motion_set.cbsheet" (Join-Path $project "motion_sets\${New}_moves.cbsheet") $New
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
	New-Item -ItemType Directory -Force (Join-Path $project "assets") | Out-Null
	Extension $project
	Placeholder $project
	Import $project
	Write-Host "made ${project} and server_mods\$New\$New.cpp."
	Write-Host "next: build the server (cmake --build --preset clang-release: it finds the new mod, and the editor then knows its names),"
	Write-Host "      publish the look (tools\publish_mod.ps1 -Mod $New), build once more (the server learns the item), and run."
}

if ($Update) {
	$project = if (Test-Path (Join-Path $Update "project.godot")) { (Resolve-Path $Update).Path } else { Join-Path $root "server_mods\$Update\client" }
	if (-not (Test-Path (Join-Path $project "project.godot"))) { throw "no project at $project" }
	# The export preset is the SDK's: what it leaves out of the mod changes with the SDK.
	Copy-Item (Join-Path $sdk "export_presets.cfg") $project -Force
	Extension $project
	Placeholder $project
	Import $project
	Write-Host "updated $project"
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
		Extension $project
		Write-Host "extension -> $project"
	}
}

if (-not ($Setup -or $Starters -or $New -or $Update -or $Extensions)) {
	Write-Host "pass -Setup, -New <mod>, -Update <mod>, -Extensions or -Starters (see the top of this file)"
}
