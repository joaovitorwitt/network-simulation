#!/bin/bash
# Runs the designer on the virtual display :7 started by xvfb.sh.
# Usage: launch.sh [path to netsim-designer]
#
# ZENITY_ROOT is a folder with zenity 4 and its GTK 4 libraries unpacked by
# `dpkg-deb -x`, for the Open/Save dialogs; leave it unset to use the
# system's zenity. See docs/screenshots.md.
set -eu
DESIGNER=${1:-$HOME/build-netsim/ci/bin/netsim-designer}
cd /tmp

# Without this, GTK opens the file dialogs on the Windows desktop through
# WSLg instead of on :7.
unset WAYLAND_DISPLAY
export GDK_BACKEND=x11 GSK_RENDERER=cairo GTK_A11Y=none
if [ -n "${ZENITY_ROOT:-}" ]; then
    export PATH="$ZENITY_ROOT/usr/bin:$PATH"
    export LD_LIBRARY_PATH="$ZENITY_ROOT/usr/lib/x86_64-linux-gnu"
    export GSETTINGS_SCHEMA_DIR="$ZENITY_ROOT/usr/share/glib-2.0/schemas"
    export XDG_DATA_DIRS="$ZENITY_ROOT/usr/share:/usr/share"
fi

# Software OpenGL (llvmpipe): Xvfb has no GPU.
export DISPLAY=:7 LIBGL_ALWAYS_SOFTWARE=1 SDL_VIDEO_DRIVER=x11
exec "$DESIGNER" > /tmp/designer.log 2>&1
