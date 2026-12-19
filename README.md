rifle
=====

Coreutils in one C file. No GNU in it, no libc under it: it's built on c.h, the one-file libc from
Chamesle Source (this copy has grown a bit, directories and users and the like).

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
timeout touch tr true truncate tsort tty uname unexpand uniq unlink wc whoami yes

Also: joey, the editor (^S save, ^X exit), and peek, the pager (j/k, space/b, g/G, / search, q), which takes out the colour codes and the overstrike git and man send it.

Not here yet: w (not coreutils anyway). ptx is a first version: one line at a time, not GNU's layout yet.
factor stops at 64 bits.

sh
--

rifle has a POSIX shell, `sh`. It is not one of the links `--install` makes, so it does not take over the
system's `/bin/sh` by itself: `./build.sh` links it as `bin/sh`, and anywhere else it is `rifle sh` or a link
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

attic/ has the first version, 29 tools in assembly.
