#!/bin/bash
# An example step script: records the designer adding two hosts and a cable,
# then saves a GIF. Start xvfb.sh and launch.sh first (docs/screenshots.md).
# Usage: OUT=/some/folder bash tools/screenshots/example.sh
set -eu
source "$(dirname "$0")/lib.sh"

# Default layout, 1280x800: tools in the toolbar at y=96.
Select="20 96"
Host="100 96"
Cable="243 96"

record 8 /tmp/example.mp4
p 1
c $Host;  p 0.35; c 250 300; p 0.35
c $Host;  p 0.35; c 650 300; p 0.35
c $Cable; p 0.35; c 250 300; p 0.35; c 650 300; p 0.35
c $Select; p 0.35
mv 600 700
p 1
shot example
wait "$REC"
to_gif /tmp/example.mp4 "$OUT/example.gif"
