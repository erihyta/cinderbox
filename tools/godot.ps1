# Where this machine's Godot is, for the other tools: . (Join-Path $PSScriptRoot "godot.ps1")
#
# The version is tools\godot_version.txt, the one place that names it (CI reads it too). The tools
# look for it in %LOCALAPPDATA%\cinderbox-build\tools\godot: put both .exe files of Godot's Windows
# zip there. Every tool takes -Godot <path> to use another one.

$GodotVersion = (Get-Content (Join-Path $PSScriptRoot "godot_version.txt") -TotalCount 1).Trim()
$GodotFolder = Join-Path $env:LOCALAPPDATA "cinderbox-build\tools\godot"

# The path of the Godot to run: $given if it is one, else this machine's. Throws when there is none.
# The console program prints what the game prints; -Window is the one without a console.
function Find-Godot([string]$given, [switch]$Window) {
	$suffix = if ($Window) { "" } else { "_console" }
	$path = if ($given) { $given } else { Join-Path $GodotFolder "Godot_v${GodotVersion}_win64$suffix.exe" }
	if (-not (Test-Path $path)) {
		throw "Godot not found at $path; pass -Godot, or put there what is in https://github.com/godotengine/godot/releases/download/$GodotVersion/Godot_v${GodotVersion}_win64.exe.zip"
	}
	return $path
}
