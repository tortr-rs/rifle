#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# builds rifle with clang and lld, then links every tool name to it in bin/. no GNU toolchain, no libc: c.h is the libc
set -e
cd "$(dirname "$0")"
CC=${CC:-cc}
[ "$1" = 32 ] && M32="-m32 -msse2"   # ./build.sh 32: one i386 binary, runs on 32 and 64-bit x86
$CC -std=gnu11 -O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-empty-body -Wno-deprecated-non-prototype -Wno-unused-parameter \
    $M32 -static -nostdlib -ffreestanding -fno-builtin -fno-stack-protector -fno-asynchronous-unwind-tables \
    -fno-pie -ffunction-sections -fdata-sections -fuse-ld=lld -Wl,--gc-sections -Wl,-s -Wl,-z,norelro \
    -o rifle rifle.c
rm -rf bin && mkdir bin
./rifle --install bin
ln -s "$PWD/rifle" bin/sh     # the shell and doas: not among the links --install makes
ln -s "$PWD/rifle" bin/doas   # (doas is installed as a setuid copy; this one is for doas -C in the tests)
