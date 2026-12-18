#!/bin/bash
# Starts a virtual X server on display :7 (1280x800), for recording the
# designer. Keep it running in the background. See docs/screenshots.md.
#
# XVFB_ROOT is a folder with the xvfb, libxfont2, x11-xkb-utils and xkb-data
# packages unpacked by `dpkg-deb -x` (no sudo needed). Leave it empty to use
# an Xvfb installed with apt.
set -eu
XVFB_ROOT=${XVFB_ROOT:-$HOME/xvfb-local/root}

if [ -x "$XVFB_ROOT/usr/bin/Xvfb" ]; then
    # Xvfb runs xkbcomp from a fixed /usr/bin path. The unpacked copy has that
    # path patched to /tmp/xbn (same length), which a WSL restart empties.
    mkdir -p /tmp/xbn
    cp "$XVFB_ROOT/usr/bin/xkbcomp" /tmp/xbn/
    export LD_LIBRARY_PATH="$XVFB_ROOT/usr/lib/x86_64-linux-gnu"
    cd "$(dirname "$XVFB_ROOT")"
    exec ./Xvfb2 :7 -screen 0 1280x800x24
fi
exec Xvfb :7 -screen 0 1280x800x24
