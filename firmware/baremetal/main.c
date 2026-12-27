/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Bare-metal user of the mbedTLS module: crypto vectors, then TLS between a
 * client and a server session in one loop, over in-memory ring buffers. */
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "firmoire_loader.h"
#include "mbedtls_module.h"
#include "certs.h"

#define NOINLINE __attribute__((noinline)) /* keeps test locals out of the stack measurement */

#define HOST "server.firmoire.test"
#define TIME_OK 1798761600 /* 2027-01-01, inside the certificates' validity */
#define TIME_2019 1546300800
#define TIME_2100 4102444800

/* X.509 flags, values from mbedTLS's x509.h: mbedtls_module.h has none. */

/* --- checks --- */
static unsigned checks, failures;
static bool check(bool ok, const char *what) {
    checks++;
    if (!ok) {
        failures++;
        kprintf("FAIL: %s\n", what);
    }
    return ok;
}

/* --- SysTick: 1 kHz --- */
#define TICKS_PER_MS (CPU_HZ / 1000u)
static volatile uint32_t ms;
void SysTick_Handler(void) { ms++; }
static uint32_t uptime_ms(void) { return ms; }

/* --- core services --- */
typedef struct { size_t size; uint32_t magic; } block_t; /* keeps 8-byte alignment */
#define BLOCK_MAGIC 0xA110CA7Eu
static size_t heap_now, heap_peak;
static unsigned heap_blocks, alloc_calls, fail_at; /* fail_at: 1-based, 0 = never */
static int mutexes, locks;

static void *api_calloc(size_t n, size_t size) {
    size_t bytes;
    if (fail_at && ++alloc_calls == fail_at) return NULL;
    if (__builtin_mul_overflow(n, size, &bytes) || bytes > SIZE_MAX - sizeof(block_t)) return NULL;
    block_t *b = calloc(1, sizeof *b + bytes);
    if (!b) return NULL;
    if ((uintptr_t)b & 7u) check(false, "calloc alignment");
    b->size = bytes;
    b->magic = BLOCK_MAGIC;
    heap_blocks++;
    heap_now += bytes;
    if (heap_now > heap_peak) heap_peak = heap_now;
    return b + 1;
}
static void api_free(void *p) {
    if (!p) return;
    block_t *b = (block_t *)p - 1;
    if (b->magic != BLOCK_MAGIC) {
        check(false, "free of a bad or freed pointer");
        return;
    }
    b->magic = 0;
    heap_blocks--;
    heap_now -= b->size;
    free(b);
}

/* Single-threaded: the mutexes do nothing. The counters only check the pairing. */
static void *no_mutex(void) { return NULL; }
static void *mutex_create(void) { mutexes++; return &mutexes; }
static void mutex_destroy(void *m) { (void)m; mutexes--; }
static void mutex_lock(void *m) { (void)m; locks++; }
static void mutex_unlock(void *m) { (void)m; locks--; }

static int64_t now = TIME_OK;
static int64_t unix_time(void) { return now; }

/* Without a hardware generator: TEST ONLY, NOT SECURE: a small PRNG stirred with SysTick. A product must use
 * a hardware TRNG here. */
static unsigned entropy_calls;
static int get_entropy(void *buf, size_t len) {
    entropy_calls++;
#ifdef BOARD_HAS_TRNG
    return board_entropy(buf, len) ? 0 : -1;
#endif
    static uint32_t x = 0x1234567u;
    uint8_t *p = buf;
    x += board_tick_left() + ms * 2654435761u;
    while (len--) {
        x += 0x9E3779B9u;
        uint32_t z = (x ^ (x >> 16)) * 0x85EBCA6Bu;
        *p++ = (uint8_t)(z >> 24);
    }
    return 0;
}

static bool quiet;
static void log_msg(const char *m) { if (!quiet) kprintf("module: %s\n", m); }

static const core_api_t core_api = {
    .size = sizeof core_api, .log = log_msg, .calloc = api_calloc, .free = api_free,
    .mutex_create = mutex_create, .mutex_destroy = mutex_destroy,
    .mutex_lock = mutex_lock, .mutex_unlock = mutex_unlock,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = get_entropy,
    .find_module = module_find,
};

