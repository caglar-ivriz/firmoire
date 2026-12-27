/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "common.h" /* mbedTLS internal; must come first: gives access to private fields */
#include <stdbool.h>
#include <string.h>
#include "firmoire_abi.h"
#include "mbedtls_module.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/gcm.h"
#include "mbedtls/pk.h"
#include "mbedtls/platform.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/sha256.h"
#include "mbedtls/ssl.h"
#include "mbedtls/threading.h"
#include "mbedtls/version.h"
#include "mbedtls/x509_crt.h"
#include "ssl_misc.h" /* mbedtls_ssl_flush_output */

_Static_assert(TLS_WANT_READ == MBEDTLS_ERR_SSL_WANT_READ, "");
_Static_assert(TLS_WANT_WRITE == MBEDTLS_ERR_SSL_WANT_WRITE, "");
_Static_assert(TLS_CLOSE_NOTIFY == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY, "");
_Static_assert(TLS_TRUNCATED == MBEDTLS_ERR_SSL_CONN_EOF, "");
_Static_assert(TLS_CERT_REJECTED == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED, "");
_Static_assert(TLS_BAD_INPUT == MBEDTLS_ERR_SSL_BAD_INPUT_DATA, "");
_Static_assert(TLS_NO_MEMORY == MBEDTLS_ERR_SSL_ALLOC_FAILED, "");
_Static_assert(TLS_CERT_EXPIRED == MBEDTLS_X509_BADCERT_EXPIRED, "");
_Static_assert(TLS_CERT_WRONG_HOST == MBEDTLS_X509_BADCERT_CN_MISMATCH, "");
_Static_assert(TLS_CERT_NOT_TRUSTED == MBEDTLS_X509_BADCERT_NOT_TRUSTED, "");
_Static_assert(TLS_CERT_MISSING == MBEDTLS_X509_BADCERT_MISSING, "");
_Static_assert(TLS_CERT_NOT_YET_VALID == MBEDTLS_X509_BADCERT_FUTURE, "");
_Static_assert(TLS_AUTH_FAILED == MBEDTLS_ERR_GCM_AUTH_FAILED, "");

struct tls_config {
    mbedtls_ssl_config ssl;
    mbedtls_x509_crt ca, cert;
    mbedtls_pk_context key;
};
struct tls_session {
    mbedtls_ssl_context ssl;
    const void *pending_buf; /* write to be repeated, if pending */
    size_t pending_len;
    bool pending, no_more_writes, close_queued;
};

#include "platform.h"

/* Log a constructor failure and hand its code to the caller. */
static void fail_with(int *error, const char *what, int err);

static void log_error(const char *what, int err) {
    char msg[64];
    size_t n = strlen(what);
    if (n > sizeof msg - 10) n = sizeof msg - 10;
    memcpy(msg, what, n);
    memcpy(msg + n, ": -0x", 5);
    n += 5;
    for (int shift = 12; shift >= 0; shift -= 4) msg[n++] = "0123456789abcdef"[(-err >> shift) & 15];
    msg[n] = 0;
    core->log(msg);
}
static void fail_with(int *error, const char *what, int err) {
    log_error(what, err);
    if (error) *error = err;
}

/* --- crypto --- */
static const char *version(void) { return MBEDTLS_VERSION_STRING_FULL; }
static int sha256(const void *in, size_t len, uint8_t out[32]) { return mbedtls_sha256(in, len, out, 0); }
static int random(void *out, size_t len) {
    for (unsigned char *p = out; len;) {
        size_t n = len < MBEDTLS_CTR_DRBG_MAX_REQUEST ? len : MBEDTLS_CTR_DRBG_MAX_REQUEST;
        int r = mbedtls_ctr_drbg_random(&drbg, p, n);
        if (r) return r;
        p += n;
        len -= n;
    }
    return 0;
}
static int gcm_encrypt(const uint8_t *key, unsigned bits, const uint8_t *iv, size_t iv_len,
                       const void *aad, size_t aad_len, const void *in, size_t len, void *out, uint8_t tag[16]) {
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    int r = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, bits);
    if (!r) r = mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, len, iv, iv_len, aad, aad_len, in, out, 16, tag);
    mbedtls_gcm_free(&g);
    return r;
}
static int gcm_decrypt(const uint8_t *key, unsigned bits, const uint8_t *iv, size_t iv_len,
                       const void *aad, size_t aad_len, const void *in, size_t len, void *out, const uint8_t tag[16]) {
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    int r = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, bits);
    if (!r) r = mbedtls_gcm_auth_decrypt(&g, len, iv, iv_len, aad, aad_len, tag, 16, in, out);
    mbedtls_gcm_free(&g);
    return r;
}

