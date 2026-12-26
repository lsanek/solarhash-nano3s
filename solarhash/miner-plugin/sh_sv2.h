/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – Stratum V2 pools (0.10.0, ADR-0072).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Pool Stratum V2: adresa stratum2+tcp://pool:port/klíč, nastavení programu sh-sv2, který
 *     mluví s poolem šifrovaně, a čtení toho, co program hlásí.
 *
 * core_miner speaks Stratum V1 only. For a V2 pool it runs sh-sv2 (translator_sv2 of SRI, see
 * solarhash/sv2) for the time of the session and connects to it at 127.0.0.1. The pure logic is
 * in sh_sv2.c, the program and its watch in sh_sv2_core.c.
 *   ascset 0,sh-sv2   read: SV2[<id> <state> <why> <accepted> <refused> <port> <code> <ms>,..]
 * id is sh_split_id() of the address and the worker, code the last refusal in the pool's words,
 * ms the time to open a connection to the pool (0 = not known).
 */
#ifndef SH_SV2_H
#define SH_SV2_H

#include <stddef.h>
#include <stdint.h>

#define SH_SV2_SCHEME "stratum2+tcp://"
#define SH_SV2_PORT   3336 /* when the address has none */
/* 127.0.0.1, one more for each session at a time; under 32768, from where Linux takes the ports of
 * outgoing connections */
#define SH_SV2_LPORT    23336
#define SH_SV2_SLOTS    4
#define SH_SV2_HOST_MAX 253
#define SH_SV2_KEY_MAX  64
#define SH_SV2_CONF_CAP 1100
#define SH_SV2_CODE_CAP 32

#ifndef SH_SV2_RATE
#define SH_SV2_RATE "6000000000000.0" /* H/s told to the pool, it sets the difficulty by it */
#endif

typedef struct sh_sv2_addr {
    char host[SH_SV2_HOST_MAX + 1];
    int  port;
    char key[SH_SV2_KEY_MAX + 1]; /* public key of the pool, base58 with a checksum */
} sh_sv2_addr;

/* why it does not run; the page has a text for each */
enum {
    SH_SV2_OK = 0,
    SH_SV2_NO_PROGRAM, /* 1 sh-sv2 is missing or does not start */
    SH_SV2_BAD_ADDR,   /* 2 address or key not valid */
    SH_SV2_NO_NAME,    /* 3 the name is not known */
    SH_SV2_NO_CONN,    /* 4 the pool does not answer */
    SH_SV2_NOT_V2,     /* 5 it answers, but not Stratum V2 */
    SH_SV2_BAD_KEY,    /* 6 another key, or the Nano has a wrong time */
    SH_SV2_REFUSED,    /* 7 the pool refused the worker */
    SH_SV2_ENDED,      /* 8 the connection ended */
    SH_SV2_SILENT,     /* 9 the pool stopped answering */
};
/* state of a pool */
enum { SH_SV2_OFF = 0, SH_SV2_CONNECTING = 1, SH_SV2_RUNS = 2 };

/* 1 a V2 address (*a filled), 0 another scheme, -1 V2 but not valid */
int sh_sv2_url(const char *url, sh_sv2_addr *a);
/* the settings of sh-sv2 (TOML); 0 ok, -1 a worker that cannot be written there or no room */
int sh_sv2_conf(const sh_sv2_addr *a, const char *user, int lport, char *buf, size_t cap);

/* a line of sh-sv2 */
enum {
    SH_SV2_L_NONE = 0,
    SH_SV2_L_READY,  /* V1 side is open: the pool is connected and its key fits */
    SH_SV2_L_HEARD,  /* any message of the pool */
    SH_SV2_L_SENT,   /* a share went to the pool */
    SH_SV2_L_ACCEPT, /* n shares accepted by the pool */
    SH_SV2_L_REFUSE, /* a share refused, code */
    SH_SV2_L_FAIL,   /* why, code */
};
typedef struct sh_sv2_line {
    int      why;
    unsigned n;
    char     code[SH_SV2_CODE_CAP];
} sh_sv2_line;
int sh_sv2_read(const char *text, sh_sv2_line *l);

/* sh_sv2_core.c: ms to open a TCP connection to the pool, 0 when it cannot be opened */
unsigned sh_sv2_tcp_ms(const char *host, int port);
extern unsigned sh_sv2_ping_every; /* ms between two measurements, 0 = none */

/* sh_sv2_core.c, for core_stratum.c and core_pool_cmds.c. url with "#.." at the end is fine.
 * open: 0 not a V2 pool (host, port untouched), > 0 a handle: connect to *host:*port and close it
 * after the session, -1 the pool cannot be used now */
int  sh_sv2_open(const char *url, const char *user, char *host, size_t cap, int *port);
void sh_sv2_close(int handle);

#endif /* SH_SV2_H */
