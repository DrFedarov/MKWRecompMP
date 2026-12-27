# The mod's part of a release (tools/release/release.ps1 runs it; .github/workflows/probe-linux.yml too): builds the mod for
# mkw-recomp, for Windows and Linux, and leaves it in -Out as ONE working file. Nothing is uploaded or signed here.
#
#   mkwmp-mod-build.zip    the mod's package as native/probe/build_plugin.py --package lays it out (mkwmp/ with mod.json,
#                          plugin/ with both systems' libraries, Infinity's, the voice and camera libraries, the updater,
#                          i18n/). make_zips.py checks it and makes mkwmp-mod-<version>.zip of it.
#
#   tools/release/windows.ps1 -Zig C:\tools\zig\zig.exe [-Out C:\tmp\rel]
#
# Needs: Zig 0.15, Python, the voice library's sources (native/voice/fetch.py), and for Infinity's library Rust with the
# targets x86_64-pc-windows-msvc and x86_64-unknown-linux-gnu and cargo-zigbuild. The version is VERSION's.
param([Parameter(Mandatory)][string]$Zig, [string]$Out, [string]$Python = 'python')
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$Version = (Get-Content -LiteralPath "$repo/VERSION" -Raw).Trim()
if ($Version -cnotmatch '^\d+\.\d+\.\d+(-rc\.(0|[1-9]\d*))?$') { throw "version ${Version}: a release is X.Y.Z, a test version X.Y.Z-rc.N" }
if (-not $Out) { $Out = Join-Path ([IO.Path]::GetTempPath()) "mkwmp-release-$Version" }
if (Test-Path -LiteralPath $Out) { Remove-Item -LiteralPath $Out -Recurse -Force -Confirm:$false }
New-Item -ItemType Directory -Force $Out | Out-Null

# As .github/workflows/probe-linux.yml lays the mod out: both systems' voice and camera libraries, then the plugin and
# the package.
$steps = @(
    @("$repo/native/voice/build.py", '--zig', $Zig),
    @("$repo/native/voice/build.py", '--zig', $Zig, '--target', 'linux'),
    @("$repo/native/camera/build.py", '--zig', $Zig, '--target', 'windows'),
    @("$repo/native/camera/build.py", '--zig', $Zig, '--target', 'linux'),
    @("$repo/native/probe/build_plugin.py", '--zig', $Zig, '--target', 'all', '--package', '--version', $Version))
foreach ($step in $steps) {
    & $Python -I @step | Select-Object -Last 3
    if ($LASTEXITCODE -ne 0) { throw "native build failed: $($step -join ' ')" }
}
$zip = "$repo/native/probe/build/plugin/mkwmp-mod.zip"
if (-not (Test-Path -LiteralPath $zip)) { throw "build_plugin.py --package left no $zip" }
$work = Join-Path $Out 'mkwmp-mod-build.zip'
Copy-Item -LiteralPath $zip -Destination $work

Get-Item -LiteralPath $work | ForEach-Object { '{0,12:N0}  {1}' -f $_.Length, $_.Name }
