// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – one HTTPS GET for the pool's statistics
 * (0.8.10, ADR-0037, interface in sh_tls.h). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Klient https pro statistiky poolu: libssl se načte až za běhu, certifikát se ověří proti
 *     kořenům ve firmwaru a jménu serveru.
 */
#include "sh_tls.h"
#include "sh_tls_roots.h"

#include <dlfcn.h>
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>

/* libssl, loaded once; libcrypto (BIO, PEM, X509) core_miner links already */
/* clang-format off */
#define SSLF(X) \
    X(OPENSSL_init_ssl) \
    X(TLS_client_method) \
    X(SSL_CTX_new) \
    X(SSL_CTX_free) \
    X(SSL_CTX_ctrl) \
    X(SSL_CTX_set_verify) \
    X(SSL_CTX_get_cert_store) \
    X(SSL_new) \
    X(SSL_free) \
    X(SSL_set_fd) \
    X(SSL_ctrl) \
    X(SSL_set1_host) \
    X(SSL_connect) \
    X(SSL_read) \
    X(SSL_write) \
    X(SSL_shutdown) \
    X(SSL_get_verify_result)
/* clang-format on */
#define SSLP(n) static __typeof__(n) *p_##n;
SSLF(SSLP)

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static int            g_ok;

static void load(void)
{
    static const char *const names[] = { "libssl.so.3", "libssl.so" };
    void                    *h       = NULL;
    for (size_t i = 0; !h && i < sizeof names / sizeof names[0]; i++)
        h = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
    if (!h)
        return;
#define SSLL(n) \
    if (!(*(void **)&p_##n = dlsym(h, #n))) \
        return;
    SSLF(SSLL)
    g_ok = p_OPENSSL_init_ssl(0, NULL) == 1;
}

/* the built-in roots and extra_pem into the context's store; the count added */
static int add_roots(SSL_CTX *ctx, const char *pem)
{
    X509_STORE *st = p_SSL_CTX_get_cert_store(ctx);
    BIO        *b  = pem ? BIO_new_mem_buf(pem, -1) : NULL;
    int         n  = 0;
    X509       *x;
    if (!st || !b) {
        BIO_free(b);
        return 0;
    }
    while ((x = PEM_read_bio_X509(b, NULL, NULL, NULL))) {
        n += X509_STORE_add_cert(st, x) == 1;
        X509_free(x);
    }
    ERR_clear_error(); /* the end of the text reads as "no start line" */
    BIO_free(b);
    return n;
}

__thread int sh_tls_wait_s;

static int dial(const char *host, int port, const char **err)
{
    struct addrinfo hints, *ai = NULL;
    char            ps[8];
    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(ps, sizeof ps, "%d", port);
    if (getaddrinfo(host, ps, &hints, &ai) != 0 || !ai) {
        *err = "dns";
        return -1;
    }
    int fd = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        freeaddrinfo(ai);
        *err = "connect";
        return -1;
    }
    struct timeval tv = { sh_tls_wait_s > 0 ? sh_tls_wait_s : 10, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    int c = connect(fd, ai->ai_addr, ai->ai_addrlen);
    freeaddrinfo(ai);
    if (c != 0) {
        close(fd);
        *err = "connect";
        return -1;
    }
    return fd;
}

int sh_tls_get(const char *host, int port, const char *path, const char *extra_pem, char *resp,
        size_t cap, size_t *len, const char **err)
{
    SSL_CTX *ctx = NULL;
    SSL     *ssl = NULL;
    int      fd = -1, rc = -1;
    size_t   n = 0;
    char     req[3072]; /* a message to Signal is in the path */
    *len = 0;
    if (!host || !path || !resp || cap < 2) {
        *err = "tls";
        return -1;
    }
    resp[0] = '\0';
    pthread_once(&g_once, load);
    if (!g_ok) {
        *err = "no tls";
        return -1;
    }
    int rn = snprintf(req, sizeof req,
            "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: SolarHash-Nano3S\r\n"
            "Accept: application/json\r\nConnection: close\r\n\r\n",
            path, host);
    if (rn <= 0 || (size_t)rn >= sizeof req) {
        *err = "send";
        return -1;
    }
    *err = "tls";
    if (!(ctx = p_SSL_CTX_new(p_TLS_client_method())))
        goto out;
    p_SSL_CTX_ctrl(ctx, SSL_CTRL_SET_MIN_PROTO_VERSION, TLS1_2_VERSION, NULL);
    p_SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    if (add_roots(ctx, sh_tls_roots_pem) <= 0)
        goto out;
    if (extra_pem)
        add_roots(ctx, extra_pem);
    if ((fd = dial(host, port, err)) < 0)
        goto out;
    *err = "tls";
    if (!(ssl = p_SSL_new(ctx)) || p_SSL_set_fd(ssl, fd) != 1 ||
            p_SSL_ctrl(ssl, SSL_CTRL_SET_TLSEXT_HOSTNAME, TLSEXT_NAMETYPE_host_name,
                    (void *)host) != 1 ||
            p_SSL_set1_host(ssl, host) != 1)
        goto out;
    if (p_SSL_connect(ssl) != 1) {
        if (p_SSL_get_verify_result(ssl) != X509_V_OK)
            *err = "tls verify";
        goto out;
    }
    if (p_SSL_get_verify_result(ssl) != X509_V_OK) {
        *err = "tls verify";
        goto out;
    }
    if (p_SSL_write(ssl, req, rn) != rn) {
        *err = "send";
        goto out;
    }
    for (;;) {
        int r = p_SSL_read(ssl, resp + n, (int)(cap - 1 - n));
        if (r <= 0)
            break;
        n += (size_t)r;
        if (n >= cap - 1)
            break; /* too long: the body check refuses it */
    }
    resp[n] = '\0';
    *len    = n;
    if (!n) {
        *err = "no answer";
        goto out;
    }
    *err = "";
    rc   = 0;
    p_SSL_shutdown(ssl);
out:
    ERR_clear_error();
    if (ssl)
        p_SSL_free(ssl);
    if (fd >= 0)
        close(fd);
    if (ctx)
        p_SSL_CTX_free(ctx);
    return rc;
}
