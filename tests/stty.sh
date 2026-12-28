#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# rifle's stty on a terminal, against the one that is there: ./stty.sh [RIFLE]
[ -t 0 ] || exec script -q /dev/null sh "$0" "$@" </dev/null
r=$(readlink -f "${1:-$(dirname "$0")/../rifle}") d=$(mktemp -d) n=0; trap 'rm -r $d' EXIT
ln -s $r $d/stty; s=$d/stty; o=/bin/stty
ok() { if [ "$2" = "$3" ]; then echo "ok	$1"; else echo "NOT	$1: '$2' is not '$3'"; n=1; fi; }
$s rows 33 cols 101; ok "rows and cols" "$($s size)" "33 101"; ok "size as the other says" "$($s size)" "$($o size)"
has() { $o -a | tr -d ';' | tr ' \t' '\n\n' | grep -qxF -e "$1" && echo yes; }
for m in echo icanon isig iexten icrnl ixon ixany opost onlcr tostop echoe echoctl noflsh parenb cstopb; do
	$s -$m; ok "-$m" "$(has -$m)" yes; ok "-$m, read" "$($s -a | tr ' ' '\n' | grep -xF -e -$m)" -$m
	$s $m; ok "$m" "$(has $m)" yes; ok "$m, read" "$($s -a | tr ' ' '\n' | grep -xF -e $m)" $m
done
$s intr ^X; ok "intr ^X" "$($o -a | grep -o 'intr = ^X')" "intr = ^X"; $s intr ^C
$s sane; was=$($s -g); $s raw -echo; ok "raw" "$(has -icanon)" yes; $s "$was"; ok "back with -g" "$($s -g)" "$was"; ok "back, as the other says" "$(has icanon)$(has echo)" yesyes
$s 9600; ok "speed" "$($o speed)" 9600
exit $n