/* --- TLS --- */
static void config_free(tls_config_t *c) {
    if (!c) return;
    mbedtls_ssl_config_free(&c->ssl);
    mbedtls_x509_crt_free(&c->ca);
    mbedtls_x509_crt_free(&c->cert);
    mbedtls_pk_free(&c->key);
    core->free(c);
}

static tls_config_t *config_new(const tls_config_params_t *p, int *error) {
    if (error) *error = 0;
    const char *step = "config: bad parameters";
    int r = MBEDTLS_ERR_SSL_BAD_INPUT_DATA;
    if (!p || p->size < sizeof *p || (p->role != TLS_CLIENT && p->role != TLS_SERVER) ||
        (p->role == TLS_CLIENT && !p->ca) || (p->role == TLS_SERVER && !p->cert) || !p->cert != !p->key) {
        fail_with(error, step, r);
        return NULL;
    }
    tls_config_t *c = core->calloc(1, sizeof *c);
    if (!c) {
        fail_with(error, "config: alloc", MBEDTLS_ERR_SSL_ALLOC_FAILED);
        return NULL;
    }
    mbedtls_ssl_config_init(&c->ssl);
    mbedtls_x509_crt_init(&c->ca);
    mbedtls_x509_crt_init(&c->cert);
    mbedtls_pk_init(&c->key);

    step = "config: defaults";
    r = mbedtls_ssl_config_defaults(&c->ssl, p->role == TLS_SERVER ? MBEDTLS_SSL_IS_SERVER : MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (r) goto fail;
    mbedtls_ssl_conf_rng(&c->ssl, mbedtls_ctr_drbg_random, &drbg);
    mbedtls_ssl_conf_authmode(&c->ssl, p->ca ? MBEDTLS_SSL_VERIFY_REQUIRED : MBEDTLS_SSL_VERIFY_NONE);
    if (p->ca) {
        step = "config: parse ca"; /* > 0: some certificates of a bundle were bad */
        if ((r = mbedtls_x509_crt_parse(&c->ca, p->ca, p->ca_len)) != 0) goto fail;
        mbedtls_ssl_conf_ca_chain(&c->ssl, &c->ca, NULL);
    }
    if (p->cert) {
        step = "config: parse cert";
        if ((r = mbedtls_x509_crt_parse(&c->cert, p->cert, p->cert_len)) != 0) goto fail;
        step = "config: parse key";
        if ((r = mbedtls_pk_parse_key(&c->key, p->key, p->key_len, NULL, 0, mbedtls_ctr_drbg_random, &drbg)) != 0) goto fail;
        step = "config: check key against cert";
        if ((r = mbedtls_pk_check_pair(&c->cert.pk, &c->key, mbedtls_ctr_drbg_random, &drbg)) != 0) goto fail;
        step = "config: own cert";
        if ((r = mbedtls_ssl_conf_own_cert(&c->ssl, &c->cert, &c->key)) != 0) goto fail;
    }
    return c;
fail:
    fail_with(error, step, r);
    config_free(c);
    return NULL;
}

static void session_free(tls_session_t *s) {
    if (!s) return;
    mbedtls_ssl_free(&s->ssl);
    core->free(s);
}
static tls_session_t *session_new(const tls_config_t *c, const char *hostname,
                                  tls_send_fn send, tls_recv_fn recv, void *ctx, int *error) {
    if (error) *error = 0;
    /* A client without a hostname would accept any certificate of the CA. */
    if (!c || !send || !recv ||
        (mbedtls_ssl_conf_get_endpoint(&c->ssl) == MBEDTLS_SSL_IS_CLIENT && !hostname)) {
        fail_with(error, "session: bad parameters", MBEDTLS_ERR_SSL_BAD_INPUT_DATA);
        return NULL;
    }
    tls_session_t *s = core->calloc(1, sizeof *s);
    if (!s) {
        fail_with(error, "session: alloc", MBEDTLS_ERR_SSL_ALLOC_FAILED);
        return NULL;
    }
    mbedtls_ssl_init(&s->ssl);
    int r = mbedtls_ssl_setup(&s->ssl, &c->ssl);
    if (!r && hostname) r = mbedtls_ssl_set_hostname(&s->ssl, hostname);
    if (r) {
        fail_with(error, "session: setup", r);
        session_free(s);
        return NULL;
    }
    mbedtls_ssl_set_bio(&s->ssl, ctx, send, recv, NULL);
    return s;
}
static int handshake(tls_session_t *s) { return mbedtls_ssl_handshake(&s->ssl); }
static int tls_read(tls_session_t *s, void *buf, size_t len) {
    int r = mbedtls_ssl_read(&s->ssl, buf, len);
    return r == 0 && len ? TLS_TRUNCATED : r;
}
/* mbedTLS writes and closes start by sending whatever is still queued, and then
 * report success for the new data without having taken it. So send leftovers
 * (an alert, for example) separately first. */
static int flush(tls_session_t *s) {
    return s->ssl.out_left ? mbedtls_ssl_flush_output(&s->ssl) : 0;
}
static int tls_write(tls_session_t *s, const void *buf, size_t len) {
    if (s->no_more_writes) return TLS_BAD_INPUT;
    int r = 0;
    if (s->pending) {
        if (buf != s->pending_buf || len != s->pending_len) return TLS_BAD_INPUT;
    } else {
        if (len == 0) return 0;
        r = flush(s);
    }
    if (r == 0) {
        r = mbedtls_ssl_write(&s->ssl, buf, len);
        s->pending = r == TLS_WANT_READ || r == TLS_WANT_WRITE;
        s->pending_buf = buf;
        s->pending_len = len;
    }
    /* After a hard error it is unknown what the peer received. */
    if (r < 0 && r != TLS_WANT_READ && r != TLS_WANT_WRITE) s->no_more_writes = true;
    return r;
}
static int close_notify(tls_session_t *s) {
    s->no_more_writes = true;
    if (!s->close_queued) {
        int r = flush(s);
        if (r) return r;
        s->close_queued = true;
    }
    return mbedtls_ssl_close_notify(&s->ssl);
}
static uint32_t verify_flags(const tls_session_t *s) {
    uint32_t flags = mbedtls_ssl_get_verify_result(&s->ssl);
    /* All ones: no result yet. SKIP_VERIFY: no client certificate was wanted. */
    return flags == UINT32_MAX ? 0 : flags & ~(uint32_t)MBEDTLS_X509_BADCERT_SKIP_VERIFY;
}

/* --- entry --- */
static int init(const core_api_t *api) {
    if (api->size < offsetof(core_api_t, find_module)) return -1; /* ABI 1.0 is enough */
    core = api;
    mbedtls_platform_set_calloc_free(core->calloc, core->free);
    mbedtls_platform_set_time(get_time);
    mbedtls_threading_set_alt(mutex_init, mutex_free, mutex_lock, mutex_unlock);
    (void)mbedtls_ssl_list_ciphersuites(); /* fills a global table on first use, unlocked */
    mbedtls_ctr_drbg_init(&drbg);
    int r = mbedtls_ctr_drbg_seed(&drbg, entropy, NULL, NULL, 0);
    if (r) log_error("mbedtls: seeding failed", r);
    unsigned char probe; /* also fails if the core could not create the mutex */
    if (!r && (r = random(&probe, 1)) != 0) log_error("mbedtls: random generator unusable", r);
    return r;
}
static void deinit(void) {
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_threading_free_alt();
}

static const mbedtls_api_t exports = {
    sizeof exports, version, random, sha256, gcm_encrypt, gcm_decrypt,
    config_new, config_free, session_new, session_free,
    handshake, tls_read, tls_write, close_notify, verify_flags,
};
MODULE_CONTAINS(MBEDTLS_VERSION_STRING_FULL)
const module_entry_t module_entry = { init, deinit, &exports };
