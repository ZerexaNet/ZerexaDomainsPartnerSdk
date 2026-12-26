/* Zerexa Domains partner SDK for C. See include/zerexa_partner.h. */
#include "zerexa_partner.h"

#include <ctype.h>
#include <curl/curl.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define MAX_RETRY_DELAY 30.0
#define MAX_RESPONSE_BYTES (8u << 20)
#define JSON_MAX_DEPTH 64

struct zerexa_client {
    char *partner_id;
    char *token;
    char *base_url;
    char *user_agent;
    long timeout_ms;
    int max_retries;
    void (*sleep_fn)(double, void *);
    void *sleep_ctx;
};

/* ---------- small growable buffer ---------- */

typedef struct {
    char *data;
    size_t len, cap;
    int failed;
} buf;

static void buf_put(buf *b, const char *s, size_t n) {
    if (b->failed) return;
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + n + 1) cap *= 2;
        char *p = realloc(b->data, cap);
        if (!p) {
            b->failed = 1;
            return;
        }
        b->data = p;
        b->cap = cap;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void buf_str(buf *b, const char *s) { buf_put(b, s, strlen(s)); }

static void buf_fmt(buf *b, const char *fmt, ...) {
    char tmp[64];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof tmp) {
        b->failed = 1;
        return;
    }
    buf_put(b, tmp, (size_t)n);
}

/* Appends s as a JSON string literal. */
static void buf_json(buf *b, const char *s) {
    buf_put(b, "\"", 1);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '"': buf_put(b, "\\\"", 2); break;
        case '\\': buf_put(b, "\\\\", 2); break;
        case '\n': buf_put(b, "\\n", 2); break;
        case '\r': buf_put(b, "\\r", 2); break;
        case '\t': buf_put(b, "\\t", 2); break;
        case '\b': buf_put(b, "\\b", 2); break;
        case '\f': buf_put(b, "\\f", 2); break;
        default:
            if (*p < 0x20) buf_fmt(b, "\\u%04x", *p);
            else buf_put(b, (const char *)p, 1);
        }
    }
    buf_put(b, "\"", 1);
}

/* Appends s percent-encoded (RFC 3986 unreserved characters pass through). */
static void buf_urlenc(buf *b, const char *s) {
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            buf_put(b, (const char *)p, 1);
        } else {
            char enc[3] = {'%', hex[*p >> 4], hex[*p & 15]};
            buf_put(b, enc, 3);
        }
    }
}

static char *dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

/* ---------- responses ---------- */

static void response_reset(zerexa_response *r) {
    memset(r, 0, sizeof *r);
    r->retry_after_seconds = -1;
}

void zerexa_response_free(zerexa_response *r) {
    if (!r) return;
    free(r->body);
    free(r->code);
    free(r->message);
    response_reset(r);
}

static zerexa_status fail(zerexa_response *out, zerexa_status status, const char *message) {
    out->status = status;
    free(out->message);
    out->message = dup_str(message);
    if (!out->message && message) out->status = ZEREXA_ERR_NO_MEMORY;
    return out->status;
}

const char *zerexa_status_string(zerexa_status s) {
    switch (s) {
    case ZEREXA_OK: return "ok";
    case ZEREXA_ERR_INVALID_ARGUMENT: return "invalid argument";
    case ZEREXA_ERR_API: return "API error";
    case ZEREXA_ERR_NETWORK: return "network error";
    case ZEREXA_ERR_TIMEOUT: return "timeout";
    case ZEREXA_ERR_NO_MEMORY: return "out of memory";
    }
    return "unknown";
}

/* ---------- argument checks (return a trimmed, owned copy or NULL) ---------- */

static char *trimmed(const char *s) {
    if (!s) return NULL;
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) n--;
    if (n == 0) return NULL;
    char *p = malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static int valid_email(const char *e) {
    const char *at = strchr(e, '@');
    if (!at || at == e || strchr(at + 1, '@')) return 0;
    for (const char *p = e; *p; p++)
        if (isspace((unsigned char)*p)) return 0;
    const char *host = at + 1;
    size_t n = strlen(host);
    for (size_t i = 1; i + 1 < n; i++)
        if (host[i] == '.') return 1;
    return 0;
}

typedef struct {
    char *items[8];
    int count;
} arena;

static const char *keep(arena *a, char *s) {
    if (s && a->count < 8) a->items[a->count++] = s;
    return s;
}

static void arena_free(arena *a) {
    for (int i = 0; i < a->count; i++) free(a->items[i]);
    a->count = 0;
}

static const char *arg_text(arena *a, const char *name, const char *v, zerexa_response *out) {
    char *t = trimmed(v);
    if (!t) {
        char msg[96];
        snprintf(msg, sizeof msg, "%s is required", name);
        fail(out, ZEREXA_ERR_INVALID_ARGUMENT, msg);
        return NULL;
    }
    return keep(a, t);
}

