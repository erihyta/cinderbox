# The SDK's parts of a mod's project, for the other tools: . (Join-Path $PSScriptRoot "sdk_parts.ps1")
#
# addons\cinderbox\ in the project, git-ignored there and never part of the mod:
#   cinderbox.gdextension, bin\    the Cinderbox viewer extension (Godot hides bin: its .gdignore)
#   placeholder\                   a humanoid skeleton (no model) and its locomotion clips, what an
#                                  animation pack is made on
#   shaders\                       the game's own shaders (godot\shaders), for a ShaderMaterial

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
