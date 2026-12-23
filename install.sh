#!/bin/bash
# Installs STC for the current user, keeping earlier versions for rollback.
#
#   ./install.sh               Build, run the unit checks and install this tree.
#   ./install.sh --binary F    Install an already built binary.
#   install.sh --rollback      Switch back to the previously installed version.
#   install.sh --status        Show the installed versions.
#   install.sh --uninstall     Remove the program. Settings and state stay.
#   --keep N                   Keep the last N versions instead of 3.
#
# Each version goes to ~/.local/lib/stc/versions/<version>-<sha>/ with this
# script and the documentation. ~/.local/lib/stc/current points at the active
# one and is switched in one rename, so a running STC is never touched: it
# keeps its version until "STC: Restart" or the next start. ~/.local/bin/stc
# and the desktop entry go through current. --prefix DIR replaces ~/.local.
set -euo pipefail

app_id=io.github.stc.Editor
prefix="$HOME/.local"
mode=install
binary=""
keep=3
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

usage() { sed -n '2,/^set -/{/^#/s/^# \{0,1\}//p}' "${BASH_SOURCE[0]}"; }
die() { echo "install.sh: $*" >&2; exit 1; }

while (($#)); do
    case $1 in
        --prefix) prefix=${2:?--prefix needs a folder}; shift ;;
        --binary) binary=${2:?--binary needs a file}; shift ;;
        --keep) keep=${2:?--keep needs a number}; shift ;;
        --rollback) mode=rollback ;;
        --status) mode=status ;;
        --uninstall) mode=uninstall ;;
        -h|--help) usage; exit 0 ;;
        *) die "unknown option $1 (see --help)" ;;
    esac
    shift
done
[[ $keep =~ ^[0-9]+$ ]] && ((keep >= 2)) || die "--keep needs a number of at least 2"
prefix=$(realpath -m "$prefix")

lib="$prefix/lib/stc"
versions="$lib/versions"
bin="$prefix/bin"
apps="$prefix/share/applications"
icons="$prefix/share/icons/hicolor/scalable/apps"
mime="$prefix/share/mime"

# Switches a symbolic link in one rename, so it always points somewhere valid.
relink() {  # target link
    ln -sfn "$1" "$2.new.$$"
    mv -T "$2.new.$$" "$2"
}

version_of() {  # link -> version folder name, or nothing
    [[ -L $1 ]] && basename "$(readlink "$1")" || true
}

