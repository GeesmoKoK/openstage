#!/bin/bash
# packaging/macos/package.sh <build dir> <output dir>: a disk image with the program and its Qt.
# Configure with -DOPENSTAGE_DEPLOY=ON. Not signed with an Apple certificate, only "ad hoc", which Apple silicon needs.
set -euo pipefail
src=$(cd "$(dirname "$0")/../.." && pwd); build=$1; mkdir -p "$2"; out=$(cd "$2" && pwd)
ver=$(sed -n 's/^project(OpenStage VERSION \([0-9.]*\).*/\1/p' "$src/CMakeLists.txt")
work=$(mktemp -d); tree=$work/OpenStage
cmake --install "$build" --prefix "$tree"
app=$tree/OpenStage.app
rm -rf "$app/Contents/PlugIns/qmltooling"
find "$app/Contents/PlugIns/sqldrivers" -type f ! -name '*sqlite*' -delete 2>/dev/null || true   # clients of database servers
# nothing may point at the Qt of this machine
if find "$app" -type f \( -name '*.dylib' -o -perm -100 \) -exec otool -L {} + 2>/dev/null | grep -E '^[[:space:]]+(/Users|/opt|/usr/local)'; then echo "Points outside the program"; exit 1; fi
codesign --force --sign - "$app/Contents/MacOS/osg_vst3scan"
codesign --force --deep --sign - "$app"
mkdir "$work/image"; mv "$app" "$work/image/"; ln -s /Applications "$work/image/Applications"
cp "$src/LICENSE" "$src/THIRD-PARTY.md" "$work/image/"
hdiutil create -volname "OpenStage $ver" -srcfolder "$work/image" -fs HFS+ -format UDZO -ov "$out/OpenStage-$ver-arm64.dmg"
