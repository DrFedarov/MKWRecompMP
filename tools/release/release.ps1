# A whole MKWRecompMP release from this Windows PC (tools/release/README.md). Nothing is released by CI.
#
#   tools/release/release.ps1 -Zig C:\tools\zig\zig.exe [-DryRun]   builds it all and stops at a signed DRAFT, which only
#                                                                   the repository's own people see, to be tried
#   tools/release/release.ps1 -Publish [-DryRun]                    a second call: makes that draft public
#
# Both refuse a commit that GitHub's main doesn't have, and a checkout with changes that aren't committed. The version is
# VERSION's: X.Y.Z (tag v<version>, "Latest") or X.Y.Z-rc.N (tag alpha-v<version>, a GitHub prerelease that is never
# "Latest"); anything else is refused, and so is a version that is public already.
#
# The draft, in order:
#   1. the server: cargo zigbuild of the crate mkwmp (bin `server`) for Linux (x86_64-unknown-linux-musl and
#      aarch64-unknown-linux-musl, static) and Windows (x86_64-pc-windows-gnu);
#   2. the mod: tools/release/windows.ps1 (voice, camera, the plugin and Infinity's library for both systems, the package);
#   3. the PS5 installer: ps5/installer/make.py (the .exe and the .AppImage; Infinity's library for the PS5 as
#      ps5/build/build.sh left it in WSL). -Tools: the ready Linux it downloads, when tools.json says this release has it;
#   4. make_zips.py: mkwmp-server-<version>.zip and mkwmp-mod-<version>.zip, and infinity.json and infinity-texts.json
#      beside them (the repository's: what Infinity's site and Launcher read); it refuses a file with a folder of a user of
#      this PC in it. sign_sums.py: SHA256SUMS and SHA256SUMS.sig over the zips and the installer, with the release key
#      (MKWMP_RELEASE_KEY, default ~/.mkwmp/release-ed25519.key: never in a repository, never printed);
#   -DryRun stops here and lists the files: GitHub is only read.
#   5. the draft release <tag> of this commit (title "MKWRecompMP <version>"; notes: the top section of
#      tools/release/notes.md, up to its first "---", which must name "MKWRecompMP <version>"), new or brought up to date,
#      with exactly those assets.
# -Publish downloads the draft's files, checks that it is of this commit and that they belong together, and makes it
# public (a test version as a prerelease, and an error if GitHub's "Latest" is the test version afterwards). -DryRun: the
# checks alone.
#
# Needs: Rust stable with five targets (rustup target add x86_64-unknown-linux-musl aarch64-unknown-linux-musl
# x86_64-pc-windows-gnu for the server, x86_64-pc-windows-msvc x86_64-unknown-linux-gnu for Infinity's library),
# cargo-zigbuild, Zig 0.15, Python 3 with the `cryptography` package, the voice library's sources
# (native/voice/fetch.py), for the PS5 installer pyinstaller and backports.zstd and WSL with podman, the submodules (git submodule update --init), and gh signed in to the repository.
param([string]$Zig, [string]$Python = 'python', [string]$Out, [string]$Tools, [switch]$Publish, [switch]$DryRun)
$ErrorActionPreference = 'Stop'
$github = 'anarqz/MKWRecompMP'
$repo = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
Set-Location -LiteralPath $repo

function Invoke-Native([string]$what, [scriptblock]$run) {
    & $run
    if ($LASTEXITCODE -ne 0) { throw "$what failed (exit $LASTEXITCODE)" }
}

