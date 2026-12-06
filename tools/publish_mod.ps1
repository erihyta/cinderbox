# Publishes a server mod's look, or a character, as a package.
#
#   powershell -ExecutionPolicy Bypass -File tools\publish_mod.ps1 -Mod pistol [-Workshop DIR]
#   powershell -ExecutionPolicy Bypass -File tools\publish_mod.ps1 -Character critter [-Workshop DIR]
#   powershell -ExecutionPolicy Bypass -File tools\publish_mod.ps1 -All [-Workshop DIR]
#       (every server mod with a client project, then every character; it stops at one that fails)
#   ... [-Store DIR]   also adds it to a store (a folder players fetch from) with cb_store, which
#                      refuses what the package reader or the store's limits refuse (M305.2)
#
# 1. Cooks server_mods\<mod>\client, or characters\<name>\client (a Godot project) with
#    cook_mod.ps1: imported, baked first (item bodies, characters, animation packs, motions: what the
#    server reads), its names checked, then cooked by cook_package.gd: its simulation files and sheets,
#    which the server reads, and its looks, HUDs and sounds, which the game builds with our code (each
#    compared with its scene), read back by the package reader before it is written. No pack (M305): what
#    cannot be cooked stops it.
# 2. Names the package by the SHA-256 of the cooked file: the identity servers announce and clients
#    check.
# 3. Installs it into the local workshop (what subscribing will do once there is a real workshop):
#    <workshop>\<mod>\<sha256>.cbpackage, by default the game's user folder, user://workshop.
# 4. Records the hash in server_mods\<mod>\package.cfg (commit it with the mod), and copies it
#    to bin\packages\<mod>.package in this project's existing builds, so a server knows it at once.
#
# The game server never sends packages: players need the exact package the server names.

param(
	[string]$Mod = "",
	[string]$Character = "",
	[string]$Workshop = "",
	[string]$Godot = "",
	[string]$Store = "",
	[switch]$All
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if ($All) {
	# Every server mod with a client project, then every character, one after another.
	$pass = @{}
	if ($Workshop) { $pass.Workshop = $Workshop }
	if ($Godot) { $pass.Godot = $Godot }
	if ($Store) { $pass.Store = $Store }
	$published = @()
	foreach ($kind in @("server_mods", "characters")) {
		foreach ($dir in (Get-ChildItem (Join-Path $root $kind) -Directory | Sort-Object Name)) {
			if (-not (Test-Path (Join-Path $dir.FullName "client\project.godot"))) { continue }
			$one = $pass.Clone()
			if ($kind -eq "server_mods") { $one.Mod = $dir.Name } else { $one.Character = $dir.Name }
			& $PSCommandPath @one
			$published += $dir.Name
		}
	}
	Write-Host "published $($published.Count): $($published -join ', ')"
	return
}
if ($Character) {
	$Mod = $Character
	$home_ = Join-Path $root "characters\$Character"
} elseif ($Mod) {
	$home_ = Join-Path $root "server_mods\$Mod"
} else {
	throw "pass -Mod <server mod> or -Character <character>"
}
$project = Join-Path $home_ "client"
if (-not (Test-Path (Join-Path $project "project.godot"))) { throw "no client project at $project" }
if (-not $Workshop) {
	# user:// of the game project ("Cinderbox" in godot\project.godot).
	$Workshop = Join-Path $env:APPDATA "Godot\app_userdata\Cinderbox\workshop"
}

if (-not $Godot) {
	$Godot = Join-Path $env:LOCALAPPDATA "cinderbox-build\tools\godot\Godot_v4.7.2-stable_win64_console.exe"
}
# Imported, baked, checked and cooked (cook_mod.ps1; no pack since M305).
$cooked = Join-Path ([System.IO.Path]::GetTempPath()) "cinderbox-package-$Mod.cbpackage"
& (Join-Path $PSScriptRoot "cook_mod.ps1") -Project $project -Mod $Mod -Output $cooked -Godot $Godot | Out-Host
if (-not (Test-Path $cooked)) { throw "the package could not be cooked (see above)" }

$sha = (Get-FileHash -Algorithm SHA256 $cooked).Hash.ToLowerInvariant()
$packageDir = Join-Path $Workshop $Mod
New-Item -ItemType Directory -Force $packageDir | Out-Null
$package = Join-Path $packageDir "$sha.cbpackage"
Move-Item -Force $cooked $package

$manifest = Join-Path $home_ "package.cfg"
$what = if ($Character) { "the $Mod character" } else { "the $Mod mod's look" }
$text = "# The package players need for $what (written by tools\publish_mod.ps1):`n# <workshop>\$Mod\<sha256>.cbpackage.`nsha256=$sha`n"
[System.IO.File]::WriteAllText($manifest, $text)

$builds = Join-Path (Join-Path $env:LOCALAPPDATA "cinderbox-build") (Split-Path -Leaf $root)
if (Test-Path $builds) {
	Get-ChildItem $builds -Directory | ForEach-Object {
		$bin = Join-Path $_.FullName "bin"
		if (Test-Path (Join-Path $bin "cb_server.exe")) {
			New-Item -ItemType Directory -Force (Join-Path $bin "packages") | Out-Null
			[System.IO.File]::WriteAllText((Join-Path $bin "packages\$Mod.package"), $text)
			Write-Host "  server in $bin now announces it"
		}
	}
}

if ($Store) {
	# Into the store too, through its check (the package reader, the store's limits).
	$cbStore = Get-ChildItem $builds -Recurse -Filter "cb_store.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
	if (-not $cbStore) { throw "no cb_store.exe in $builds (cmake --build --preset clang-release)" }
	& $cbStore.FullName add $Store $package | Out-Host
	if ($LASTEXITCODE -ne 0) { throw "the store refused it (see above)" }
}

Write-Host "published ${Mod}: $sha"
Write-Host "  workshop: $package"
Write-Host "  manifest: $manifest"