static const char *arg_email(arena *a, const char *name, const char *v, zerexa_response *out) {
    char *t = trimmed(v);
    if (!t) {
        char msg[96];
        snprintf(msg, sizeof msg, "%s is required", name);
        fail(out, ZEREXA_ERR_INVALID_ARGUMENT, msg);
        return NULL;
    }
    for (char *p = t; *p; p++) *p = (char)tolower((unsigned char)*p);
    if (!valid_email(t)) {
        free(t);
        char msg[96];
        snprintf(msg, sizeof msg, "%s is not a valid email address", name);
        fail(out, ZEREXA_ERR_INVALID_ARGUMENT, msg);
        return NULL;
    }
    return keep(a, t);
}

static int arg_nameservers(const char *const *ns, size_t count, zerexa_response *out) {
    if (!ns || count < 2 || count > 10) {
        fail(out, ZEREXA_ERR_INVALID_ARGUMENT, "nameservers must have 2 to 10 host names");
        return 0;
    }
    for (size_t i = 0; i < count; i++) {
        char *t = trimmed(ns[i]);
        if (!t) {
            fail(out, ZEREXA_ERR_INVALID_ARGUMENT, "nameservers must not contain empty host names");
            return 0;
        }
        free(t);
    }
    return 1;
}

static void json_nameservers(buf *b, const char *const *ns, size_t count) {
    buf_str(b, "[");
    for (size_t i = 0; i < count; i++) {
        char *t = trimmed(ns[i]);
        if (i) buf_str(b, ",");
        buf_json(b, t ? t : "");
        free(t);
    }
    buf_str(b, "]");
}

/* ---------- a strict, minimal JSON reader for the top-level error fields ---------- */

typedef struct {
    const char *p, *end;
} jp;

static void ws(jp *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) j->p++;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int read_u4(jp *j, unsigned *u) {
    if (j->end - j->p < 4) return 0;
    *u = 0;
    for (int i = 0; i < 4; i++) {
        int h = hexval(j->p[i]);
        if (h < 0) return 0;
        *u = *u * 16 + (unsigned)h;
    }
    j->p += 4;
    return 1;
}

/* Parses a string; stores it in *dst (malloc'd) when dst is not NULL. */
static int json_string(jp *j, char **dst) {
    if (j->p >= j->end || *j->p != '"') return 0;
    j->p++;
    buf b = {0};
    while (j->p < j->end && *j->p != '"') {
        unsigned char c = (unsigned char)*j->p++;
        if (c < 0x20) goto bad;
        if (c != '\\') {
            if (dst) buf_put(&b, (const char *)&c, 1);
            continue;
        }
        if (j->p >= j->end) goto bad;
        char e = *j->p++;
        char one = 0;
        switch (e) {
        case '"': one = '"'; break;
        case '\\': one = '\\'; break;
        case '/': one = '/'; break;
        case 'b': one = '\b'; break;
        case 'f': one = '\f'; break;
        case 'n': one = '\n'; break;
        case 'r': one = '\r'; break;
        case 't': one = '\t'; break;
        case 'u': {
            unsigned u, lo;
            if (!read_u4(j, &u)) goto bad;
            if (u >= 0xD800 && u <= 0xDBFF) {
                if (j->end - j->p < 6 || j->p[0] != '\\' || j->p[1] != 'u') goto bad;
                j->p += 2;
                if (!read_u4(j, &lo) || lo < 0xDC00 || lo > 0xDFFF) goto bad;
                u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
            } else if (u >= 0xDC00 && u <= 0xDFFF) {
                goto bad;
            }
            char utf8[4];
            size_t n;
            if (u < 0x80) { utf8[0] = (char)u; n = 1; }
            else if (u < 0x800) { utf8[0] = (char)(0xC0 | (u >> 6)); utf8[1] = (char)(0x80 | (u & 0x3F)); n = 2; }
            else if (u < 0x10000) { utf8[0] = (char)(0xE0 | (u >> 12)); utf8[1] = (char)(0x80 | ((u >> 6) & 0x3F)); utf8[2] = (char)(0x80 | (u & 0x3F)); n = 3; }
            else { utf8[0] = (char)(0xF0 | (u >> 18)); utf8[1] = (char)(0x80 | ((u >> 12) & 0x3F)); utf8[2] = (char)(0x80 | ((u >> 6) & 0x3F)); utf8[3] = (char)(0x80 | (u & 0x3F)); n = 4; }
            if (dst) buf_put(&b, utf8, n);
            continue;
        }
        default: goto bad;
        }
        if (dst) buf_put(&b, &one, 1);
    }
    if (j->p >= j->end || b.failed) goto bad;
    j->p++;
    if (dst) *dst = b.data ? b.data : dup_str("");
    else free(b.data);
    return dst ? *dst != NULL : 1;
bad:
    free(b.data);
    return 0;
}

