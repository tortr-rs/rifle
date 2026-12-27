#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# runs every case of tests/make-cases under GNU make and under rifle's make, compares stdout, stderr and the exit status.
# a case says $X make ...: under GNU that is GNU make from /usr/bin, here it is rifle's, from bin/
# usage: tests/make.sh [pattern]
cd "$(dirname "$0")/.."
export LC_ALL=C TZ=UTC
BIN=$PWD/bin
GNU=${GNU:-/usr/bin/make}
[ -x "$BIN/make" ] || { echo 'run ./build.sh first' >&2; exit 2; }
T=$(mktemp -d /var/tmp/make-test.XXXXXX)
mkdir "$T/gnu"; ln -s "$GNU" "$T/gnu/make"; ln -s "$GNU" "$T/gnu/gmake"
pass=0; fail=0
while IFS= read -r c; do
	case $c in ''|'#'*) continue;; esac
	[ -n "$1" ] && case $c in *"$1"*) ;; *) continue;; esac
	for w in g r; do
		rm -rf "$T/$w"; mkdir "$T/$w"
		if [ $w = g ]; then P=$T/gnu; else P=$BIN; fi
		(cd "$T/$w" && unset MAKEFLAGS MAKELEVEL; X="env PATH=$P:/usr/bin:/bin" PATH=$P:/usr/bin:/bin sh -c "$c" </dev/null >"$T/$w.out" 2>"$T/$w.err"; echo "exit $?" >>"$T/$w.out")
		sed -i "s|$T/$w|DIR|g" "$T/$w.out" "$T/$w.err"
	done
	if cmp -s "$T/g.out" "$T/r.out" && cmp -s "$T/g.err" "$T/r.err"; then
		pass=$((pass+1))
	else
		fail=$((fail+1))
		printf "FAIL: %s\n" "$c"
		diff "$T/g.out" "$T/r.out" | head -8 | sed 's/^/    out /'
		diff "$T/g.err" "$T/r.err" | head -6 | sed 's/^/    err /'
	fi
done < tests/make-cases
rm -rf "$T"
echo "$pass passed, $fail failed"
