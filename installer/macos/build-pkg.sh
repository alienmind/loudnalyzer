#!/bin/sh
# Builds Loudnalyzer-<version>-macos.pkg from the macOS artefacts:
#   installer/macos/build-pkg.sh <version> [artefact dir] [out dir]
#   installer/macos/build-pkg.sh --dist-only <version> [artefact dir] [out dir]
# artefact dir defaults to build/Loudnalyzer_artefacts/Release, out dir to build/installer.
# --dist-only writes distribution.xml and stops: it needs no macOS tools, so the XML can be
# checked anywhere.
#
# One component package per format, then productbuild joins them with a distribution.xml
# that offers each one as a choice. A choice exists only if its artefact was built.
# AAX is EXPERIMENTAL: never run in Pro Tools and not PACE-signed.
# Nothing is signed or notarized: Gatekeeper blocks the pkg (see installer/README.md).

set -eu

DIST_ONLY=no
if [ "${1:-}" = --dist-only ]; then DIST_ONLY=yes; shift; fi
[ $# -ge 1 ] || { echo "usage: $0 [--dist-only] <version> [artefact dir] [out dir]" >&2; exit 1; }

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
version=$1
art=${2:-$repo/build/Loudnalyzer_artefacts/Release}
out=${3:-$repo/build/installer}
id=com.alienmind.loudnalyzer

VST3_DIR="/Library/Audio/Plug-Ins/VST3"
AU_DIR="/Library/Audio/Plug-Ins/Components"
AAX_DIR="/Library/Application Support/Avid/Audio/Plug-Ins"

[ -d "$art/VST3/Loudnalyzer.vst3" ] || { echo "no $art/VST3/Loudnalyzer.vst3" >&2; exit 1; }
have_au=no; [ -d "$art/AU/Loudnalyzer.component" ] && have_au=yes
have_app=no; [ -d "$art/Standalone/Loudnalyzer.app" ] && have_app=yes
have_aax=no; [ -d "$art/AAX/Loudnalyzer.aaxplugin/Contents/MacOS" ] && have_aax=yes

mkdir -p "$out"
work=$out/pkg-work
rm -rf "$work"
mkdir -p "$work/packages" "$work/resources"

# --- distribution.xml ---------------------------------------------------------------------

# choice <key> <title> <description> <selected> <location or empty>
choice() {
    loc=
    [ -n "$5" ] && loc=" customLocation=\"$5\""
    cat <<EOF
    <choice id="$1" title="$2" description="$3" start_selected="$4"$loc>
        <pkg-ref id="$id.$1"/>
    </choice>
    <pkg-ref id="$id.$1" version="$version" onConclusion="none">loudnalyzer-$1.pkg</pkg-ref>
EOF
}

{
    cat <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>Loudnalyzer $version</title>
    <organization>$id</organization>
    <welcome file="welcome.txt" mime-type="text/plain"/>
    <license file="LICENSE.txt" mime-type="text/plain"/>
    <options customize="always" require-scripts="false"/>
    <domains enable_anywhere="false" enable_currentUserHome="false" enable_localSystem="true"/>
    <choices-outline>
        <line choice="vst3"/>
EOF
    [ $have_au = yes ] && echo '        <line choice="au"/>'
    [ $have_app = yes ] && echo '        <line choice="app"/>'
    [ $have_aax = yes ] && echo '        <line choice="aax"/>'
    echo '    </choices-outline>'
    choice vst3 "VST3 plugin" "Loudnalyzer.vst3 into $VST3_DIR. Click the location to change it." true "$VST3_DIR"
    [ $have_au = yes ] && choice au "Audio Unit" "Loudnalyzer.component into $AU_DIR. Logic and GarageBand need this one." true "$AU_DIR"
    [ $have_app = yes ] && choice app "Standalone" "Loudnalyzer.app into /Applications. Opens the files of an album, without a DAW." true "/Applications"
    # No customLocation: Pro Tools reads AAX only from its system folder.
    [ $have_aax = yes ] && choice aax "AAX (experimental)" "EXPERIMENTAL: never tested in Pro Tools and not PACE-signed, so only Pro Tools Developer loads it." false ""
    echo '</installer-gui-script>'
} > "$work/distribution.xml"

echo "wrote $work/distribution.xml"
[ $DIST_ONLY = yes ] && exit 0

# --- component packages -------------------------------------------------------------------

# component <key> <bundle> <install location>
component() {
    root=$work/root-$1
    mkdir -p "$root"
    # ditto keeps symlinks and the ad-hoc signature inside the bundle.
    ditto "$2" "$root/$(basename "$2")"
    plist=$work/$1.plist
    pkgbuild --analyze --root "$root" "$plist"
    # pkgbuild makes bundles relocatable by default: Installer would then "upgrade" a copy
    # it finds anywhere on disk (a build folder, say) instead of installing to the location.
    i=0
    while /usr/libexec/PlistBuddy -c "Print :$i" "$plist" >/dev/null 2>&1; do
        # The key is missing for some bundles (seen for the VST3 on macos-latest): Set fails
        # then, so delete it if present and add it.
        /usr/libexec/PlistBuddy -c "Delete :$i:BundleIsRelocatable" "$plist" >/dev/null 2>&1 || true
        /usr/libexec/PlistBuddy -c "Add :$i:BundleIsRelocatable bool false" "$plist"
        i=$((i + 1))
    done
    pkgbuild --root "$root" --component-plist "$plist" --identifier "$id.$1" \
        --version "$version" --install-location "$3" "$work/packages/loudnalyzer-$1.pkg"
}

component vst3 "$art/VST3/Loudnalyzer.vst3" "$VST3_DIR"
[ $have_au = yes ] && component au "$art/AU/Loudnalyzer.component" "$AU_DIR"
[ $have_app = yes ] && component app "$art/Standalone/Loudnalyzer.app" "/Applications"
[ $have_aax = yes ] && component aax "$art/AAX/Loudnalyzer.aaxplugin" "$AAX_DIR"

cat > "$work/resources/welcome.txt" <<EOF
Loudnalyzer $version measures an album and gives each track one gain.

Click Customize to choose formats and folders. Each plugin location can be changed by
clicking it in the Location column. Pro Tools reads AAX only from its own folder.

This installer is not signed or notarized.
EOF
cp "$repo/LICENSE" "$work/resources/LICENSE.txt"

productbuild --distribution "$work/distribution.xml" --package-path "$work/packages" \
    --resources "$work/resources" "$out/Loudnalyzer-$version-macos.pkg"
echo "wrote $out/Loudnalyzer-$version-macos.pkg"