/* --- main stack use, by painting from its low end (firmware.ld) --- */
extern uint32_t _heap_end[], _estack[];
#define PAINT 0xC5C5C5C5u
static __attribute__((noinline)) void stack_paint(void) {
    uint32_t *end = (uint32_t *)__builtin_frame_address(0) - 16;
    for (volatile uint32_t *p = _heap_end; p < end; p++) *p = PAINT;
}
static unsigned stack_peak(void) { /* bytes, from the top of the stack */
    const uint32_t *p = _heap_end;
    while (p < _estack && *p == PAINT) p++;
    return (unsigned)((uintptr_t)_estack - (uintptr_t)p);
}

/* --- crypto vectors --- */
static const mbedtls_api_t *tls;

static size_t unhex(uint8_t *out, const char *s) {
    size_t n = 0;
    for (; s[0] && s[1]; s += 2) {
        unsigned v = 0;
        for (int i = 0; i < 2; i++) v = v * 16 + (unsigned)(s[i] <= '9' ? s[i] - '0' : s[i] - 'a' + 10);
        out[n++] = (uint8_t)v;
    }
    return n;
}

static NOINLINE void test_sha256(void) { /* FIPS 180-4 examples */
    static const struct { const char *msg, *digest; } v[] = {
        {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
         "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
    };
    for (size_t i = 0; i < sizeof v / sizeof *v; i++) {
        uint8_t want[32], got[32] = {0};
        unhex(want, v[i].digest);
        check(tls->sha256(v[i].msg, strlen(v[i].msg), got) == 0 && !memcmp(got, want, 32), "sha256");
    }
}

static NOINLINE void test_gcm(void) { /* McGrew & Viega GCM test cases 4 and 16 */
    static const char pt_hex[] = "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                                 "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39";
    static const struct { unsigned bits; const char *key, *ct, *tag; } v[] = {
        {128, "feffe9928665731c6d6a8f9467308308",
         "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e"
         "21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091",
         "5bc94fbc3221a5db94fae95ae7121a47"},
        {256, "feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308",
         "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa"
         "8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662",
         "76fc6ece0f4e1768cddf8853bb2d551b"},
    };
    uint8_t key[32], iv[12], aad[20], pt[60], ct[60], tag[16], buf[60], t[16];
    unhex(iv, "cafebabefacedbaddecaf888");
    unhex(aad, "feedfacedeadbeeffeedfacedeadbeefabaddad2");
    unhex(pt, pt_hex);
    for (size_t i = 0; i < sizeof v / sizeof *v; i++) {
        unhex(key, v[i].key);
        unhex(ct, v[i].ct);
        unhex(tag, v[i].tag);
        memcpy(buf, pt, sizeof buf); /* in place */
        check(tls->gcm_encrypt(key, v[i].bits, iv, 12, aad, 20, buf, 60, buf, t) == 0 &&
              !memcmp(buf, ct, 60) && !memcmp(t, tag, 16), "gcm encrypt");
        check(tls->gcm_decrypt(key, v[i].bits, iv, 12, aad, 20, ct, 60, buf, tag) == 0 &&
              !memcmp(buf, pt, 60), "gcm decrypt");
        t[15] ^= 1;
        memset(buf, 0xEE, sizeof buf);
        check(tls->gcm_decrypt(key, v[i].bits, iv, 12, aad, 20, ct, 60, buf, t) == TLS_AUTH_FAILED,
              "gcm tampered tag rejected");
        check(memcmp(buf, pt, 60) != 0, "gcm releases no plaintext on a bad tag");
    }
    check(tls->gcm_encrypt(key, 100, iv, 12, NULL, 0, pt, 60, buf, t) < 0, "gcm bad key size");
}

static NOINLINE void test_random(void) {
    uint8_t a[32] = {0}, b[32] = {0};
    check(tls->random(a, 32) == 0 && tls->random(b, 32) == 0 && memcmp(a, b, 32), "random");
}

/* --- in-memory transport --- */
#define RING_SIZE 1500u /* smaller than a record, so WANT_WRITE really happens */
typedef struct { uint8_t buf[RING_SIZE]; size_t head, used; } ring_t;
typedef struct { ring_t *tx, *rx; } pipe_end_t;
static ring_t c2s, s2c;
static pipe_end_t client_end = {&c2s, &s2c}, server_end = {&s2c, &c2s};
static unsigned want_reads, want_writes;
static bool send_blocked, send_broken;
static bool end_of_stream; /* an empty ring means the peer is gone */

static int ring_send(void *ctx, const unsigned char *buf, size_t len) {
    ring_t *r = ((pipe_end_t *)ctx)->tx;
    size_t n = 0;
    if (send_broken) return -1;
    if (send_blocked) return TLS_WANT_WRITE;
    for (; n < len && r->used < RING_SIZE; n++, r->used++) r->buf[(r->head + r->used) % RING_SIZE] = buf[n];
    if (n || !len) return (int)n;
    want_writes++;
    return TLS_WANT_WRITE;
}
static int ring_recv(void *ctx, unsigned char *buf, size_t len) {
    ring_t *r = ((pipe_end_t *)ctx)->rx;
    size_t n = 0;
    for (; n < len && r->used; n++, r->used--) {
        buf[n] = r->buf[r->head];
        r->head = (r->head + 1) % RING_SIZE;
    }
    if (n || !len) return (int)n;
    if (end_of_stream) return 0;
    want_reads++;
    return TLS_WANT_READ;
}

/* --- TLS --- */
#define MAX_STEPS 20000 /* a stuck exchange fails instead of hanging */
static bool again(int r) { return r == TLS_WANT_READ || r == TLS_WANT_WRITE; }

typedef struct {
    tls_config_t *client_cfg, *server_cfg;
    tls_session_t *client, *server;
} link_t;

static tls_config_t *client_config(const void *ca, size_t len) {
    tls_config_params_t p = {.size = sizeof p, .role = TLS_CLIENT, .ca = ca, .ca_len = len};
    return tls->config_new(&p, NULL);
}
static tls_config_t *server_config(void) {
    tls_config_params_t p = {
        .size = sizeof p, .role = TLS_SERVER,
        .cert = server_der, .cert_len = sizeof server_der,
        .key = server_key_der, .key_len = sizeof server_key_der,
    };
    return tls->config_new(&p, NULL);
}

static void link_close(link_t *l) {
    if (l->client) tls->session_free(l->client);
    if (l->server) tls->session_free(l->server);
    if (l->client_cfg) tls->config_free(l->client_cfg);
    if (l->server_cfg) tls->config_free(l->server_cfg);
}
static bool link_open(link_t *l, const void *ca, size_t ca_len, const char *host) {
    memset(l, 0, sizeof *l);
    memset(&c2s, 0, sizeof c2s);
    memset(&s2c, 0, sizeof s2c);
    if ((l->client_cfg = client_config(ca, ca_len)) && (l->server_cfg = server_config()) &&
        (l->client = tls->session_new(l->client_cfg, host, ring_send, ring_recv, &client_end, NULL)) &&
        (l->server = tls->session_new(l->server_cfg, NULL, ring_send, ring_recv, &server_end, NULL)))
        return true;
    link_close(l);
    return false;
}

/* Runs both sides until each has finished or failed. */
static void link_handshake(link_t *l, int *rc, int *rs) {
    *rc = *rs = TLS_WANT_READ;
    for (int i = 0; i < MAX_STEPS && (again(*rc) || again(*rs)); i++) {
        if (again(*rc)) *rc = tls->handshake(l->client);
        if (again(*rs)) *rs = tls->handshake(l->server);
        /* One side has failed and the other has nothing left to read. */
        if ((*rc < 0 && !again(*rc) && *rs == TLS_WANT_READ && !c2s.used) ||
            (*rs < 0 && !again(*rs) && *rc == TLS_WANT_READ && !s2c.used)) break;
    }
}

static uint8_t pattern(size_t i, unsigned seed) { return (uint8_t)(i * 31u + (i >> 8) + seed); }

/* Sends len bytes from one session to the other and compares them. */
static bool transfer(tls_session_t *from, tls_session_t *to, size_t len, unsigned seed) {
    static uint8_t out[10000], in[700];
    size_t sent = 0, got = 0;
    if (len > sizeof out) return false;
    for (size_t i = 0; i < len; i++) out[i] = pattern(i, seed);
    for (int step = 0; got < len; step++) {
        if (step == MAX_STEPS) return false;
        if (sent < len) {
            int w = tls->write(from, out + sent, len - sent);
            if (w > 0) sent += (size_t)w;
            else if (!again(w)) return false;
        }
        int r = tls->read(to, in, sizeof in);
        if (r > 0) {
            for (int i = 0; i < r; i++)
                if (got >= len || in[i] != pattern(got++, seed)) return false;
        } else if (!again(r)) return false;
    }
    return sent == len;
}

static int retry_close(tls_session_t *s) {
    int r = TLS_WANT_WRITE;
    for (int i = 0; i < MAX_STEPS && again(r); i++) r = tls->close_notify(s);
    return r;
}

static NOINLINE void test_tls(unsigned round) {
    link_t l;
    int rc, rs;
    uint8_t b;
    if (!check(link_open(&l, ca_der, sizeof ca_der, HOST), "session setup")) return;
    size_t setup = heap_now;

    uint32_t t0, t1, v0, v1;
    do { t0 = ms; v0 = board_tick_left(); } while (t0 != ms);
    link_handshake(&l, &rc, &rs);
    do { t1 = ms; v1 = board_tick_left(); } while (t1 != ms);

    if (check(rc == 0 && rs == 0, "handshake")) {
        check(tls->verify_flags(l.client) == 0, "verify_flags after success");
        kprintf("handshake %u: %u SysTick ticks (%u ms), heap %u after setup, %u connected\n",
                round, (t1 - t0) * TICKS_PER_MS + v0 - v1, t1 - t0, (unsigned)setup, (unsigned)heap_now);
        check(transfer(l.client, l.server, 5, 1), "client to server, 5 bytes");
        check(transfer(l.server, l.client, 300, 2), "server to client, 300 bytes");
        check(transfer(l.client, l.server, 10000, 3), "client to server, 10000 bytes");
        check(transfer(l.server, l.client, 10000, 4), "server to client, 10000 bytes");
        check(retry_close(l.client) == 0, "client close_notify");
        check(tls->read(l.server, &b, 1) == TLS_CLOSE_NOTIFY, "server sees the close");
        check(retry_close(l.server) == 0, "server close_notify");
        check(tls->read(l.client, &b, 1) == TLS_CLOSE_NOTIFY, "client sees the close");
    } else kprintf("  client %d, server %d\n", rc, rs);
    link_close(&l);
}

/* A write must never report success for data that is not sent. */
static bool link_connect(link_t *l) {
    int rc = -1, rs = -1;
    if (link_open(l, ca_der, sizeof ca_der, HOST)) link_handshake(l, &rc, &rs);
    return check(rc == 0 && rs == 0, "writes: connect");
}
static NOINLINE void test_lost_writes(void) {
    link_t l;
    char in[16];
    if (!link_connect(&l)) return;
    send_blocked = true;
    check(tls->write(l.client, "", 0) == 0, "writes: empty write queues nothing");
    send_blocked = false;
    check(tls->write(l.client, "IMPORTANT", 9) == 9 && tls->read(l.server, in, sizeof in) == 9 &&
          !memcmp(in, "IMPORTANT", 9), "writes: data after an empty write arrives");
    link_close(&l);

    if (!link_connect(&l)) return;
    send_broken = true;
    check(tls->write(l.client, "first", 5) == -1, "writes: transport error reported");
    send_broken = false;
    check(tls->write(l.client, "SECOND", 6) == TLS_BAD_INPUT, "writes: refused after an error");
    link_close(&l);

    if (!link_connect(&l)) return;
    send_blocked = true;
    check(tls->write(l.client, "last", 4) == TLS_WANT_WRITE, "writes: blocked");
    check(tls->close_notify(l.client) == TLS_WANT_WRITE, "writes: close waits");
    send_blocked = false;
    check(tls->write(l.client, "after", 5) == TLS_BAD_INPUT, "writes: refused after close");
    check(tls->close_notify(l.client) == 0, "writes: close completes");
    check(tls->read(l.server, in, sizeof in) == 4 && !memcmp(in, "last", 4), "writes: queued data arrives");
    check(tls->read(l.server, in, sizeof in) == TLS_CLOSE_NOTIFY, "writes: then the close");
    link_close(&l);
    kprintf("lost writes: done\n");
}

/* The DRBG reseeds itself every RESEED_CALLS calls, which needs extra stack.
 * Make that happen at each possible point of a handshake. */
#define RESEED_CALLS 10000u
#define MAX_RESEED_STACK 2560u /* GUIDE.md tells users to plan for this */
static NOINLINE void test_reseed(void) {
    uint8_t b;
    unsigned hit = 0, at = 0;
    for (; at < 100; at++) {
        unsigned n = entropy_calls;
        while (entropy_calls == n) tls->random(&b, 1);
        for (unsigned i = 1; i < RESEED_CALLS - at; i++) tls->random(&b, 1);
        link_t l;
        int rc, rs;
        if (!check(entropy_calls == n + 1, "reseed: interval") ||
            !check(link_open(&l, ca_der, sizeof ca_der, HOST), "reseed: setup")) return;
        link_handshake(&l, &rc, &rs);
        check(rc == 0 && rs == 0, "reseed: handshake");
        link_close(&l);
        if (entropy_calls == n + 1) break; /* past the last DRBG call of a handshake */
        hit++;
    }
    kprintf("reseed: at each of %u DRBG calls, peak main stack %u bytes\n", hit, stack_peak());
    check(hit > 5 && at < 100, "reseed: covered the whole handshake");
    check(stack_peak() <= MAX_RESEED_STACK, "reseed: stack within the documented limit");
}

static NOINLINE void test_edge_cases(void) {
    static uint8_t a[1200], b[1200], in[1200];
    link_t l;
    int rc, rs, w, r = 0;
    size_t sent = 0, got = 0;
    bool ok = true;
    memset(a, 'a', sizeof a);
    memset(b, 'b', sizeof b);
    if (!check(link_open(&l, ca_der, sizeof ca_der, HOST), "edge: setup")) return;
    check(tls->verify_flags(l.client) == 0, "edge: no flags before the handshake");
    link_handshake(&l, &rc, &rs);
    check(rc == 0 && rs == 0, "edge: handshake");
    check(tls->verify_flags(l.server) == 0, "edge: no flags without client certificate");

    while ((w = tls->write(l.client, a, sizeof a)) > 0) sent += (size_t)w;
    check(w == TLS_WANT_WRITE, "edge: transport full");
    check(tls->write(l.client, b, 50) == TLS_BAD_INPUT, "edge: retry with other length refused");
    check(tls->write(l.client, b, sizeof b) == TLS_BAD_INPUT, "edge: retry with other buffer refused");
    for (int i = 0; i < MAX_STEPS && again(w); i++) {
        if ((r = tls->read(l.server, in, sizeof in)) > 0) got += (size_t)r;
        w = tls->write(l.client, a, sizeof a);
    }
    check(w == (int)sizeof a, "edge: correct retry succeeds");
    sent += (size_t)w;
    end_of_stream = true;
    while ((r = tls->read(l.server, in, sizeof in)) > 0) {
        for (int i = 0; i < r; i++) ok &= in[i] == 'a';
        got += (size_t)r;
    }
    end_of_stream = false;
    check(ok && got == sent, "edge: nothing lost or replaced");
    check(r == TLS_TRUNCATED, "edge: missing close is reported");
    link_close(&l);

    int err = 1;
    tls_config_params_t p = {.size = sizeof p, .role = TLS_CLIENT, .ca = "junk", .ca_len = 5};
    check(!tls->config_new(&p, &err) && err < 0, "edge: error code returned");
    kprintf("edge cases: done\n");
}

static NOINLINE void test_rejected(const char *what, const void *ca, size_t ca_len, const char *host,
                          int64_t time, uint32_t want_flags) {
    link_t l;
    int rc, rs;
    now = time;
    if (check(link_open(&l, ca, ca_len, host), what)) {
        link_handshake(&l, &rc, &rs);
        uint32_t flags = tls->verify_flags(l.client);
        kprintf("%s: client %d, server %d, flags %x\n", what, rc, rs, flags);
        check(rc == TLS_CERT_REJECTED && flags == want_flags, what);
        check(rs < 0 && !again(rs), "server is told about the rejection");
        link_close(&l);
    }
    now = TIME_OK;
}

static NOINLINE void test_bad_params(void) {
    tls_config_params_t p = {.size = sizeof p, .role = TLS_CLIENT};
    check(!tls->config_new(&p, NULL), "client without a CA refused");
    p.ca = "garbage";
    p.ca_len = 8;
    check(!tls->config_new(&p, NULL), "unparsable CA refused");
    p.ca = ca_der;
    p.ca_len = sizeof ca_der;
    p.size = 0;
    check(!tls->config_new(&p, NULL), "wrong params size refused");
    p.size = sizeof p;
    p.role = TLS_SERVER;
    check(!tls->config_new(&p, NULL), "server without a certificate refused");
    tls_config_t *c = client_config(ca_der, sizeof ca_der);
    if (check(c != NULL, "client config"))
        check(!tls->session_new(c, NULL, ring_send, ring_recv, &client_end, NULL),
              "client without a hostname refused");
    if (c) tls->config_free(c);
}

/* Fails one allocation at a time. Nothing may crash, leak or succeed wrongly. */
static NOINLINE void test_out_of_memory(void) {
    size_t base = heap_now;
    unsigned n = 1, tried = 0;
    quiet = true; /* one log line per injected failure otherwise */
    for (;; tried++) {
        link_t l;
        int rc = -1, rs = -1;
        alloc_calls = 0;
        fail_at = n;
        bool open = link_open(&l, ca_der, sizeof ca_der, HOST);
        if (open) link_handshake(&l, &rc, &rs);
        bool injected = alloc_calls >= n;
        fail_at = 0;
        if (open) link_close(&l);
        if (!check(heap_now == base, "no leak after a failed allocation")) {
            kprintf("  allocation %u, leaked %u\n", n, (unsigned)(heap_now - base));
            break;
        }
        if (!injected) {
            check(rc == 0 && rs == 0, "handshake without a failure");
            break;
        }
        n += n < 60 ? 1 : n / 8; /* all of setup, then samples of the handshake */
    }
    quiet = false;
    kprintf("out of memory: %u injected failures handled\n", tried);
}

int main(void) {
    stack_paint();
    board_init();
    kprintf("--- boot ---\n");
    board_tick_start(1000);

    registry_load(1);
    if (module_install(STAGING_ADDR) == INSTALL_OK) board_reset();
    const module_entry_t *m = module_start(MODULE_ID_MBEDTLS, &core_api);
    if (!check(m != NULL, "module start")) board_exit(false);
    tls = m->exports;
    check(tls->size >= sizeof *tls, "module API size");
    size_t base = heap_now;
    unsigned base_blocks = heap_blocks;
    int base_mutexes = mutexes;
    kprintf("%s, module keeps %u heap bytes\n", tls->version(), (unsigned)base);

    test_sha256();
    test_gcm();
    test_random();
    kprintf("crypto: done, peak stack %u\n", stack_peak());

    for (unsigned i = 1; i <= 4; i++) {
        test_tls(i);
        check(heap_now == base && heap_blocks == base_blocks, "no heap leak after a connection");
    }
    check(want_reads && want_writes, "both WANT_READ and WANT_WRITE exercised");
    unsigned tls_heap = (unsigned)heap_peak, tls_stack = stack_peak();
    kprintf("peak heap %u bytes (client and server together), peak main stack %u bytes\n",
            tls_heap, tls_stack);
#ifdef BOARD_SIMULATED
    kprintf("note: QEMU time is not real cycle time\n");
#endif

    test_rejected("wrong hostname", ca_der, sizeof ca_der, "other.firmoire.test", TIME_OK, TLS_CERT_WRONG_HOST);
    test_rejected("other CA", other_ca_pem, sizeof other_ca_pem, HOST, TIME_OK, TLS_CERT_NOT_TRUSTED);
    test_rejected("not yet valid", ca_der, sizeof ca_der, HOST, TIME_2019, TLS_CERT_NOT_YET_VALID);
    test_rejected("expired", ca_der, sizeof ca_der, HOST, TIME_2100, TLS_CERT_EXPIRED);
    test_rejected("clock not set", ca_der, sizeof ca_der, HOST, 0, TLS_CERT_NOT_YET_VALID);
    test_bad_params();
    test_edge_cases();
    test_lost_writes();
    test_reseed();
    check(heap_now == base && heap_blocks == base_blocks, "no heap leak after rejections");

    test_out_of_memory();
    test_tls(5); /* still usable */
    check(heap_now == base && heap_blocks == base_blocks, "no heap leak at the end");
    check(locks == 0 && mutexes == base_mutexes, "mutexes balanced");

    if (failures == 0) module_confirm(MODULE_ID_MBEDTLS);
    m->deinit();
    kprintf("after deinit: %u heap bytes, %u mutexes\n", (unsigned)heap_now, (unsigned)mutexes);
    check(heap_now == 0 && mutexes == 0, "deinit releases everything");

    core_api_t broken = core_api;
    broken.mutex_create = no_mutex;
    check(m->init(&broken) != 0, "init fails without a mutex");
    m->deinit();

    kprintf("baremetal: %u checks, %u failed\n", checks, failures);
    board_exit(failures == 0);
}
