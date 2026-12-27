rifle
=====

The system utils of [Chamesle GNU/Noel](https://chamesle.org) in one C file: net, the network; wifictl, Wi-Fi for a desktop; doas;
faraday, which cuts every connection at once; joey, the editor, and peek, the pager; and free, killall, pgrep, watch, tree, hexdump
and more. They stand beside GNU's commands and Bash, which a Chamesle system has under their own names.

rifle also has a shell, make and the everyday commands of its own, for where one small static program has to do: a rescue
stick, an initramfs, a container. It is built on c.h, the one-file libc of Chamesle, with nothing under it.

cat, ls, cp and the rest are links to the one program, and it runs whichever name it was called by.
You type `cat`, not `rifle cat`.

    ./build.sh               builds rifle with clang and lld, makes the links in bin/
    rifle --install /bin     links in /bin (or anywhere)
    rifle --list             what's in here
    tests/run.sh             runs every case in tests/cases under GNU coreutils and under rifle, and compares
                             what they print and how they exit

It sorts and compares by bytes, always. No locales.

grep has its own regex matcher (BRE and ERE, backtracking, longest match from the leftmost start). The grep, sed, find
and xargs cases are compared against GNU grep 3.12, sed 4.10 and findutils 4.11, the rest against GNU coreutils.

What's in so far
----------------

[ arch base32 base64 basename cat chgrp chmod chown chroot cksum comm cp cut date dd df dirname du echo egrep env
expand expr factor false fgrep find fold grep groups head hostid hostname id install join link ln logname ls md5sum mkdir
mkfifo mknod mktemp mv nice nl nohup nproc od paste printenv printf pwd readlink realpath rm rmdir sed seq
sha1sum sha224sum sha256sum sha384sum sha512sum shuf sleep sort split stat sum sync tac tail tee test
timeout touch tr true truncate tsort tty uname unexpand uniq unlink wc whoami yes, and sh, make, doas and net below;
`rifle --list` says all of them

Also: joey, the editor (^S save, ^X exit), and peek, the pager (j/k, space/b, g/G, / search, q), which takes out the colour codes and the overstrike git and man send it.

sh
--

rifle has a POSIX shell, `sh`. It is not one of the links `--install` makes, so the system's `/bin/sh`
stays what it is, Bash on Chamesle: `./build.sh` links it as `bin/sh`, and anywhere else it is `rifle sh` or a link
made by hand (`ln -s rifle sh`, or `-sh` for a login shell).

    sh -c 'command'          sh script [arg]...          sh -s < script          sh -n script (syntax only)
    sh -i                    interactive: line editing, history (HISTFILE), Tab completion, jobs, fg, bg, Ctrl-Z

It has the POSIX grammar (pipelines, && ||, subshells, { }, if, for, while, until, case with ;; and ;&,
functions with local), all the expansions (${x:-y} ${x:=y} ${x:+y} ${x:?y} ${#x} ${x#p} ${x##p} ${x%p}
${x%%p}, $(...), `...`, $((...)) with the C operators), field splitting by IFS, pathnames, here-documents
and every redirection. The builtins: . : [ alias bg break cd command continue echo eval exec exit export false
fg getopts hash jobs kill local printf pwd read readonly return set shift test times trap true type ulimit umask
unalias unset wait, and set -e -u -x -f -C -a -n -v and -o pipefail.

echo, printf, test and [ are rifle's own, run in the shell's process. A command that PATH finds to be rifle
itself (ls, cat, sort...) runs in the forked child without an exec. The tests compare it against bash as sh;
it passes OpenRC's own scripts (gendepends.sh gives the same output as under bash) and Chamesle's tools.

make
----

`make` and `gmake` are GNU make's language: explicit, pattern, static pattern and suffix rules and the built-in
ones, every assignment (= := ::= ?= += != define), target-specific variables, the functions, conditionals, include
(and remaking a missing include), .POSIX, -j and the usual options, with GNU's messages word for word.
tests/make.sh runs tests/make-cases under GNU make and under rifle's, comparing stdout, stderr and the exit status.
dwm and st build the same as with GNU make at every step.

doas
----

OpenBSD's doas: doas.conf(5) rules from /etc/doas.conf and /etc/doas.d/*.conf, refused unless root:root, mode
0600 or 0640, no links. Passwords from /etc/shadow, checked here: yescrypt, SHA-512 and SHA-256 crypt, bcrypt.
persist per terminal session in /run/doas, -u -s -n -L -C, syslog. It is not one of the links: it is a copy of
rifle, setuid, named doas:

    install -o root -g root -m 4755 rifle /usr/bin/doas

Run setuid under any other name (a link to that copy called cat, or "rifle sh"), rifle drops back to the user
before it does anything else, so only doas ever runs as root. A rule with cmd gets a fixed safe PATH; the others
keep yours. tests/cases checks doas -C against OpenBSD's doas (opendoas).

net
---

`net` is the network on Noel, with nothing else under it: the kernel's own ioctls, the routing socket and bpf.

    net run                  look after every interface: this is what the net service runs
    net status [IF]          what it is doing
    net                      the interfaces, their addresses and state

`net run` makes a wlan on every card, joins the strongest network it knows, asks for an address wherever there is a link,
renews it, writes /etc/resolv.conf, and moves the default route to a cable when there is one and back when it goes.

    net scan wlan0           the networks in reach, strongest first
    net save SSID            know a network, the passphrase from standard input, empty for an open one
    net forget SSID          net known lists them; each is a file in /etc/net/wifi, root's own

    wifictl scan|on|off wlan0   what a desktop may run as root, and no more: a scan as a list, on and off
    wifictl join|use|forget SSID  join takes the passphrase from standard input

In doas.conf: `permit nopass :wheel as root cmd wifictl`.

WPA2 with CCMP, hidden and open networks. A key that is in is never put in again (KRACK).

/etc/net/IF is for one interface what is wanted in place of DHCP, a line each: `address 10.0.0.2/24`, `route 10.0.0.1`,
`dns 9.9.9.9`, or `off`. /etc/net/resolv.conf is used as it is, whatever the router says. `net reload` reads it all again.

    net em0 up | down        by hand: net em0 10.0.0.2/24 | del 10.0.0.2
    net route 10.0.0.1       the default route; net route - only deletes it
    net dhcp em0             once; net dhcp dry em0 only asks
    net wlan iwm0            a wlan on a card
    net test                 the crypto against its published vectors; tests/net-peer.py is a hostile access point

Noel
----

On Noel (and FreeBSD) `./build.sh` builds rifle the same way, on c.h's FreeBSD system calls, with clang and lld:
no libc there either. rifle finds itself by kern.proc.pathname there, as it does by /proc/self/exe on Linux.

Licence
-------

GPL 3 or later, in [LICENSE](LICENSE). c.h, the C library it is built on, is LGPL 3 or later, in [COPYING.LESSER](COPYING.LESSER).
Copyright (c) 2026 The Chamesle Project.

Name and logo
-------------

The code is free to use, change and share under its licence. The Chamesle name, the layered C logo and Taupi
stand for the Chamesle Project: please give your own version its own name and logo.
