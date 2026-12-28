#!/bin/bash
# The installer for a Linux PC, as one file: ps5/installer/dist/MKWRecompMP-PS5-Setup.AppImage. make.py runs this.
#
#   bash ps5/installer/image/make_appimage.sh      (x86_64, podman or docker; needs mksquashfs)
#
# The program is frozen in Ubuntu 22.04, whose glibc 2.35 is the oldest it then runs on: SteamOS 3.5, Ubuntu 22.04, Debian 12,
# Fedora 36 and newer. It brings Python, Tk, the Noto fonts and proot; a desktop has the rest.
set -euo pipefail
HERE=$(cd "$(dirname "$0")/.." && pwd) ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
NAME=MKWRecompMP-PS5-Setup
PROOT=https://github.com/proot-me/proot/releases/download/v5.5.0/proot
PROOT_SHA=db185300a9daabbce86aca7632d8c7fdc4249f6f153171954013b70c5f491ec0
RUNTIME=https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64
RUNTIME_SHA=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
BOX=$(command -v podman || command -v docker) || { echo "podman or docker is needed" >&2; exit 2; }
for f in source.tar.gz source.id tools.json; do [[ -f $HERE/$f ]] || { echo "no $HERE/$f: run make.py" >&2; exit 2; }; done

C=$(mktemp -d); trap 'rm -rf "$C"' EXIT
S=$C/src
mkdir -p "$S/art" "$S/data/port/tools/prepare" "$S/data/port/recomp"
cp "$HERE"/{app,builder,console,machine}.py "$S/"
cp "$HERE"/{source.tar.gz,source.id,tools.json} "$ROOT/LICENSE" "$ROOT/ps5/NOTICE" "$S/data/"
cp "$ROOT/ps5/port/tools/prepare/nup.py" "$S/data/port/tools/prepare/"
cp "$ROOT/ps5/port/recomp/versions.py" "$S/data/port/recomp/"
cp "$ROOT"/assets/launcher/Art/{logo,step-server,step-game,step-online,step-done}.png "$ROOT/assets/launcher/mkwmp-256.png" "$S/art/"
get() { curl -fsSL -o "$3" "$1"; echo "$2  $3" | sha256sum -c --quiet; }
get "$PROOT" "$PROOT_SHA" "$S/proot"; chmod 755 "$S/proot"
get "$RUNTIME" "$RUNTIME_SHA" "$C/runtime"

cat > "$S/Containerfile" <<'EOF'
FROM docker.io/library/ubuntu:22.04
RUN apt-get update -q && DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends \
        python3 libpython3.10 python3-tk python3-pip binutils fonts-noto-core ca-certificates \
    && pip install -q pyinstaller==6.22.3 backports.zstd==1.9.0
COPY . /src/
RUN cd /src && python3 -m PyInstaller --noconfirm --log-level WARN --onedir --name MKWRecompMP-PS5 \
        --add-data data:. --add-data art:art --add-binary proot:. app.py \
    && mkdir -p /out/fonts && cp -a dist/MKWRecompMP-PS5 /out/app \
    && cp /usr/share/fonts/truetype/noto/NotoSans-Regular.ttf /usr/share/fonts/truetype/noto/NotoSans-Bold.ttf \
          /usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf /usr/share/fonts/truetype/noto/NotoSansMath-Regular.ttf /out/fonts/ \
    && cp /usr/share/doc/fonts-noto-core/copyright /out/fonts/LICENSE
EOF
"$BOX" build -q -t mkwrecompmp-ps5-appimage "$S" > /dev/null
id=$("$BOX" create mkwrecompmp-ps5-appimage /bin/true)
"$BOX" cp "$id:/out" "$C/AppDir"
"$BOX" rm "$id" > /dev/null; "$BOX" rmi mkwrecompmp-ps5-appimage > /dev/null

A=$C/AppDir
cat > "$A/AppRun" <<'EOF'
#!/bin/sh
# The fonts of the AppImage beside the system's own (machine.py clean_env keeps this from the programs it starts)
APPDIR=${APPDIR:-$(dirname "$(readlink -f "$0")")}
export FONTCONFIG_FILE="$APPDIR/fonts/fonts.conf"
exec "$APPDIR/app/MKWRecompMP-PS5" "$@"
EOF
cat > "$A/fonts/fonts.conf" <<'EOF'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig>
  <dir prefix="relative">.</dir>
  <dir>/usr/share/fonts</dir>
  <cachedir prefix="xdg">fontconfig</cachedir>
</fontconfig>
EOF
printf '[Desktop Entry]\nType=Application\nName=MKWRecompMP for PS5\nExec=MKWRecompMP-PS5\nIcon=mkwrecompmp-ps5\nCategories=Game;\nTerminal=false\nStartupWMClass=MKWRecompMP-PS5\n' \
    > "$A/mkwrecompmp-ps5.desktop"
cp "$ROOT/assets/launcher/mkwmp-256.png" "$A/mkwrecompmp-ps5.png"
ln -s mkwrecompmp-ps5.png "$A/.DirIcon"
chmod 755 "$A/AppRun"
mksquashfs "$A" "$C/fs" -root-owned -noappend -comp zstd -Xcompression-level 19 -quiet -no-progress
mkdir -p "$HERE/dist"
cat "$C/runtime" "$C/fs" > "$HERE/dist/$NAME.AppImage"
chmod 755 "$HERE/dist/$NAME.AppImage"
ls -la "$HERE/dist/$NAME.AppImage"