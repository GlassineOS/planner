#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# The planner's client of the search service (src/askbus.c) against a stand-in for
# org.glassine.Search1 on a private session bus, in a clean Alpine container (what CI runs):
#   test/search.sh
# The stand-in is part of test/test_askbus.c (the interface is GlassineOS/search's
# org.glassine.Search1.xml); the bus is dbus-run-session's own, never the host's. Needs docker or podman.
set -eu
cd "$(dirname "$0")/.."
RUNTIME=${CONTAINER:-$(command -v docker || command -v podman)}
"$RUNTIME" run --rm -v "$PWD":/src:ro alpine:3.24 sh -euc '
	apk add -q build-base pkgconf glib-dev dbus tzdata >/dev/null
	adduser -D -u 1000 tester
	cp -r /src /work
	rm -rf /work/out
	chown -R tester /work
	mkdir -p /work/out/xdg/dbus-1/services
	chown -R tester /work
	# the bus watches this folder: the test puts a slow-starting service in it (the activation wait)
	exec su tester -c "cd /work && XDG_DATA_HOME=/work/out/xdg dbus-run-session -- make -s check-search"
'
