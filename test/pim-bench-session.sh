#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# test/pim-bench.sh's person: $1 the pim checkout, $2 how many events
set -eu
export XDG_RUNTIME_DIR=$(mktemp -d)
chmod 700 "$XDG_RUNTIME_DIR"
make -s out/bench_pim
exec dbus-run-session -- sh -euc '
	eval "$(printf test-login | gnome-keyring-daemon --unlock --components=secrets)"
	export GNOME_KEYRING_CONTROL
	H=$(mktemp -d)
	mkdir -p "$H/run" && chmod 700 "$H/run"
	env HOME="$H" XDG_DATA_HOME="$H/data" XDG_STATE_HOME="$H/state" XDG_CONFIG_HOME="$H/config" \
		XDG_CACHE_HOME="$H/cache" PYTHONPATH="$1/src" GLASSINE_PIM_STORE_IDLE=300 \
		python3 -m glassine_pim.daemon >"$H/daemon.log" 2>&1 &
	for i in $(seq 100); do
		dbus-send --session --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus \
			org.freedesktop.DBus.NameHasOwner string:org.glassine.Pim1 2>/dev/null | grep -q "boolean true" && break
		sleep 0.1
	done
	python3 test/pim_fill.py "$2"
	for run in 1 2 3; do
		rm -rf "$H/fresh"; mkdir "$H/fresh"
		printf "no cache:   "; ./out/bench_pim "$H/fresh" "$2"
	done
	for run in 1 2 3; do
		printf "next start: "; ./out/bench_pim "$H/fresh" "$2"
	done
' sh "$1" "$2"