$version = (Get-Content -LiteralPath "$repo/VERSION" -Raw).Trim()
if ($version -cmatch '^\d+\.\d+\.\d+$') { $tag = "v$version"; $alpha = $false }
elseif ($version -cmatch '^\d+\.\d+\.\d+-rc\.(0|[1-9]\d*)$') { $tag = "alpha-v$version"; $alpha = $true }
else { throw "version ${version}: a release is X.Y.Z, a test version X.Y.Z-rc.N (VERSION)" }
$kind = @(if ($alpha) { '--prerelease', '--latest=false' } else { '--latest' })   # @(): one flag stays an array (a string would splat as characters)
$zips = "mkwmp-server-$version.zip", "mkwmp-mod-$version.zip"
$spec = Get-Content -LiteralPath "$repo/ps5/installer/tools.json" -Raw | ConvertFrom-Json
$linux = Split-Path $spec.url -Leaf                 # what the PS5 installer downloads: an asset of one release alone
$carries = $spec.url -ceq "https://github.com/$github/releases/download/$tag/$linux"
$ps5 = @('MKWRecompMP-PS5-Setup.exe', 'MKWRecompMP-PS5-Setup.AppImage') + @(if ($carries) { $linux })
$signed = @($zips) + $ps5
$want = @($signed + 'SHA256SUMS', 'SHA256SUMS.sig', 'infinity.json', 'infinity-texts.json' | Sort-Object)
if ($Publish -and ($Zig -or $Out -or $Tools)) { throw '-Publish is a call of its own: it builds nothing' }
if (-not $Publish) {
    if (-not $Zig) { throw '-Zig <zig.exe>, or -Publish for the draft that is there' }
    $key = if ($env:MKWMP_RELEASE_KEY) { $env:MKWMP_RELEASE_KEY } else { Join-Path $HOME '.mkwmp/release-ed25519.key' }
    if (-not (Test-Path -LiteralPath $key -PathType Leaf)) { throw "no release key at $key (set MKWMP_RELEASE_KEY)" }
    if ($carries) {
        if (-not $Tools) { throw "-Tools <$linux>: this release carries it (ps5/installer/tools.json)" }
        if ((Split-Path $Tools -Leaf) -cne $linux -or (Get-FileHash -LiteralPath $Tools -Algorithm SHA256).Hash -ne $spec.sha256) { throw "$Tools is not the one in tools.json" }
        $Tools = (Resolve-Path -LiteralPath $Tools).Path
    } elseif ($Tools) { throw "-Tools: tools.json has it in another release, $($spec.url)" }
}