static int json_number(jp *j, double *out) {
    const char *s = j->p;
    if (j->p < j->end && *j->p == '-') j->p++;
    if (j->p >= j->end || !isdigit((unsigned char)*j->p)) return 0;
    if (*j->p == '0') j->p++;
    else while (j->p < j->end && isdigit((unsigned char)*j->p)) j->p++;
    if (j->p < j->end && *j->p == '.') {
        j->p++;
        if (j->p >= j->end || !isdigit((unsigned char)*j->p)) return 0;
        while (j->p < j->end && isdigit((unsigned char)*j->p)) j->p++;
    }
    if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
        j->p++;
        if (j->p < j->end && (*j->p == '+' || *j->p == '-')) j->p++;
        if (j->p >= j->end || !isdigit((unsigned char)*j->p)) return 0;
        while (j->p < j->end && isdigit((unsigned char)*j->p)) j->p++;
    }
    if (out) {
        char tmp[64];
        size_t n = (size_t)(j->p - s);
        if (n >= sizeof tmp) n = sizeof tmp - 1;
        memcpy(tmp, s, n);
        tmp[n] = '\0';
        *out = strtod(tmp, NULL);
    }
    return 1;
}

static int json_literal(jp *j, const char *word) {
    size_t n = strlen(word);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, word, n) != 0) return 0;
    j->p += n;
    return 1;
}

static int json_skip(jp *j, int depth);

static int json_container(jp *j, int depth, char open, char close) {
    if (depth > JSON_MAX_DEPTH || *j->p != open) return 0;
    j->p++;
    ws(j);
    if (j->p < j->end && *j->p == close) {
        j->p++;
        return 1;
    }
    for (;;) {
        if (open == '{') {
            ws(j);
            if (!json_string(j, NULL)) return 0;
            ws(j);
            if (j->p >= j->end || *j->p != ':') return 0;
            j->p++;
        }
        ws(j);
        if (!json_skip(j, depth + 1)) return 0;
        ws(j);
        if (j->p >= j->end) return 0;
        if (*j->p == ',') { j->p++; continue; }
        if (*j->p == close) { j->p++; return 1; }
        return 0;
    }
}

static int json_skip(jp *j, int depth) {
    if (j->p >= j->end) return 0;
    switch (*j->p) {
    case '{': return json_container(j, depth, '{', '}');
    case '[': return json_container(j, depth, '[', ']');
    case '"': return json_string(j, NULL);
    case 't': return json_literal(j, "true");
    case 'f': return json_literal(j, "false");
    case 'n': return json_literal(j, "null");
    default: return json_number(j, NULL);
    }
}

typedef struct {
    int is_object;
    int success_false;
    int banned;
    char *code;
    char *error;
    double retry_after; /* < 0 when absent */
} envelope;

/* Reads the top-level object. Returns 1 only for a complete, valid JSON object. */
static int read_envelope(const char *body, size_t len, envelope *env) {
    memset(env, 0, sizeof *env);
    env->retry_after = -1;
    if (!body) return 0;
    jp j = {body, body + len};
    ws(&j);
    if (j.p >= j.end || *j.p != '{') return 0;
    j.p++;
    ws(&j);
    if (j.p < j.end && *j.p == '}') {
        j.p++;
        goto done;
    }
    for (;;) {
        char *key = NULL;
        ws(&j);
        if (!json_string(&j, &key)) goto bad;
        ws(&j);
        if (j.p >= j.end || *j.p != ':') { free(key); goto bad; }
        j.p++;
        ws(&j);
        int ok;
        if (strcmp(key, "code") == 0 && j.p < j.end && *j.p == '"') {
            free(env->code);
            env->code = NULL;
            ok = json_string(&j, &env->code);
        } else if (strcmp(key, "error") == 0 && j.p < j.end && *j.p == '"') {
            free(env->error);
            env->error = NULL;
            ok = json_string(&j, &env->error);
        } else if (strcmp(key, "retryAfterSeconds") == 0 && j.p < j.end && (*j.p == '-' || isdigit((unsigned char)*j.p))) {
            double v;
            ok = json_number(&j, &v);
            if (ok && v >= 0) env->retry_after = v;
        } else if (strcmp(key, "success") == 0 && json_literal(&j, "false")) {
            env->success_false = 1;
            ok = 1;
        } else if (strcmp(key, "banned") == 0 && json_literal(&j, "true")) {
            env->banned = 1;
            ok = 1;
        } else {
            ok = json_skip(&j, 1);
        }
        free(key);
        if (!ok) goto bad;
        ws(&j);
        if (j.p >= j.end) goto bad;
        if (*j.p == ',') { j.p++; continue; }
        if (*j.p == '}') { j.p++; break; }
        goto bad;
    }
done:
    ws(&j);
    if (j.p != j.end) goto bad;
    env->is_object = 1;
    return 1;
bad:
    free(env->code);
    free(env->error);
    memset(env, 0, sizeof *env);
    env->retry_after = -1;
    return 0;
}

