/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – one HTTPS GET for the pool's statistics
 * (0.8.10, ADR-0037). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Jeden požadavek přes https na web poolu, certifikát ověřený proti kořenům ve firmwaru.
 *
 * libssl is loaded at run time (dlopen): core_miner does not depend on it, so a firmware without
 * libssl still mines and only the statistics say "no tls". The server's certificate must chain
 * to a root in sh_tls_roots.h (plus extra_pem, for the tests) and name the host; TLS 1.2 or newer.
 */
#ifndef SH_TLS_H
#define SH_TLS_H

#include <stddef.h>

/* GET path from host:port over TLS, HTTP/1.0; the raw answer (headers and body) in resp, at most
 * cap - 1 bytes, NUL-terminated, *len its length. 0 ok; -1 with *err "dns", "connect", "no tls",
 * "tls", "tls verify", "send" or "no answer" */
int sh_tls_get(const char *host, int port, const char *path, const char *extra_pem, char *resp,
        size_t cap, size_t *len, const char **err);

/* how long this thread waits for an answer, s; 0 = 10 */
extern __thread int sh_tls_wait_s;

#endif /* SH_TLS_H */