# Version folders whose binary a running process uses, even after deletion.
in_use() {
    local exe
    for exe in /proc/[0-9]*/exe; do
        exe=$(readlink "$exe" 2>/dev/null) || continue
        exe=${exe% (deleted)}
        if [[ $exe == "$versions"/*/stc ]]; then basename "$(dirname "$exe")"; fi
    done | sort -u
}

status() {
    local current previous busy name mark
    current=$(version_of "$lib/current")
    previous=$(version_of "$lib/previous")
    if [[ -z $current ]]; then
        echo "STC is not installed in $prefix."
        return
    fi
    busy=$(in_use)
    echo "Installed in $lib:"
    for name in $(ls -t "$versions"); do
        mark=""
        [[ $name == "$current" ]] && mark+=" (current)"
        [[ $name == "$previous" ]] && mark+=" (previous)"
        grep -qx "$name" <<<"$busy" && mark+=" (running)"
        echo "  $name$mark"
    done
    echo "Command: $bin/stc"
}

prune() {
    local current previous busy name count=0
    current=$(version_of "$lib/current")
    previous=$(version_of "$lib/previous")
    busy=$(in_use)
    for name in $(ls -t "$versions"); do
        count=$((count + 1))
        [[ $name == "$current" || $name == "$previous" ]] && continue
        ((count <= keep)) && continue
        if grep -qx "$name" <<<"$busy"; then
            echo "Keeping $name: a running STC uses it."
            continue
        fi
        rm -rf "${versions:?}/$name"
        echo "Removed old version $name."
    done
}

# The icon theme's own index, when it is there, hides icons added after it was
# written. A newer folder time makes programs look again; the index is renewed.
refresh_icons() {
    local theme="$prefix/share/icons/hicolor"
    [[ -d $theme ]] || return 0
    touch "$theme"
    if [[ -f $theme/icon-theme.cache ]] && command -v gtk-update-icon-cache >/dev/null; then
        gtk-update-icon-cache -q -t -f "$theme" || true
    fi
}

refresh_types() {
    if command -v update-mime-database >/dev/null; then update-mime-database "$mime" || true; fi
}

desktop_entry() {
    local data=$1
    mkdir -p "$apps" "$icons"
    sed "s|@BIN@|$bin/stc|g" "$data/$app_id.desktop.in" >"$apps/$app_id.desktop.new.$$"
    mv -f "$apps/$app_id.desktop.new.$$" "$apps/$app_id.desktop"
    cp -f "$data/$app_id.svg" "$icons/$app_id.svg.new.$$"
    mv -f "$icons/$app_id.svg.new.$$" "$icons/$app_id.svg"
    refresh_icons
    # The type of *.project.stc, so the file manager opens projects with STC.
    if [[ -f $data/$app_id.xml ]]; then
        mkdir -p "$mime/packages"
        cp -f "$data/$app_id.xml" "$mime/packages/$app_id.xml.new.$$"
        mv -f "$mime/packages/$app_id.xml.new.$$" "$mime/packages/$app_id.xml"
        refresh_types
    fi
    if command -v desktop-file-validate >/dev/null; then
        desktop-file-validate "$apps/$app_id.desktop" | grep -v ': hint: ' || true
    fi
    # Lists STC under "Open With" for Python, TeX and text files. It does not
    # change which application opens them by default.
    if command -v update-desktop-database >/dev/null; then update-desktop-database -q "$apps" || true; fi
}

install() {
    local data="$here/data" id dest version ver previous tmp
    if [[ -z $binary ]]; then
        [[ -f $here/CMakeLists.txt ]] || die "no source tree here; use --binary FILE"
        "$here/build.sh"
        echo "Running the unit checks…"
        "$here/build/stc-unit"
        binary="$here/build/stc"
    fi
    [[ -x $binary ]] || die "$binary is not an executable file"
    [[ -f $data/$app_id.desktop.in ]] || die "missing $data/$app_id.desktop.in"
    version=$("$binary" --version) || die "$binary --version failed"
    [[ $version =~ ^STC\ ([0-9][0-9A-Za-z.+~-]*)$ ]] || die "unexpected version: $version"
    ver=${BASH_REMATCH[1]}
    id="$ver-$(sha256sum "$binary" | cut -c1-12)"
    if [[ -e $bin/stc && ! -L $bin/stc ]]; then
        die "$bin/stc exists and is not STC's link; move it away first"
    fi
    if [[ -L $bin/stc && $(readlink "$bin/stc") != "$lib/current/stc" ]]; then
        die "$bin/stc points to $(readlink "$bin/stc"), not to an installed STC; remove it first"
    fi

    mkdir -p "$versions" "$bin"
    dest="$versions/$id"
    if [[ ! -d $dest ]]; then
        tmp="$versions/.$id.$$"
        rm -rf "$tmp"
        mkdir -p "$tmp/data"
        cp "$binary" "$tmp/stc"
        chmod 755 "$tmp/stc"
        cp "${BASH_SOURCE[0]}" "$tmp/install.sh"
        cp "$data/$app_id.desktop.in" "$data/$app_id.svg" "$data/$app_id.xml" "$tmp/data/"
        # DejaVu Sans Mono, the default editor font, under its own free license.
        if [[ -d $data/fonts ]]; then cp -r "$data/fonts" "$tmp/data/"; fi
        # The dictionaries the spelling check starts with.
        if [[ -d $data/dictionaries ]]; then cp -r "$data/dictionaries" "$tmp/data/"; fi
        # File icons for the side bar, from the FileIcons package (MIT).
        if [[ -d $data/icons ]]; then cp -r "$data/icons" "$tmp/data/"; fi
        for doc in README.md CHANGELOG.md LICENSE LICENSE.LGPL-2.1 THIRD_PARTY.txt; do
            [[ -f $here/$doc ]] && cp "$here/$doc" "$tmp/"
        done
        if [[ -d $here/docs ]]; then cp -r "$here/docs" "$tmp/"; fi
        mv -T "$tmp" "$dest"
    fi
    touch "$dest"  # Newest first in the version list.

    previous=$(version_of "$lib/current")
    if [[ -n $previous && $previous != "$id" ]]; then
        relink "versions/$previous" "$lib/previous"
    fi
    relink "versions/$id" "$lib/current"
    relink "$lib/current/stc" "$bin/stc"
    desktop_entry "$dest/data"
    prune

    echo "Installed STC $ver ($id)."
    [[ -n $previous && $previous != "$id" ]] && echo "The previous version, $previous, stays available: $lib/current/install.sh --rollback"
    if [[ -n $(in_use | grep -vx "$id" || true) ]]; then
        echo "A running STC keeps its version. Run \"STC: Restart\" in it, or quit and start STC again."
    fi
    case ":$PATH:" in
        *":$bin:"*) ;;
        *) echo "Note: $bin is not on PATH. Start STC from the applications menu or as $bin/stc." ;;
    esac
}

rollback() {
    local current previous
    current=$(version_of "$lib/current")
    previous=$(version_of "$lib/previous")
    [[ -n $current ]] || die "STC is not installed in $prefix"
    [[ -n $previous && -x $versions/$previous/stc ]] || die "there is no previous version to go back to"
    relink "versions/$previous" "$lib/current"
    relink "versions/$current" "$lib/previous"
    desktop_entry "$versions/$previous/data"
    echo "Switched back to $previous. $current stays installed; --rollback again returns to it."
    if [[ -n $(in_use) ]]; then
        echo "A running STC keeps its version until \"STC: Restart\" or the next start."
    fi
}

uninstall() {
    [[ -d $lib ]] || die "STC is not installed in $prefix"
    [[ -L $bin/stc && $(readlink "$bin/stc") == "$lib/current/stc" ]] && rm -f "$bin/stc"
    rm -f "$apps/$app_id.desktop" "$icons/$app_id.svg"
    refresh_icons
    if [[ -f $mime/packages/$app_id.xml ]]; then
        rm -f "$mime/packages/$app_id.xml"
        refresh_types
    fi
    if command -v update-desktop-database >/dev/null; then update-desktop-database -q "$apps" 2>/dev/null || true; fi
    if [[ -n $(in_use) ]]; then
        echo "A running STC continues until it quits."
    fi
    rm -rf "${lib:?}"
    echo "STC was removed from $prefix."
    echo "Settings in ${XDG_CONFIG_HOME:-$HOME/.config}/stc and unsaved text, sessions and logs in"
    echo "${XDG_STATE_HOME:-$HOME/.local/state}/stc were kept. Delete them yourself if you no longer need them."
}

case $mode in
    install) install ;;
    rollback) rollback ;;
    status) status ;;
    uninstall) uninstall ;;
esac