/* ---------- client ---------- */

zerexa_status zerexa_global_init(void) {
    return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK ? ZEREXA_OK : ZEREXA_ERR_NETWORK;
}

void zerexa_global_cleanup(void) { curl_global_cleanup(); }

void zerexa_options_init(zerexa_options *o) {
    memset(o, 0, sizeof *o);
    o->timeout_ms = 15000;
    o->max_retries = 2;
}

static zerexa_status new_fail(char *errbuf, size_t errlen, zerexa_status s, const char *msg) {
    if (errbuf && errlen) snprintf(errbuf, errlen, "%s", msg);
    return s;
}

zerexa_status zerexa_client_new(const zerexa_options *o, zerexa_client **out, char *errbuf, size_t errlen) {
    if (!o || !out) return new_fail(errbuf, errlen, ZEREXA_ERR_INVALID_ARGUMENT, "options and out are required");
    *out = NULL;
    const char *id = o->partner_id ? o->partner_id : "";
    size_t idlen = strlen(id);
    int id_ok = idlen >= 1 && idlen <= 32 && id[0] != '-';
    for (size_t i = 0; id_ok && i < idlen; i++)
        id_ok = (id[i] >= 'a' && id[i] <= 'z') || (id[i] >= '0' && id[i] <= '9') || id[i] == '-';
    if (!id_ok)
        return new_fail(errbuf, errlen, ZEREXA_ERR_INVALID_ARGUMENT,
                        "partner_id must be 1-32 lowercase letters, digits or hyphens, starting with a letter or digit");
    char *token = trimmed(o->token);
    if (!token) return new_fail(errbuf, errlen, ZEREXA_ERR_INVALID_ARGUMENT, "token is required");
    const char *base = o->base_url ? o->base_url : ZEREXA_DEFAULT_BASE_URL;
    const char *host = strncmp(base, "https://", 8) == 0 ? base + 8 : strncmp(base, "http://", 7) == 0 ? base + 7 : NULL;
    if (!host || !*host || *host == '/') {
        free(token);
        return new_fail(errbuf, errlen, ZEREXA_ERR_INVALID_ARGUMENT, "base_url must be an absolute https URL");
    }
    if (o->timeout_ms <= 0 || o->max_retries < 0) {
        free(token);
        return new_fail(errbuf, errlen, ZEREXA_ERR_INVALID_ARGUMENT, "timeout_ms must be positive and max_retries not negative");
    }
    zerexa_client *c = calloc(1, sizeof *c);
    buf ua = {0};
    buf_str(&ua, "zerexa-partner-sdk-c/" ZEREXA_PARTNER_VERSION);
    if (o->user_agent && *o->user_agent) {
        buf_str(&ua, " ");
        buf_str(&ua, o->user_agent);
    }
    if (c) {
        c->partner_id = dup_str(id);
        c->base_url = dup_str(base);
        c->token = token;
        c->user_agent = ua.failed ? NULL : ua.data;
        c->timeout_ms = o->timeout_ms;
        c->max_retries = o->max_retries;
        c->sleep_fn = o->sleep_fn;
        c->sleep_ctx = o->sleep_ctx;
    }
    if (!c || !c->partner_id || !c->base_url || !c->user_agent) {
        if (c) {
            c->token = NULL;
            zerexa_client_free(c);
        }
        free(token);
        if (ua.failed) free(ua.data);
        return new_fail(errbuf, errlen, ZEREXA_ERR_NO_MEMORY, "out of memory");
    }
    size_t n = strlen(c->base_url);
    while (n && c->base_url[n - 1] == '/') c->base_url[--n] = '\0';
    *out = c;
    return ZEREXA_OK;
}

void zerexa_client_free(zerexa_client *c) {
    if (!c) return;
    if (c->token) {
        volatile char *t = c->token; /* wipe the secret before freeing */
        while (*t) *t++ = 0;
        free(c->token);
    }
    free(c->partner_id);
    free(c->base_url);
    free(c->user_agent);
    free(c);
}

static void do_sleep(zerexa_client *c, double seconds) {
    if (c->sleep_fn) {
        c->sleep_fn(seconds, c->sleep_ctx);
        return;
    }
    if (seconds <= 0) return;
#ifdef _WIN32
    Sleep((DWORD)(seconds * 1000));
#else
    struct timespec ts;
    ts.tv_sec = (time_t)seconds;
    ts.tv_nsec = (long)((seconds - (double)ts.tv_sec) * 1e9);
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
    }
