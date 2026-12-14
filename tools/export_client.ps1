# Exports the Godot client as a standalone Windows game.
#
#   cmake --preset godot-export; cmake --build --preset godot-export
#   powershell -ExecutionPolicy Bypass -File tools\export_client.ps1 [-Output dist\Cinderbox] [-Debug]
#
# Needs Godot's export templates for the version in tools\godot_version.txt, either installed from the
# editor or extracted to %LOCALAPPDATA%\cinderbox-build\tools\godot\templates-<version> (they are
# copied to Godot's template folder).
# Player mods in mods\ (packages) are copied next to the executable.

param(
	[string]$Output = "",
	[string]$Godot = "",
	[switch]$Debug
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if (-not $Output) { $Output = Join-Path $root "dist\Cinderbox" }
$Output = [System.IO.Path]::GetFullPath($Output)
. (Join-Path $PSScriptRoot "godot.ps1")
$Godot = Find-Godot $Godot

$target = if ($Debug) { "template_debug" } else { "template_release" }
# The extensions: the viewer, and the peer that joins servers and simulates.
foreach ($library in @("libcinderbox", "libcinderbox_peer")) {
	$dll = Join-Path $root "godot\bin\$library.windows.$target.x86_64.dll"
	if (-not (Test-Path $dll)) {
		$preset = if ($Debug) { "clang-release" } else { "godot-export" }
		throw "$dll is missing; build it with: cmake --preset $preset; cmake --build --preset $preset"
	}
}

# (Godot names the folder 4.8.stable for 4.8-stable.)
$installed = Join-Path $env:APPDATA ("Godot\export_templates\" + $GodotVersion.Replace("-", "."))
if (-not (Test-Path (Join-Path $installed "windows_release_x86_64.exe"))) {
	$extracted = Join-Path $GodotFolder "templates-$GodotVersion"
	if (-not (Test-Path (Join-Path $extracted "windows_release_x86_64.exe"))) {
		throw "export templates not found; install them from the editor or extract them to $extracted"
	}
	New-Item -ItemType Directory -Force $installed | Out-Null
	Copy-Item (Join-Path $extracted "*") $installed -Force
	Write-Host "installed export templates to $installed"
}

New-Item -ItemType Directory -Force $Output | Out-Null
$project = Join-Path $root "godot"
$exe = Join-Path $Output "Cinderbox.exe"
$mode = if ($Debug) { "--export-debug" } else { "--export-release" }
& $Godot --headless --path $project --import | Out-Null
& $Godot --headless --path $project $mode "Windows" $exe
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $exe)) { throw "export failed" }

# Terrain3D's library is in it, and its licence goes where it does.
New-Item -ItemType Directory -Force (Join-Path $Output "licenses") | Out-Null
Copy-Item (Join-Path $root "godot\addons\terrain_3d\LICENSE.txt") (Join-Path $Output "licenses\Terrain3D.txt") -Force

$mods = Join-Path $root "mods"
if (Test-Path $mods) {
	New-Item -ItemType Directory -Force (Join-Path $Output "mods") | Out-Null
	Copy-Item (Join-Path $mods "*.cbpackage") (Join-Path $Output "mods") -Force
}
Write-Host "exported to ${Output}:"
Get-ChildItem -Recurse $Output | ForEach-Object { Write-Host "  $($_.FullName.Substring($Output.Length + 1))  $($_.Length)" }
