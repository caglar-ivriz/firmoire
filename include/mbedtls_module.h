/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* API of the mbedTLS module. Firmware needs no mbedTLS headers: no mbedTLS
 * type, whose layout depends on the build configuration, crosses this line.
 *
 * Functions return 0 or a positive count on success and a negative mbedTLS
 * error code on failure. Constructors return NULL on failure, log the reason and
 * store the code in *error (which may be NULL).
 *
 * Before using the table, check that size >= sizeof(mbedtls_api_t): an older
 * module has fewer functions. After the entry's deinit(), which is optional and
 * needs all sessions and configs freed first, do not call the module again.
 *
 * Heap, in requested bytes: about 22 KB per session (mostly the 16 KB receive
 * buffer), 2 KB per config, plus a few KB during a handshake. Stack: see GUIDE.md.
 * Mutexes: one permanent, plus one during each server handshake.
 *
 * Threads: any function may be called from several tasks at once, but one
 * tls_session_t must only be used by one task at a time. A tls_config_t may be
 * shared by sessions in different tasks. */
#ifndef MBEDTLS_MODULE_H
#define MBEDTLS_MODULE_H
#include <stddef.h>
#include <stdint.h>

#define MODULE_ID_MBEDTLS 2u

#define TLS_WANT_READ    (-0x6900) /* call again when input is available */
#define TLS_WANT_WRITE   (-0x6880) /* call again when output is possible */
#define TLS_CLOSE_NOTIFY (-0x7880) /* peer closed the connection cleanly */
#define TLS_AUTH_FAILED  (-0x0012) /* gcm_decrypt: wrong tag */
#define TLS_TRUNCATED    (-0x7280) /* transport ended without a close: data may be missing */
#define TLS_CERT_REJECTED (-0x2700) /* handshake: see verify_flags */
#define TLS_BAD_INPUT    (-0x7100)
#define TLS_NO_MEMORY    (-0x7F00)

/* verify_flags bits */
#define TLS_CERT_EXPIRED       0x0001u
#define TLS_CERT_WRONG_HOST    0x0004u
#define TLS_CERT_NOT_TRUSTED   0x0008u
#define TLS_CERT_MISSING       0x0040u
#define TLS_CERT_NOT_YET_VALID 0x0200u /* also when unix_time() returns 0 */

typedef struct tls_config tls_config_t;
typedef struct tls_session tls_session_t;

typedef enum { TLS_CLIENT = 0, TLS_SERVER = 1 } tls_role_t;

/* Certificates and keys: DER, or PEM with the terminating NUL counted in the
 * length. They are copied, except that nothing is kept for NULL fields. */
typedef struct {
    uint32_t size;               /* sizeof(tls_config_params_t) */
    tls_role_t role;
    const void *ca;   size_t ca_len;   /* client: required. server: set it to
                                          require client certificates */
    const void *cert; size_t cert_len; /* server: required */
    const void *key;  size_t key_len;  /* server: required */
} tls_config_params_t;

/* Transport callbacks: return bytes moved, TLS_WANT_READ / TLS_WANT_WRITE if
 * none can be moved now, or another negative value on error. recv returns 0 at
 * end of stream. */
typedef int (*tls_send_fn)(void *ctx, const unsigned char *buf, size_t len);
typedef int (*tls_recv_fn)(void *ctx, unsigned char *buf, size_t len);

typedef struct {
    uint32_t size;
    const char *(*version)(void);
    int (*random)(void *out, size_t len);
    int (*sha256)(const void *in, size_t len, uint8_t out[32]);
    /* AES-GCM, 16-byte tag. key_bits: 128, 192 or 256. in == out is allowed. */
    int (*gcm_encrypt)(const uint8_t *key, unsigned key_bits, const uint8_t *iv, size_t iv_len,
                       const void *aad, size_t aad_len, const void *in, size_t len,
                       void *out, uint8_t tag[16]);
    int (*gcm_decrypt)(const uint8_t *key, unsigned key_bits, const uint8_t *iv, size_t iv_len,
                       const void *aad, size_t aad_len, const void *in, size_t len,
                       void *out, const uint8_t tag[16]);

    /* TLS 1.2, ECDHE-ECDSA on P-256 with AES-GCM. */
    tls_config_t *(*config_new)(const tls_config_params_t *params, int *error);
    void (*config_free)(tls_config_t *config);  /* after all its sessions */
    /* hostname: client only and required there; checked against the certificate. */
    tls_session_t *(*session_new)(const tls_config_t *config, const char *hostname,
                                  tls_send_fn send, tls_recv_fn recv, void *ctx, int *error);
    void (*session_free)(tls_session_t *s);
    int (*handshake)(tls_session_t *s);         /* repeat while TLS_WANT_* */
    /* Never 0 for len > 0: end of data is TLS_CLOSE_NOTIFY or TLS_TRUNCATED. */
    int (*read)(tls_session_t *s, void *buf, size_t len);
    /* May write less than len. After TLS_WANT_*, the data is already encrypted
     * and queued: repeat the call with the same buf and len until it succeeds.
     * Different arguments are refused with TLS_BAD_INPUT, and so is every write
     * after close_notify or after any other error. */
    int (*write)(tls_session_t *s, const void *buf, size_t len);
    int (*close_notify)(tls_session_t *s);      /* repeat while TLS_WANT_* */
    /* TLS_CERT_* flags of the peer certificate; 0 if none was checked. */
    uint32_t (*verify_flags)(const tls_session_t *s);
} mbedtls_api_t;
#endif
