#!/bin/bash
# The package: one UFS2 image (.ffpkg) that ShadowMountPlus mounts as the title (/app0), with the title, the game code
# built from the player's own copy, the translated shaders, the mod's texts and the first settings. build.sh runs it.
#
# The game itself is not in it: the player's .nup goes beside it, in the data folder the title reads and writes
# (<homebrew>/PPSA99180/mkwmp/, port/runtime/platform/ps5_sys.c ps5_boot: the .nup there, whatever its name).
# Made from the player's own copy of the game: for them only, never shared.
set -euo pipefail
: "${WORK:?}" "${OUT:?}" "${GAME:?}" "${VERSION:?}"
B=$WORK/port/build TREE=$OUT/tree PKG=$OUT/PPSA99180.ffpkg
rm -rf "$TREE" "$PKG" "$OUT/package.json"
mkdir -p "$TREE/spirv" "$TREE/mods/mkwmp/i18n"
cp -a "$B/ps5/title/PPSA99180/." "$TREE/"                       # eboot.bin, sce_sys/, sce_module/
cp -a "$WORK/port/game/exefs" "$TREE/exefs"
cp -a "$B/pipeline-pairs.bin" "$TREE/"
cp "$WORK/ps5/mkwmp.ini.ps5" "$TREE/mkwmp.ini"                  # copied to the data folder when there is none
find "$WORK/mkwmp/native/probe/i18n" -maxdepth 1 -name '*.json' -not -name map.json -exec cp {} "$TREE/mods/mkwmp/i18n/" \;
# The shaders as shaders.pack alone (every program's SPIR-V and reflection: gfx_shader_pack.c), not the 46 000 loose files
# too: the image stays under 2 GiB, past which this makefs (Debian's 20190105) fails writing. The pack counts only while
# its folder was not written after it: it is stamped last.
cp "$B"/spirv/*.tsv "$TREE/spirv/" 2>/dev/null || true
cp "$B/spirv/shaders.pack" "$TREE/spirv/"
touch "$TREE/spirv/shaders.pack"
for f in eboot.bin sce_sys/param.json sce_module/libc.prx exefs/main.npdm; do
    [[ -s $TREE/$f ]] || { echo "missing in the package: $f" >&2; exit 1; }
done
# 15 % free room (with none, makefs sized the image too small and failed writing past its end), 32 KiB blocks
makefs -t ffs -o version=2,bsize=32768,fsize=4096,optimization=space,minfree=0 -b 15% -f 10% "$PKG" "$TREE"
rm -rf "$TREE"
python3 -I - "$PKG" "$OUT/package.json" "$GAME" "$VERSION" <<'EOF'
import hashlib, json, os, struct, sys
pkg, out, game, version = sys.argv[1:]
with open(pkg, "rb") as f:
    f.seek(8192 + 1372)     # UFS2's superblock, where this makefs writes it
    if struct.unpack("<I", f.read(4))[0] != 0x19540119:
        sys.exit("the package is not a UFS2 image")
    f.seek(0)
    digest = hashlib.file_digest(f, "sha256").hexdigest()
name = ".".join(game) if len(game) == 3 else game
with open(out, "w") as f:
    json.dump({"version": version, "game": name, "size": os.path.getsize(pkg), "sha256": digest}, f)
    f.write("\n")
EOF