#endif
}

static double backoff(int attempt) {
    double d = 0.5 * pow(2, attempt > 16 ? 16 : attempt);
    return d > MAX_RETRY_DELAY ? MAX_RETRY_DELAY : d;
}

typedef struct {
    buf body;
    double retry_after_header;
    int too_large;
} transfer;

static size_t on_body(char *ptr, size_t size, size_t nmemb, void *ud) {
    transfer *t = ud;
    size_t n = size * nmemb;
    if (t->body.len + n > MAX_RESPONSE_BYTES) {
        t->too_large = 1;
        return 0;
    }
    buf_put(&t->body, ptr, n);
    return t->body.failed ? 0 : n;
}

/* ASCII case-insensitive prefix match (portable: no strncasecmp on Windows). */
static int has_prefix_ci(const char *s, size_t n, const char *prefix) {
    size_t m = strlen(prefix);
    if (n < m) return 0;
    for (size_t i = 0; i < m; i++)
        if (tolower((unsigned char)s[i]) != prefix[i]) return 0;
    return 1;
}

static size_t on_header(char *ptr, size_t size, size_t nmemb, void *ud) {
    transfer *t = ud;
    size_t n = size * nmemb;
    if (n > 12 && has_prefix_ci(ptr, n, "retry-after:")) {
        char tmp[32];
        size_t m = n - 12 < sizeof tmp - 1 ? n - 12 : sizeof tmp - 1;
        memcpy(tmp, ptr + 12, m);
        tmp[m] = '\0';
        char *end;
        double v = strtod(tmp, &end);
        if (end != tmp && v >= 0) t->retry_after_header = v;
    }
    return n;
}

zerexa_status zerexa_request(zerexa_client *c, const char *method, const char *path, const char *const *query,
                             const char *json_body, int idempotent, zerexa_response *out) {
    if (!out) return ZEREXA_ERR_INVALID_ARGUMENT;
    response_reset(out);
    if (!c || !method || !path) return fail(out, ZEREXA_ERR_INVALID_ARGUMENT, "client, method and path are required");
    int is_post = strcmp(method, "POST") == 0;
    if (!is_post && strcmp(method, "GET") != 0) return fail(out, ZEREXA_ERR_INVALID_ARGUMENT, "method must be GET or POST");

    buf url = {0};
    buf_str(&url, c->base_url);
    buf_str(&url, "/api/");
    buf_str(&url, c->partner_id);
    buf_str(&url, "/");
    buf_str(&url, path);
    if (query) {
        for (int i = 0; query[i] && query[i + 1]; i += 2) {
            buf_str(&url, i == 0 ? "?" : "&");
            buf_urlenc(&url, query[i]);
            buf_str(&url, "=");
            buf_urlenc(&url, query[i + 1]);
        }
    }
    buf auth = {0};
    buf_str(&auth, "Authorization: Bearer ");
    buf_str(&auth, c->token);
    buf ua = {0};
    buf_str(&ua, "User-Agent: ");
    buf_str(&ua, c->user_agent);
    zerexa_status result = ZEREXA_ERR_NO_MEMORY;
    struct curl_slist *headers = NULL;
    if (url.failed || auth.failed || ua.failed) {
        fail(out, ZEREXA_ERR_NO_MEMORY, "out of memory");
        goto cleanup;
    }
    struct curl_slist *h;
    if (!(h = curl_slist_append(headers, "Accept: application/json")) || !(headers = h) ||
        !(h = curl_slist_append(headers, auth.data)) || !(headers = h) ||
        !(h = curl_slist_append(headers, ua.data)) || !(headers = h) ||
        (json_body && (!(h = curl_slist_append(headers, "Content-Type: application/json")) || !(headers = h))) ||
        !(h = curl_slist_append(headers, "Expect:")) || !(headers = h)) {
        fail(out, ZEREXA_ERR_NO_MEMORY, "out of memory");
        goto cleanup;
    }

    for (int attempt = 0;; attempt++) {
        response_reset(out);
        CURL *curl = curl_easy_init();
        if (!curl) {
            result = fail(out, ZEREXA_ERR_NO_MEMORY, "curl_easy_init failed");
            goto cleanup;
        }
        transfer t = {{0}, -1, 0};
        char curl_err[CURL_ERROR_SIZE] = "";
        curl_easy_setopt(curl, CURLOPT_URL, url.data);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L); /* never resend the token to another host */
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, c->timeout_ms);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, curl_err);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_body);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &t);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, on_header);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &t);
        if (is_post) {
            curl_easy_setopt(curl, CURLOPT_POST, 1L);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json_body ? json_body : "");
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)(json_body ? strlen(json_body) : 0));
        }
        CURLcode rc = curl_easy_perform(curl);
        long status = 0;
        if (rc == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        curl_easy_cleanup(curl);

        if (rc != CURLE_OK || t.body.failed) {
            int timed_out = rc == CURLE_OPERATION_TIMEDOUT;
            free(t.body.data);
            if (t.body.failed && rc == CURLE_OK) {
                result = fail(out, ZEREXA_ERR_NO_MEMORY, "out of memory");
                goto cleanup;
            }
            if (idempotent && attempt < c->max_retries && !t.too_large) {
                do_sleep(c, backoff(attempt));
                continue;
            }
            char msg[CURL_ERROR_SIZE + 64];
            if (t.too_large) snprintf(msg, sizeof msg, "response larger than %u bytes", MAX_RESPONSE_BYTES);
            else if (timed_out) snprintf(msg, sizeof msg, "request timed out after %ld ms", c->timeout_ms);
            else snprintf(msg, sizeof msg, "request failed: %s", curl_err[0] ? curl_err : curl_easy_strerror(rc));
            result = fail(out, timed_out ? ZEREXA_ERR_TIMEOUT : ZEREXA_ERR_NETWORK, msg);
            goto cleanup;
        }

        out->http_status = status;
        out->body = t.body.data;
        out->body_len = t.body.len;
        envelope env;
        read_envelope(out->body, out->body_len, &env);
        int ok = status >= 200 && status < 300;
        if (ok && env.is_object && !env.success_false) {
            free(env.code);
            free(env.error);
            out->status = ZEREXA_OK;
            result = ZEREXA_OK;
            goto cleanup;
        }

        out->banned = env.banned;
        out->retry_after_seconds = env.retry_after >= 0 ? env.retry_after : t.retry_after_header;
        out->code = env.code ? env.code : ok ? dup_str("INVALID_RESPONSE") : NULL;
        if (env.error && *env.error) {
            out->message = env.error;
        } else {
            free(env.error);
            char msg[48];
            if (ok) snprintf(msg, sizeof msg, "response was not a JSON success body");
            else snprintf(msg, sizeof msg, "HTTP %ld", status);
            out->message = dup_str(msg);
        }
        out->status = ZEREXA_ERR_API;
        result = ZEREXA_ERR_API;

        int busy = out->code && (strcmp(out->code, "DOMAIN_BUSY") == 0 || strcmp(out->code, "ACCOUNT_BUSY") == 0);
        int transient = idempotent && (status == 502 || status == 504 || (status == 503 && !out->code));
        if ((busy || transient) && attempt < c->max_retries) {
            double delay = out->retry_after_seconds >= 0 ? fmin(out->retry_after_seconds, MAX_RETRY_DELAY) : backoff(attempt);
            zerexa_response_free(out);
            do_sleep(c, delay);
            continue;
        }
        goto cleanup;
    }

