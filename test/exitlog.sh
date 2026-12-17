#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# A planner that ends says why on stderr: the session's pkill (SIGTERM) used to end it with nothing in any log.
# Driven by "glassine-planner --resubmit" (no window, no compositor needed): it is stopped by SIGTERM.
#   test/exitlog.sh [glassine-planner]
set -eu
cd "$(dirname "$0")/.."
BIN=${1:-out/glassine-planner}
D=out/exitlog.d
mkdir -p "$D"
err=$(
	GLASSINE_PLANNER_DATA=$D GLASSINE_PLANNER_PIM=off GLASSINE_PLANNER_SEARCH=off DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/bus \
		GLASSINE_PLANNER_SERVE_FIRST_MS=60000 "$BIN" --resubmit 2>&1 >/dev/null &
	pid=$!
	sleep 1
	kill -TERM $pid
	wait $pid || true
)
case $err in
*"glassine-planner: ended by signal 15"*) echo "exitlog    1 checks, 0 failed" ;;
*)
	echo "exitlog: FAILED: a planner stopped by SIGTERM said nothing; its stderr: [$err]" >&2
	exit 1
	;;
esac
