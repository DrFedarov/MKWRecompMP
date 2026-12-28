# The PS5's release, apart from the PC's (tools/release/README.md, "PS5 release").
#
#   tools/release/ps5.ps1 [-Tools <mkwrecompmp-ps5-tools-N.tar.gz>] [-DryRun]   makes the installers and a signed DRAFT, which
#                                                                              only the repository's own people see
#   tools/release/ps5.ps1 -Publish                                             a second call: makes that draft public
#
# Tag ps5-v<VERSION>, never "Latest": the mod's updater, the README's links and the server's image follow the PC's releases.
# -Tools: the ready Linux, for the release that tools.json's address names. Needs Python with pyinstaller, backports.zstd and
# cryptography, the release key (as release.ps1), WSL with Infinity's library built and podman, and gh signed in.
param([string]$Tools, [string]$Python = 'python', [switch]$Publish, [switch]$DryRun)
$ErrorActionPreference = 'Stop'
$github = 'anarqz/MKWRecompMP'
$repo = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
Set-Location -LiteralPath $repo
$version = (Get-Content -LiteralPath "$repo/VERSION" -Raw).Trim()
if ($version -cnotmatch '^\d+\.\d+\.\d+$') { throw "version ${version}: a PS5 release is X.Y.Z (VERSION)" }
$tag = "ps5-v$version"

$head = git rev-parse HEAD
if (git status --porcelain --untracked-files=no) { throw "there are changes that aren't committed" }
$said = gh release view $tag -R $github --json isDraft,targetCommitish,assets 2>&1
if ($LASTEXITCODE -eq 0) { $there = "$said" | ConvertFrom-Json }
elseif ("$said" -match 'release not found') { $there = $null }
else { throw "GitHub doesn't say whether there is a release ${tag}: $said" }
if ($there -and -not $there.isDraft) { throw "$tag is already published: a version is never released twice" }

$spec = Get-Content -LiteralPath "$repo/ps5/installer/tools.json" -Raw | ConvertFrom-Json
$image = Split-Path $spec.url -Leaf
$carries = $spec.url -like "*/download/$tag/*"      # this release is the one that has the ready Linux
$want = @('MKWRecompMP-PS5-Setup.exe', 'MKWRecompMP-PS5-Setup.AppImage', 'SHA256SUMS', 'SHA256SUMS.sig') + @(if ($carries) { $image }) | Sort-Object

if ($Publish) {
    if (-not $there) { throw "there is no draft $tag" }
    if ($there.targetCommitish -ne $head) { throw "the draft $tag is of $($there.targetCommitish), not of this commit ($head): make it again" }
    if ((@($there.assets.name | Sort-Object) -join ' ') -ne ($want -join ' ')) { throw "the draft $tag holds $($there.assets.name -join ', '), not $($want -join ', ')" }
    if ($DryRun) { Write-Host "dry run: the draft $tag is complete and of this commit; nothing was published"; return }
    gh release edit $tag -R $github --draft=false --latest=false
    if ($LASTEXITCODE -ne 0) { throw 'gh release edit failed' }
    if ((gh api "repos/$github/releases/latest" --jq .tag_name) -eq $tag) { throw "$tag is marked Latest: fix it now (gh release edit $tag --latest=false)" }
    Write-Host "published $tag"
    return
}

if (-not $DryRun) {
    $where = gh api "repos/$github/compare/$head...main" --jq .status 2>$null
    if ($LASTEXITCODE -ne 0 -or $where -notin 'identical', 'ahead') { throw "GitHub's main doesn't have this commit, $($head.Substring(0, 8)): push it first" }
}
if ($carries) {
    if (-not $Tools) { throw "-Tools <$image>: this release carries it (ps5/installer/tools.json)" }
    if ((Split-Path $Tools -Leaf) -ne $image -or (Get-FileHash -LiteralPath $Tools).Hash -ne $spec.sha256) { throw "$Tools is not the one in tools.json" }
}
& $Python ps5/installer/make.py
if ($LASTEXITCODE -ne 0) { throw 'make.py failed' }
$dist = "$repo/ps5/installer/dist"
$files = @("$dist/MKWRecompMP-PS5-Setup.exe", "$dist/MKWRecompMP-PS5-Setup.AppImage") + @(if ($carries) { (Resolve-Path -LiteralPath $Tools).Path })
$key = if ($env:MKWMP_RELEASE_KEY) { $env:MKWMP_RELEASE_KEY } else { Join-Path $HOME '.mkwmp/release-ed25519.key' }
Push-Location -LiteralPath $dist
try { & $Python -I "$repo/tools/release/sign_sums.py" "ps5-$version" $key @files; if ($LASTEXITCODE -ne 0) { throw 'sign_sums.py failed' } } finally { Pop-Location }
$files += "$dist/SHA256SUMS", "$dist/SHA256SUMS.sig"
if ($DryRun) { Write-Host "dry run: nothing uploaded; the draft $tag would hold:"; Get-Item -LiteralPath $files | ForEach-Object { '{0,12:N0}  {1}' -f $_.Length, $_.Name }; return }
$notes = "$dist/notes.md"
[IO.File]::WriteAllText($notes, [IO.File]::ReadAllText("$repo/tools/release/ps5-notes.md").Replace('{version}', $version))
if ($there) { gh release edit $tag -R $github --draft --target $head --notes-file $notes }
else { gh release create $tag -R $github --draft --latest=false --target $head --title "MKWRecompMP $version for PS5" --notes-file $notes }
if ($LASTEXITCODE -ne 0) { throw 'making the draft failed' }
gh release upload $tag -R $github --clobber @files
if ($LASTEXITCODE -ne 0) { throw 'gh release upload failed' }
Write-Host "the draft $tag is ready and not public. Install with its files, then: tools/release/ps5.ps1 -Publish"