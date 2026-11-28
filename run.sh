#!/bin/sh
# Run the id Software GPL Quake (macOS SDL2 port) against the data in this directory.
# Extra args are passed through, e.g.:  ./run.sh -width 800 -height 600 -fullscreen
#                                       ./run.sh -game hipnotic   (if you copy a mission pack here)
cd "$(dirname "$0")" || exit 1
exec ./Quake/WinQuake/build-macos/quake -basedir . "$@"
