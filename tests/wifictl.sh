#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# what wifictl must refuse: doas lets wheel run it as root without a password
cd "$(dirname "$0")/.."
bad=0
for a in "" "join" "join a b" "join 123456789012345678901234567890123" "scan em0" "scan wlan" "scan wlan0x" \
    "off ../x" "on wlan0/.." "run x" "save x" "known x"; do
	./bin/wifictl $a </dev/null >/dev/null 2>&1
	[ $? = 2 ] || { echo "FAIL: wifictl $a"; bad=1; }
done
[ $bad = 0 ] && echo ok
exit $bad