cleanup:
    curl_slist_free_all(headers);
    if (auth.data) {
        volatile char *p = auth.data;
        while (*p) *p++ = 0;
    }
    free(auth.data);
    free(url.data);
    free(ua.data);
    return result;
}

/* ---------- API functions ---------- */

static zerexa_status get2(zerexa_client *c, const char *path, const char *k1, const char *v1, const char *k2,
                          const char *v2, zerexa_response *out) {
    const char *q[] = {k1, v1, k2, v2, NULL};
    return zerexa_request(c, "GET", path, q, NULL, 1, out);
}

static zerexa_status post_buf(zerexa_client *c, const char *path, buf *b, int idempotent, zerexa_response *out) {
    if (b->failed) {
        free(b->data);
        response_reset(out);
        return fail(out, ZEREXA_ERR_NO_MEMORY, "out of memory");
    }
    zerexa_status s = zerexa_request(c, "POST", path, NULL, b->data, idempotent, out);
    free(b->data);
    return s;
}

#define START() arena a = {{0}, 0}; if (!out) return ZEREXA_ERR_INVALID_ARGUMENT; response_reset(out)
#define REQUIRE(x) do { if (!(x)) { arena_free(&a); return out->status; } } while (0)

zerexa_status zerexa_quota(zerexa_client *c, const char *email, const char *domain, zerexa_response *out) {
    START();
    const char *e, *d;
    REQUIRE(e = arg_email(&a, "email", email, out));
    REQUIRE(d = arg_text(&a, "domain", domain, out));
    zerexa_status s = get2(c, "quota", "email", e, "domain", d, out);
    arena_free(&a);
    return s;
}

