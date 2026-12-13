# Cooks a mod project into a package (.cbpackage, step 6b): what the game uses of a mod, read by our
# own package reader, built and drawn by our code. A player's own mod (a restyle: mods_src/<name>) goes
# to mods\<name>.cbpackage, which the game uses from its mods folders over what it and the server's packages
# ship; tools\publish_mod.ps1 cooks a server mod's look with it into the workshop.
#
#   powershell -ExecutionPolicy Bypass -File tools\cook_mod.ps1 -Project mods_src\example_neon [-Output mods\example_neon.cbpackage] [-Mod name]
#
# The project is imported, its items, characters, animation packs and motions baked, the names its
# scenes use checked against what the server's mods declare, and then cooked (cook_package.gd): every
# look, HUD and sound compared with its scene. What cannot be cooked stops it, said: there is no pack
# to fall back on (M305). Until M305.1 this was pack_mod.ps1, which made a Godot pack.

param(
	[Parameter(Mandatory = $true)][string]$Project,
	[string]$Output = "",
	[string]$Mod = "",
	[string]$Godot = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$Project = (Resolve-Path $Project).Path
$name = Split-Path -Leaf $Project
if (-not $Mod) { $Mod = $name }
if (-not $Output) { $Output = Join-Path $root "mods\$name.cbpackage" }
New-Item -ItemType Directory -Force (Split-Path -Parent $Output) | Out-Null
$Output = [System.IO.Path]::GetFullPath($Output)

. (Join-Path $PSScriptRoot "godot.ps1")
$Godot = Find-Godot $Godot

# The project needs the viewer extension to load its scenes, and the placeholder skeleton its animation
# packs are made on: the SDK's parts, in its addons\cinderbox and never part of the mod.
. (Join-Path $PSScriptRoot "sdk_parts.ps1")
Copy-SdkExtension $Project
Copy-SdkPlaceholder $Project

& $Godot --headless --path $Project --import | Out-Null

# Baked again from the scenes that ship (saving one in the editor already did; a bake that changes
# nothing writes nothing), into .cinderbox. Then what the scenes name (an event, a field in a condition,
# an action, an item kind) against what the server's mods declare (.cinderbox\names.cfg, written by the
# server's build): a name nobody declares would read as 0 in the game and say nothing.
$scripts = Join-Path $root "godot\addons\cinderbox_maps"
& $Godot --headless --path $Project --script (Join-Path $scripts "bake_mod.gd")
if ($LASTEXITCODE -ne 0) { throw "a scene could not be baked (see above)" }
& $Godot --headless --path $Project --script (Join-Path $scripts "check_names.gd")
if ($LASTEXITCODE -ne 0) { throw "a scene names something no mod declares (see above)" }
& $Godot --headless --path $Project --script (Join-Path $scripts "cook_package.gd") -- $Mod $Output | Out-Host
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $Output)) { throw "the package could not be cooked (see above)" }
Write-Host "cooked ${Output}"
