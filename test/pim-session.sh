#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# test/pim.sh's person: test_pim without the account service on the bus, then with it
# (started from the pim checkout $1, its data in a home of its own).
set -eu
PIM=$1
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-$(mktemp -d)}
chmod 700 "$XDG_RUNTIME_DIR"
make -s out/test_pim
exec dbus-run-session -- sh -euc '
	eval "$(printf test-login | gnome-keyring-daemon --unlock --components=secrets)"
	export GNOME_KEYRING_CONTROL
	./out/test_pim none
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
	ok=0
	make -s check-pim || ok=$?
	[ "$ok" = 0 ] || { echo "--- the account service said:"; tail -n 40 "$H/daemon.log"; }
	exit "$ok"
' sh "$PIM"