static zerexa_status register_or_update(zerexa_client *c, const char *path, const char *email, const char *sub,
                                        const char *domain, const char *fqdn, const char *const *ns, size_t count,
                                        int whois, zerexa_response *out) {
    START();
    const char *e, *s1 = NULL, *s2 = NULL;
    REQUIRE(e = arg_email(&a, "email", email, out));
    if (fqdn) {
        REQUIRE(s1 = arg_text(&a, "fqdn", fqdn, out));
    } else {
        REQUIRE(s1 = arg_text(&a, "subdomain", sub, out));
        REQUIRE(s2 = arg_text(&a, "domain", domain, out));
    }
    REQUIRE(arg_nameservers(ns, count, out));
    buf b = {0};
    buf_str(&b, "{\"email\":");
    buf_json(&b, e);
    if (fqdn) {
        buf_str(&b, ",\"fqdn\":");
        buf_json(&b, s1);
    } else {
        buf_str(&b, ",\"subdomain\":");
        buf_json(&b, s1);
        buf_str(&b, ",\"domain\":");
        buf_json(&b, s2);
    }
    buf_str(&b, ",\"nameservers\":");
    json_nameservers(&b, ns, count);
    if (whois == 0 || whois == 1) buf_str(&b, whois ? ",\"whoisPrivacy\":true" : ",\"whoisPrivacy\":false");
    buf_str(&b, "}");
    arena_free(&a);
    return post_buf(c, path, &b, fqdn == NULL, out);
}

zerexa_status zerexa_domains_register(zerexa_client *c, const char *email, const char *subdomain, const char *domain,
                                      const char *const *nameservers, size_t nameserver_count, int whois_privacy,
                                      zerexa_response *out) {
    return register_or_update(c, "register", email, subdomain, domain, NULL, nameservers, nameserver_count,
                              whois_privacy, out);
}

zerexa_status zerexa_domains_update_nameservers(zerexa_client *c, const char *email, const char *fqdn,
                                                const char *const *nameservers, size_t nameserver_count,
                                                int whois_privacy, zerexa_response *out) {
    if (!fqdn) fqdn = "";
    return register_or_update(c, "update", email, NULL, NULL, fqdn, nameservers, nameserver_count, whois_privacy, out);
}

zerexa_status zerexa_domains_list(zerexa_client *c, const char *email, zerexa_response *out) {
    START();
    const char *e;
    REQUIRE(e = arg_email(&a, "email", email, out));
    const char *q[] = {"email", e, NULL};
    zerexa_status s = zerexa_request(c, "GET", "domains", q, NULL, 1, out);
    arena_free(&a);
    return s;
}

zerexa_status zerexa_domains_get(zerexa_client *c, const char *email, const char *fqdn, zerexa_response *out) {
    START();
    const char *e, *f;
    REQUIRE(e = arg_email(&a, "email", email, out));
    REQUIRE(f = arg_text(&a, "fqdn", fqdn, out));
    zerexa_status s = get2(c, "domain", "email", e, "fqdn", f, out);
    arena_free(&a);
    return s;
}

/* {"email":..,"<key2>":..,[extra]} posted to path. */
static zerexa_status post_pair(zerexa_client *c, const char *path, const char *email, const char *key2,
                               const char *val2, const char *extra_key, const char *extra_email, const char *raw_tail,
                               int idempotent, zerexa_response *out) {
    START();
    const char *e, *v, *x = NULL;
    REQUIRE(e = arg_email(&a, "email", email, out));
    REQUIRE(v = arg_text(&a, key2, val2, out));
    if (extra_key) REQUIRE(x = arg_email(&a, "recipient_email", extra_email, out));
    buf b = {0};
    buf_str(&b, "{\"email\":");
    buf_json(&b, e);
    buf_str(&b, ",\"");
    buf_str(&b, key2);
    buf_str(&b, "\":");
    buf_json(&b, v);
    if (x) {
        buf_str(&b, ",\"");
        buf_str(&b, extra_key);
        buf_str(&b, "\":");
        buf_json(&b, x);
    }
    if (raw_tail) buf_str(&b, raw_tail);
    buf_str(&b, "}");
    arena_free(&a);
    return post_buf(c, path, &b, idempotent, out);
}

zerexa_status zerexa_domains_set_whois_privacy(zerexa_client *c, const char *email, const char *fqdn, int enabled,
                                               zerexa_response *out) {
    return post_pair(c, "whois-privacy", email, "fqdn", fqdn, NULL, NULL, enabled ? ",\"enabled\":true" : ",\"enabled\":false",
                     0, out);
}

zerexa_status zerexa_domains_transfer(zerexa_client *c, const char *email, const char *fqdn,
                                      const char *recipient_email, zerexa_response *out) {
    return post_pair(c, "transfer", email, "fqdn", fqdn, "recipient_email", recipient_email, NULL, 0, out);
}

zerexa_status zerexa_domains_delete(zerexa_client *c, const char *email, const char *fqdn, zerexa_response *out) {
    return post_pair(c, "delete", email, "fqdn", fqdn, NULL, NULL, NULL, 0, out);
}

