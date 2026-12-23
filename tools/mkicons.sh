#!/bin/sh
# The system's icons: assets/icons/src/NAME.svg drawn into assets/icons/NAME.png, 256 px. Run it
# after changing one (it needs rsvg-convert, from librsvg); the PNGs are what the build uses.
set -eu
cd "$(dirname "$0")/../assets/icons"
for f in src/*.svg; do n=$(basename "$f" .svg); rsvg-convert -w 256 "$f" -o "$n.png"; done
