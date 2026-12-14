# The SDK's parts of a mod's project, for the other tools: . (Join-Path $PSScriptRoot "sdk_parts.ps1")
#
# addons\cinderbox\ in the project, git-ignored there and never part of the mod:
#   cinderbox.gdextension, bin\    the Cinderbox viewer extension (Godot hides bin: its .gdignore)
#   placeholder\                   a humanoid skeleton (no model) and its locomotion clips, what an
#                                  animation pack is made on
#   shaders\                       the game's own shaders (godot\shaders), for a ShaderMaterial
# addons\terrain_3d\, in a project whose project.godot turns its editor plugin on: Terrain3D, git-ignored too

# The extension, into a project. Only the viewer: the peer extension (simulation, networking) is the
# game's alone.
function Copy-SdkExtension([string]$project) {
	$game = Join-Path (Split-Path -Parent $PSScriptRoot) "godot"
	$bin = Join-Path $game "bin"
	if (-not (Get-ChildItem $bin -Filter "libcinderbox.*" -ErrorAction SilentlyContinue)) {
		throw "the extension is not built (godot\bin is empty): cmake --build --preset godot-export"
	}
	$to = Join-Path $project "addons\cinderbox"
	New-Item -ItemType Directory -Force (Join-Path $to "bin") | Out-Null
	Copy-Item (Join-Path $game "cinderbox.gdextension") $to -Force
	[System.IO.File]::WriteAllText((Join-Path $to "bin\.gdignore"), "")
	New-Item -ItemType Directory -Force (Join-Path $to "shaders") | Out-Null
	Copy-Item (Join-Path $game "shaders\*.gdshader*") (Join-Path $to "shaders") -Force
	foreach ($pattern in @("libcinderbox.*.dll", "libcinderbox.*.so", "libcinderbox.*.dylib")) {
		# A library the open editor has loaded cannot be replaced: close the project to update it.
		try { Copy-Item (Join-Path $bin $pattern) (Join-Path $to "bin") -Force -ErrorAction Stop } catch { Write-Warning "$project's extension was not updated (the project is open in Godot?)" }
	}
}

# The placeholder, into a project that has none yet (-Force: again).
function Copy-SdkPlaceholder([string]$project, [switch]$Force) {
	$to = Join-Path $project "addons\cinderbox\placeholder"
	if ((Test-Path (Join-Path $to "skeleton.tscn")) -and -not $Force) { return }
	New-Item -ItemType Directory -Force $to | Out-Null
	Copy-Item (Join-Path (Split-Path -Parent $PSScriptRoot) "sdk\addons\cinderbox\placeholder\*") $to -Force -Recurse
}

# Terrain3D and its editor tools, into a project that asks for it: its project.godot names the plugin
# (tools\sdk.ps1 -Terrain <mod> writes that).
$TerrainPlugin = "res://addons/terrain_3d/plugin.cfg"
function Copy-SdkTerrain([string]$project) {
	if (-not (Select-String -Path (Join-Path $project "project.godot") -SimpleMatch $TerrainPlugin -Quiet)) { return }
	$from = Join-Path (Split-Path -Parent $PSScriptRoot) "sdk\addons\terrain_3d"
	if (-not (Test-Path (Join-Path $from "plugin.cfg"))) { throw "no Terrain3D in sdk\addons: configure a build with the extension (cmake --preset clang-release)" }
	$to = Join-Path $project "addons\terrain_3d"
	# (Its files do not change but with its version: 20 MB, not copied at every build.)
	$have = Join-Path $to "plugin.cfg"
	if ((Test-Path $have) -and (Get-FileHash $have).Hash -eq (Get-FileHash (Join-Path $from "plugin.cfg")).Hash) { return }
	New-Item -ItemType Directory -Force $to | Out-Null
	try { Copy-Item (Join-Path $from "*") $to -Force -Recurse -ErrorAction Stop } catch { Write-Warning "$project's Terrain3D was not updated (the project is open in Godot?)" }
}

# A project's project.godot, with Terrain3D's editor plugin on.
function Enable-SdkTerrain([string]$project) {
	$file = Join-Path $project "project.godot"
	$text = [System.IO.File]::ReadAllText($file)
	if ($text.Contains($TerrainPlugin)) { return }
	if ($text -match '(?m)^enabled=PackedStringArray\((.*)\)') {
		$list = if ($Matches[1]) { $Matches[1] + ", `"$TerrainPlugin`"" } else { "`"$TerrainPlugin`"" }
		$text = $text.Replace($Matches[0], "enabled=PackedStringArray($list)")
	} else {
		$text = $text.TrimEnd() + "`n`n[editor_plugins]`n`nenabled=PackedStringArray(`"$TerrainPlugin`")`n"
	}
	[System.IO.File]::WriteAllText($file, $text)
}