zerexa_status zerexa_dns_list(zerexa_client *c, const char *email, const char *fqdn, zerexa_response *out) {
    START();
    const char *e, *f;
    REQUIRE(e = arg_email(&a, "email", email, out));
    REQUIRE(f = arg_text(&a, "fqdn", fqdn, out));
    zerexa_status s = get2(c, "dns/records", "email", e, "fqdn", f, out);
    arena_free(&a);
    return s;
}

static zerexa_status dns_change(zerexa_client *c, const char *action, const char *email, const char *fqdn,
                                const char *id, const zerexa_dns_record *rec, zerexa_response *out) {
    START();
    const char *e, *f, *i = NULL, *rn = NULL, *rt = NULL, *rc = NULL;
    REQUIRE(e = arg_email(&a, "email", email, out));
    REQUIRE(f = arg_text(&a, "fqdn", fqdn, out));
    if (strcmp(action, "create") != 0) REQUIRE(i = arg_text(&a, "id", id, out));
    if (strcmp(action, "delete") != 0) {
        if (!rec) {
            fail(out, ZEREXA_ERR_INVALID_ARGUMENT, "record is required");
            arena_free(&a);
            return out->status;
        }
        REQUIRE(rn = arg_text(&a, "record.name", rec->name, out));
        REQUIRE(rt = arg_text(&a, "record.type", rec->type, out));
        REQUIRE(rc = arg_text(&a, "record.content", rec->content, out));
    }
    buf b = {0};
    buf_str(&b, "{\"email\":");
    buf_json(&b, e);
    buf_str(&b, ",\"fqdn\":");
    buf_json(&b, f);
    buf_str(&b, ",\"action\":");
    buf_json(&b, action);
    if (i) {
        buf_str(&b, ",\"id\":");
        buf_json(&b, i);
    }
    if (rn) {
        buf_str(&b, ",\"record\":{\"name\":");
        buf_json(&b, rn);
        buf_str(&b, ",\"type\":");
        buf_json(&b, rt);
        buf_str(&b, ",\"content\":");
        buf_json(&b, rc);
        if (rec->ttl > 0) buf_fmt(&b, ",\"ttl\":%d", rec->ttl);
        if (rec->priority >= 0) buf_fmt(&b, ",\"priority\":%d", rec->priority);
        buf_str(&b, "}");
    }
    buf_str(&b, "}");
    arena_free(&a);
    return post_buf(c, "dns/records", &b, 0, out);
}

zerexa_status zerexa_dns_create(zerexa_client *c, const char *email, const char *fqdn, const zerexa_dns_record *record,
                                zerexa_response *out) {
    return dns_change(c, "create", email, fqdn, NULL, record, out);
}

zerexa_status zerexa_dns_update(zerexa_client *c, const char *email, const char *fqdn, const char *id,
                                const zerexa_dns_record *record, zerexa_response *out) {
    return dns_change(c, "update", email, fqdn, id, record, out);
}

zerexa_status zerexa_dns_delete(zerexa_client *c, const char *email, const char *fqdn, const char *id,
                                zerexa_response *out) {
    return dns_change(c, "delete", email, fqdn, id, NULL, out);
}

zerexa_status zerexa_hosted_zones_create(zerexa_client *c, const char *email, const char *domain, zerexa_response *out) {
    return post_pair(c, "hosted-zones", email, "domain", domain, NULL, NULL, NULL, 1, out);
}

zerexa_status zerexa_hosted_zones_list(zerexa_client *c, const char *email, zerexa_response *out) {
    START();
    const char *e;
    REQUIRE(e = arg_email(&a, "email", email, out));
    const char *q[] = {"email", e, NULL};
    zerexa_status s = zerexa_request(c, "GET", "hosted-zones", q, NULL, 1, out);
    arena_free(&a);
    return s;
}

zerexa_status zerexa_hosted_zones_get(zerexa_client *c, const char *email, const char *domain, zerexa_response *out) {
    START();
    const char *e, *d;
    REQUIRE(e = arg_email(&a, "email", email, out));
    REQUIRE(d = arg_text(&a, "domain", domain, out));
    zerexa_status s = get2(c, "hosted-zone", "email", e, "domain", d, out);
    arena_free(&a);
    return s;
}

zerexa_status zerexa_hosted_zones_transfer(zerexa_client *c, const char *email, const char *domain,
                                           const char *recipient_email, zerexa_response *out) {
    return post_pair(c, "hosted-zones/transfer", email, "domain", domain, "recipient_email", recipient_email, NULL, 0,
                     out);
}

zerexa_status zerexa_hosted_zones_delete(zerexa_client *c, const char *email, const char *domain, zerexa_response *out) {
    return post_pair(c, "hosted-zones/delete", email, "domain", domain, NULL, NULL, NULL, 0, out);
}
