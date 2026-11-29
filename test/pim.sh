#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# The planner against a real glassine-pim, in a clean Alpine container (what CI runs):
#   test/pim.sh
# GLASSINE_PIM: a GlassineOS/pim checkout (else its main branch is cloned, for this run). Needs
# docker or podman. As pim's own tests do (its test/container.sh): its packages, a person, a
# private session bus with an unlocked secret storage, its account service started from the
# checkout; then the planner without it on the bus (its own file) and with it (make check-pim).
set -eu
cd "$(dirname "$0")/.."
RUNTIME=${CONTAINER:-$(command -v docker || command -v podman)}
PIM=${GLASSINE_PIM:-}
if [ -z "$PIM" ]; then
	# a directory of its own: out/ may be another container's (root's) after make check
	PIM=$(mktemp -d)/pim
	trap 'rm -rf "$(dirname "$PIM")"' EXIT
	git clone -q --depth 1 https://github.com/GlassineOS/pim "$PIM"
fi
PIM=$(cd "$PIM" && pwd)
"$RUNTIME" run --rm -v "$PWD":/src:ro -v "$PIM":/pim:ro alpine:3.24 sh -euc '
	apk add -q build-base pkgconf glib-dev tzdata $(cat /pim/test/apk-deps) >/dev/null
	adduser -D -u 1000 tester
	cp -r /src /work
	rm -rf /work/out
	cp -r /pim /work-pim
	chown -R tester /work /work-pim
	exec su tester -c "cd /work && sh test/pim-session.sh /work-pim"
'
