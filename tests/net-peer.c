/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 The Chamesle Project */
/* net's handshake on a socket: frames in and out on fd 3, the keys it would put in on stdout. net-peer.py is the access point */
#include "../c.h"
#define main rifle_main
#include "../rifle.c"
#undef main
static int putkey(struct n_wpa *w, const unsigned char *k, int len, int ix, int group, const unsigned char *rsc)
{
    int i;
    (void)w; (void)rsc;
    printf("key %s %d ", group ? "group" : "pair", ix);
    for (i = 0; i < len; i++) printf("%02x", k[i]);
    putchar('\n'); fflush(stdout);
    return 0;
}
int main(int argc, char **argv)
{
    static struct n_wpa w;
    unsigned char f[2048], ie[] = { 48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 2, 0, 0 };
    int n;
    (void)argc;
    n_psk(argv[1], (const unsigned char *)argv[2], strlen(argv[2]), w.pmk);
    memcpy(w.mac, "\2\0\0\0\0\1", 6); memcpy(w.ap, "\2\0\0\0\0\2", 6);
    memcpy(w.rsn, ie, sizeof ie); w.rsnlen = sizeof ie;
    ie[7] = w.group = atoi(argv[3]);
    memcpy(w.aprsn, ie, sizeof ie); w.aprsnlen = sizeof ie;
    w.fd = 3; w.setkey = putkey;
    while ((n = read(3, f, sizeof f)) > 0) { printf("said %d\n", n_eapol(&w, f, n)); fflush(stdout); }
    return 0;
}
