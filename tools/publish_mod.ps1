# Publishes a server mod's look, or a character, as a workshop item.
#
#   powershell -ExecutionPolicy Bypass -File tools\publish_mod.ps1 -Mod pistol [-Workshop DIR]
#   powershell -ExecutionPolicy Bypass -File tools\publish_mod.ps1 -Character critter [-Workshop DIR]
#   powershell -ExecutionPolicy Bypass -File tools\publish_mod.ps1 -All [-Workshop DIR]
#       (every server mod with a client project, then every character; it stops at one that fails)
#
# 1. Packs server_mods\<mod>\client, or characters\<name>\client (a Godot project, see its "Mod"
#    export preset), with pack_mod.ps1, which bakes what the server reads first: item bodies and
#    characters, from the scenes that ship. Players get baked files; nothing is converted when
#    they join.
# 2. Cooks the item (step 6b, M299, M300: godot\addons\cinderbox_maps\cook_item.gd, in the project):
#    the project's simulation files and sheets, which the server reads, its item kinds' looks (each
#    compared with its scene), and the pack, for what is not cooked yet; read back by the item reader
#    before it is written.
# 3. Names the item by the SHA-256 of the cooked file: the identity servers announce and clients
#    check.
# 4. Installs it into the local workshop (what subscribing will do once there is a real workshop):
#    <workshop>\<mod>\<sha256>.cbitem, by default the game's user folder, user://workshop.
# 5. Records the hash in server_mods\<mod>\client_item.cfg (commit it with the mod), and copies it
#    to bin\items\<mod>.item in this project's existing builds, so a server knows it at once.
#
# The game server never sends items: players need the exact item the server names.

param(
	[string]$Mod = "",
	[string]$Character = "",
	[string]$Workshop = "",
	[string]$Godot = "",
	[switch]$All
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if ($All) {
	# Every server mod with a client project, then every character, one after another.
	$pass = @{}
	if ($Workshop) { $pass.Workshop = $Workshop }
	if ($Godot) { $pass.Godot = $Godot }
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

$temp = Join-Path ([System.IO.Path]::GetTempPath()) "cinderbox-item-$Mod.zip"
$packArgs = @{ Project = $project; Output = $temp }
if ($Godot) { $packArgs.Godot = $Godot }
& (Join-Path $PSScriptRoot "pack_mod.ps1") @packArgs | Out-Host

if (-not $Godot) {
	$Godot = Join-Path $env:LOCALAPPDATA "cinderbox-build\tools\godot\Godot_v4.7.2-stable_win64_console.exe"
}
$cooked = Join-Path ([System.IO.Path]::GetTempPath()) "cinderbox-item-$Mod.cbitem"
$cookItem = Join-Path $root "godot\addons\cinderbox_maps\cook_item.gd"
& $Godot --headless --path $project --script $cookItem -- $Mod $temp $cooked | Out-Host
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $cooked)) { throw "the item could not be cooked (see above)" }
Remove-Item -Force $temp

$sha = (Get-FileHash -Algorithm SHA256 $cooked).Hash.ToLowerInvariant()
$itemDir = Join-Path $Workshop $Mod
New-Item -ItemType Directory -Force $itemDir | Out-Null
$item = Join-Path $itemDir "$sha.cbitem"
Move-Item -Force $cooked $item

$manifest = Join-Path $home_ "client_item.cfg"
$what = if ($Character) { "the $Mod character" } else { "the $Mod mod's look" }
$text = "# The workshop item players need for $what (written by tools\publish_mod.ps1): a cooked item,`n# <workshop>\$Mod\<sha256>.cbitem.`nsha256=$sha`n"
[System.IO.File]::WriteAllText($manifest, $text)

$builds = Join-Path (Join-Path $env:LOCALAPPDATA "cinderbox-build") (Split-Path -Leaf $root)
if (Test-Path $builds) {
	Get-ChildItem $builds -Directory | ForEach-Object {
		$bin = Join-Path $_.FullName "bin"
		if (Test-Path (Join-Path $bin "cb_server.exe")) {
			New-Item -ItemType Directory -Force (Join-Path $bin "items") | Out-Null
			[System.IO.File]::WriteAllText((Join-Path $bin "items\$Mod.item"), $text)
			Write-Host "  server in $bin now announces it"
		}
	}
}

Write-Host "published ${Mod}: $sha"
Write-Host "  workshop: $item"
Write-Host "  manifest: $manifest"
