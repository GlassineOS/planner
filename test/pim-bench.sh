#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# How long the planner's start takes with EVENTS (1500) synthetic events in a real glassine-pim,
# in a container as test/pim.sh (host numbers):
#   [GLASSINE_PIM=checkout] [EVENTS=1500] test/pim-bench.sh
set -eu
cd "$(dirname "$0")/.."
RUNTIME=${CONTAINER:-$(command -v docker || command -v podman)}
PIM=$(cd "${GLASSINE_PIM:?a GlassineOS/pim checkout}" && pwd)
"$RUNTIME" run --rm -e EVENTS="${EVENTS:-1500}" -v "$PWD":/src:ro -v "$PIM":/pim:ro alpine:3.24 sh -euc '
	apk add -q build-base pkgconf glib-dev tzdata $(cat /pim/test/apk-deps) >/dev/null
	adduser -D -u 1000 tester
	cp -r /src /work && rm -rf /work/out && cp -r /pim /work-pim
	chown -R tester /work /work-pim
	exec su tester -c "cd /work && sh test/pim-bench-session.sh /work-pim $EVENTS"
'
