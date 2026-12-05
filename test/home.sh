#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Prints the path of the directory that holds glassine-home/module.h (Home's module interface, packaged as
# glassine-home-dev), as test/ui.sh does for GlassineOS/ui:
#   $GLASSINE_HOME_INC if set, else the installed one, else the include folder of a sibling Home checkout,
#   else a clone of GlassineOS/home at $GLASSINE_HOME_REF (default: main) in out/home-src.
set -eu
R=$(cd "$(dirname "$0")/.." && pwd)
SIB=$R/../home # the sibling checkout
if [ -n "${GLASSINE_HOME_INC:-}" ]; then
    [ -f "$GLASSINE_HOME_INC/glassine-home/module.h" ] || { echo "GLASSINE_HOME_INC=$GLASSINE_HOME_INC: no glassine-home/module.h" >&2; exit 1; }
    echo "$GLASSINE_HOME_INC"
elif [ -f /usr/include/glassine-home/module.h ]; then
    echo /usr/include
elif [ -f "$SIB/include/glassine-home/module.h" ]; then
    cd "$SIB/include" && pwd
else
    C=$R/out/home-src
    if [ ! -d "$C/.git" ]; then
        mkdir -p "$R/out"
        git clone -q https://github.com/GlassineOS/home "$C" >&2
    fi
    ref=${GLASSINE_HOME_REF:-main}
    git -C "$C" fetch -q --tags origin >&2
    git -C "$C" checkout -q --detach "origin/$ref" 2>/dev/null || git -C "$C" checkout -q --detach "$ref" >&2
    echo "$C/include"
fi