# This very commit, and GitHub's main has it
$head = git rev-parse HEAD
if ($LASTEXITCODE -ne 0) { throw 'git rev-parse HEAD failed' }
$changed = @(git status --porcelain --untracked-files=no)
if ($LASTEXITCODE -ne 0 -or $changed) { throw "there are changes that aren't committed:`n$($changed -join "`n")" }
$where = gh api "repos/$github/compare/$head...main" --jq .status 2>$null   # how main is, seen from this commit
if ($LASTEXITCODE -ne 0 -or $where -notin 'identical', 'ahead') {
    throw "GitHub's main ($github) doesn't have this commit, $($head.Substring(0, 8)): push it first"
}

# What GitHub has of this version: by its tag, as the API's list of releases doesn't always have a draft
$said = gh release view $tag -R $github --json isDraft,targetCommitish,assets 2>&1
if ($LASTEXITCODE -eq 0) { $there = "$said" | ConvertFrom-Json }
elseif ("$said" -match 'release not found') { $there = $null }
else { throw "GitHub doesn't say whether there is a release ${tag}: $said" }
if ($there -and -not $there.isDraft) { throw "$tag is already published: a version is never released twice" }

function Assert-Assets {
    $have = @(gh release view $tag -R $github --json assets --jq '.assets[].name' | Sort-Object)
    if ($LASTEXITCODE -ne 0 -or ($have -join "`n") -ne ($want -join "`n")) {
        throw "the draft $tag holds:`n$($have -join "`n")`nnot these assets:`n$($want -join "`n")`ndelete the others, then run this again"
    }
}

if ($Publish) {
    if (-not $there) { throw "there is no draft ${tag}: release.ps1 -Zig <zig.exe> makes it" }
    if ($there.targetCommitish -ne $head) { throw "the draft $tag is of $($there.targetCommitish), not of this commit ($head): make it again" }
    Assert-Assets
    $check = Join-Path ([IO.Path]::GetTempPath()) "mkwmp-publish-$PID"
    New-Item -ItemType Directory $check | Out-Null
    try {
        Invoke-Native 'gh release download' { gh release download $tag -R $github --dir $check }
        $sums = Get-Content -LiteralPath (Join-Path $check 'SHA256SUMS')
        if ($sums[0] -cne "# mkwmp $version") { throw "SHA256SUMS of the draft is of another version: $($sums[0])" }
        foreach ($name in $want) {
            $sha = (Get-FileHash -LiteralPath (Join-Path $check $name) -Algorithm SHA256).Hash.ToLowerInvariant()
            if ($name -in $signed -and "$sha  $name" -cnotin $sums) { throw "$name of the draft is not the one in its SHA256SUMS" }
            if ($name -like 'infinity*' -and $sha -ne (Get-FileHash -LiteralPath "$repo/$name" -Algorithm SHA256).Hash) { throw "$name of the draft is not the repository's" }
        }
    } finally { Remove-Item -LiteralPath $check -Recurse -Force -Confirm:$false }
    if ($DryRun) { Write-Host "dry run: the draft $tag is complete and of this commit; nothing was published"; return }
    Invoke-Native 'gh release edit' { gh release edit $tag -R $github --draft=false @kind }
    if ($alpha) {
        $latest = gh api "repos/$github/releases/latest" --jq .tag_name 2>$null
        if ($latest -eq $tag) { throw "$tag is marked Latest: fix it now (gh release edit $tag -R $github --prerelease --latest=false)" }
    }
    Write-Host "published $tag"
    return
}

# The notes: only this version's, as a "---" glued to the next heading would carry older sections along.
$notes = Join-Path ([IO.Path]::GetTempPath()) "mkwmp-notes-$version.md"
$top = [Collections.Generic.List[string]]::new()
foreach ($line in Get-Content -LiteralPath "$repo/tools/release/notes.md" -Encoding utf8) {
    if ($line -match '^---\s*$') { break }
    $top.Add($line)
}
if (-not ($top -join "`n").Contains("MKWRecompMP $version")) { throw "tools/release/notes.md: the top section is not MKWRecompMP $version" }
$named = [regex]::Matches(($top -join "`n"), 'MKWRecompMP \d+\.\d+\.\d+(-rc\.\d+)?\*\*').Count
if ($named -ne 1) { throw "tools/release/notes.md: the top section names $named versions; end it with a line holding only ---" }
[IO.File]::WriteAllText($notes, ($top -join "`n") + "`n", [Text.UTF8Encoding]::new($false))

# 1. the server, with no folder of this PC in it (folders.py has the same for the mod)
if (-not $Out) { $Out = Join-Path ([IO.Path]::GetTempPath()) "mkwmp-release-$version" }
if (Test-Path -LiteralPath $Out) { Remove-Item -LiteralPath $Out -Recurse -Force -Confirm:$false }
New-Item -ItemType Directory -Force $Out | Out-Null
$env:PATH = (Split-Path $Zig -Parent) + [IO.Path]::PathSeparator + $env:PATH   # cargo-zigbuild runs `zig`
$flags = ConvertTo-Json -Compress @("--remap-path-prefix=$HOME=~", "--remap-path-prefix=$repo=mkwmp", '--cfg=no_folders')
foreach ($target in 'x86_64-unknown-linux-musl', 'aarch64-unknown-linux-musl', 'x86_64-pc-windows-gnu') {
    Invoke-Native "cargo zigbuild ($target)" { cargo zigbuild --release --manifest-path rust/Cargo.toml -p mkwmp --target $target --config "target.$target.rustflags=$flags" }
}
Copy-Item -LiteralPath 'rust/target/x86_64-unknown-linux-musl/release/server' -Destination (Join-Path $Out 'server')
Copy-Item -LiteralPath 'rust/target/aarch64-unknown-linux-musl/release/server' -Destination (Join-Path $Out 'server-aarch64')
Copy-Item -LiteralPath 'rust/target/x86_64-pc-windows-gnu/release/server.exe' -Destination (Join-Path $Out 'server.exe')

# 2. the mod
$modOut = Join-Path $Out 'mod'
& "$PSScriptRoot/windows.ps1" -Zig $Zig -Python $Python -Out $modOut
Copy-Item -LiteralPath (Join-Path $modOut 'mkwmp-mod-build.zip') -Destination $Out

# 3. the PS5 installer
Invoke-Native 'ps5/installer/make.py' { & $Python -X utf8 "$repo/ps5/installer/make.py" }
foreach ($name in $ps5) { Copy-Item -LiteralPath $(if ($name -ceq $linux) { $Tools } else { "$repo/ps5/installer/dist/$name" }) -Destination $Out }

# 4. the zips and the signed list
Invoke-Native 'make_zips.py' { & $Python -I "$repo/tools/release/make_zips.py" $version $Out }
Push-Location -LiteralPath $Out
try { Invoke-Native 'sign_sums.py' { & $Python -I "$repo/tools/release/sign_sums.py" $version $key @signed } } finally { Pop-Location }
$files = $want | ForEach-Object { Join-Path $Out $_ }
if ($DryRun) {
    Write-Host "dry run: nothing uploaded; the draft $tag would hold:"
    Get-Item -LiteralPath $files | ForEach-Object { '{0,12:N0}  {1}' -f $_.Length, $_.Name }
    return
}

# 5. the draft with exactly these assets
if ($there) { Invoke-Native 'gh release edit' { gh release edit $tag -R $github --draft --target $head --title "MKWRecompMP $version" --notes-file $notes } }
else { Invoke-Native 'gh release create' { gh release create $tag -R $github --draft @kind --target $head --title "MKWRecompMP $version" --notes-file $notes } }
Invoke-Native 'gh release upload' { gh release upload $tag -R $github --clobber @files }
Assert-Assets
Write-Host "the draft $tag is ready and not public. Try its files ($Out has them too), then: tools/release/release.ps1 -Publish"
