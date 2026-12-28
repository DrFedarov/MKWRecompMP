# Releasing MKWRecompMP

Manual, from this Windows PC. A release is the **mod** for mkw-recomp and the **server**, nothing else: the
MKWMP launcher was retired in 1.6.5 and is no longer built (1.7.0 is the first release without it). Publishing a
release also starts `.github/workflows/server-image.yml`, the only part CI builds: the same server as a Docker image,
from the release's tag, `ghcr.io/infinitymp/mkwrecompmp-server:<version>` and `:latest`, for amd64 and arm64, with a
build provenance attestation (`gh attestation verify`, docs/HOSTING.md 1.5); it can also be run by hand with the
tag. The detail is in the header of each script.

1. Set the version in `VERSION` (and `version` in `rust/Cargo.toml`). Write the notes at the top of
   `tools/release/notes.md` and the section in `CHANGELOG.md`. The release gets only that top section (up to its first
   `---`), never the older versions below it. The notes say what this version changes: no line on how old versions
   update. Commit and push.
2. `tools/release/release.ps1 -Zig <zig.exe>`: builds the server (Linux x86-64, Linux aarch64 and Windows) and the mod
   (with voice chat, the camera and Infinity's library, for Windows and Linux), makes the two zips, signs `SHA256SUMS`, and
   puts the six files into a **draft**. It stops there: only the repository's own people see a draft, and nobody is
   offered it. With `-DryRun` it builds and signs the same files on this PC, and GitHub is only read.
3. Try the draft's files: `mkwmp-mod-<version>.zip` in the game.
4. `tools/release/release.ps1 -Publish`: a call of its own, which builds nothing. It downloads the draft, checks its six
   files and makes it public. With `-DryRun` it only checks.

Both calls refuse a commit that isn't on GitHub's `main` and a checkout with changes that aren't committed; `-Publish` also
refuses a draft of another commit. A zip with a folder of a user of this PC, or a game server's address, in any file is refused too (`folders.py`): the
servers come from Beholder's list alone.

The release key is `~/.mkwmp/release-ed25519.key` on this PC (or `MKWMP_RELEASE_KEY`): never in a repository, never
printed. `windows.ps1` alone builds the mod's package.

The image needs the repository's secret `GHCR_TOKEN`, a token that may write to the organization's packages
(`write:packages`): this repository is not the organization's, and its own token can't. Without it the workflow stops with an
error and `:latest` stays the last image; run it by hand with the tag once the secret is there.

The release holds exactly six assets: `mkwmp-mod-<version>.zip`, `mkwmp-server-<version>.zip`, `SHA256SUMS`,
`SHA256SUMS.sig` (`# mkwmp <version>` in the signed list, signed with the release key), and the repository's
`infinity.json` and `infinity-texts.json`, which Infinity's site and Launcher read (`infinity.json` names the other by
its size and SHA-256: `make_zips.py` checks it). The mod zip carries
`LICENSE`, `NOTICE.md` and `licenses/` too (`make_zips.py` refuses one without them).

## Stable release: `X.Y.Z`

Tag `v<version>`, marked **Latest**. Every mod on the Stable channel offers it in Options › About; a server that names
it as `minModVersion` makes it required for online play there.

## PS5 release: `ps5-v<version>`

The PS5 has releases of its own, with the version of the mod that is in it. Nothing of a PC's release is in them, and the mod's
updater, the README's links and the server's image pass them by (never "Latest").

1. Make the ready Linux only when something in `ps5/toolchain/` or `ps5/installer/image/` changed: raise `IMAGE` in
   `ps5/installer/image/make_image.sh`, run it, and write its size, SHA-256 and address into `ps5/installer/tools.json`. It is an
   asset of the first release that needs it; later ones name that same address.
2. `ps5/build/build.sh` with your own `.nup`, and try the package on a PS5. It also leaves Infinity's library where `make.py`
   takes it from.
3. Commit and push. `tools/release/ps5.ps1 [-Tools <the ready Linux>]` makes the installers (Windows and Linux), signs `SHA256SUMS`, and puts them into
   a **draft**, with the notes of `tools/release/ps5-notes.md`. `-DryRun` uploads nothing.
4. Install with the draft's own files, then `tools/release/ps5.ps1 -Publish`.

Never put a `PPSA99180.ffpkg` or a `.nup` in a release: they are the game.

## Test version (the alpha channel): `X.Y.Z-rc.N`

The same four steps with a version like `1.7.1-rc.1`. The scripts then, by themselves:

- tag the release **`alpha-v<version>`** (`alpha-v1.7.1-rc.1`), not `v<version>`;
- create and publish it as a GitHub **prerelease** with `--latest=false`, and `-Publish` stops with an error if
  GitHub's "Latest" is the test version afterwards;
- refuse any other suffix (`-beta.1`, `-rc1`, `-rc.01`): only `-rc.N` is a test version.

Everything else is the same: the same six assets, the same release key. The mod's updater verifies a test version
exactly as it verifies a stable one.

Who gets it: mods whose **Options › About › Update channel** is **Alpha** (the mod setting `update_channel = alpha`),
the highest of stable and `-rc.N`. A mod on **Stable** never does. `deploy-mkwmp-server.sh` and README's download
links follow "Latest", and the server image's `latest` tag follows stable releases: none of them sees a test version,
whose image is `<version>` and `alpha`.

Order of things:

- `1.7.1-rc.1`, `1.7.1-rc.2`, … then the release `1.7.1` (plain version, `v1.7.1`, Latest): alpha players get it
  too, since `1.7.1` is newer than `1.7.1-rc.N`.
- Never reuse a version, and never publish a test version below the newest stable release (nobody would take it).
- Withdrawing a test version: delete the GitHub release (and its tag). Alpha players who already have it stay on it
  until the next one; switching the channel back to Stable offers the newest stable release again only once it is
  newer than theirs.
