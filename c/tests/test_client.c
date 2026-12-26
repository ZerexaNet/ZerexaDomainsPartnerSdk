/* Tests against a real local HTTP server (threads + sockets), so libcurl's real path runs. */
#define _POSIX_C_SOURCE 200809L
#include "zerexa_partner.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define TOKEN "secret-inbound-token"

typedef struct {
    int status;
    const char *body;
    const char *extra_header; /* "Name: value" or NULL */
    int delay_ms;
} reply;

typedef struct {
    char method[8];
    char target[1024];
    char auth[256];
    char ua[256];
    char ctype[128];
    char body[4096];
} call;

static reply replies[8];
static int reply_count, reply_next;
static call calls[16];
static int call_count;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int port;
static char base[64];
static double sleeps[8];
static int sleep_count;
static int failures, passed;

static void set_replies(const reply *r, int n) {
    pthread_mutex_lock(&mu);
    memcpy(replies, r, sizeof(reply) * (size_t)n);
    reply_count = n;
    reply_next = 0;
    call_count = 0;
    sleep_count = 0;
    pthread_mutex_unlock(&mu);
}

static void header_value(const char *req, const char *name, char *dst, size_t cap) {
    dst[0] = '\0';
    size_t n = strlen(name);
    for (const char *p = req; (p = strstr(p, "\r\n")); p += 2) {
        if (strncasecmp(p + 2, name, n) == 0 && p[2 + n] == ':') {
            const char *v = p + 3 + n;
            while (*v == ' ') v++;
            size_t m = strcspn(v, "\r\n");
            if (m >= cap) m = cap - 1;
            memcpy(dst, v, m);
            dst[m] = '\0';
            return;
        }
    }
}

static void *serve_one(void *arg) {
    int fd = (int)(long)arg;
    char req[8192];
    size_t len = 0;
    char *end = NULL;
    while (len < sizeof req - 1) {
        ssize_t r = recv(fd, req + len, sizeof req - 1 - len, 0);
        if (r <= 0) break;
        len += (size_t)r;
        req[len] = '\0';
        if ((end = strstr(req, "\r\n\r\n"))) {
            char cl[32];
            header_value(req, "Content-Length", cl, sizeof cl);
            size_t want = (size_t)(end + 4 - req) + (size_t)atoi(cl);
            while (len < want && len < sizeof req - 1) {
                r = recv(fd, req + len, sizeof req - 1 - len, 0);
                if (r <= 0) break;
                len += (size_t)r;
            }
            req[len] = '\0';
            break;
        }
    }
    if (!end) {
        close(fd);
        return NULL;
    }
    pthread_mutex_lock(&mu);
    call *c = &calls[call_count < 16 ? call_count : 15];
    call_count++;
    memset(c, 0, sizeof *c);
    sscanf(req, "%7s %1023s", c->method, c->target);
    header_value(req, "Authorization", c->auth, sizeof c->auth);
    header_value(req, "User-Agent", c->ua, sizeof c->ua);
    header_value(req, "Content-Type", c->ctype, sizeof c->ctype);
    snprintf(c->body, sizeof c->body, "%s", strstr(req, "\r\n\r\n") + 4);
    reply rep = replies[reply_next < reply_count ? reply_next : reply_count - 1];
    if (reply_next < reply_count - 1) reply_next++;
    pthread_mutex_unlock(&mu);
    if (rep.delay_ms) {
        struct timespec ts = {rep.delay_ms / 1000, (rep.delay_ms % 1000) * 1000000L};
        nanosleep(&ts, NULL);
    }
    char out[8192];
    int n = snprintf(out, sizeof out,
                     "HTTP/1.1 %d X\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n%s%s\r\n%s",
                     rep.status, strlen(rep.body), rep.extra_header ? rep.extra_header : "", rep.extra_header ? "\r\n" : "",
                     rep.body);
    send(fd, out, (size_t)n, 0); /* SIGPIPE is ignored in main (MSG_NOSIGNAL is not portable) */
    close(fd);
    return NULL;
}

static void *accept_loop(void *arg) {
    int lfd = (int)(long)arg;
    for (;;) {
        int fd = accept(lfd, NULL, NULL);
        if (fd < 0) continue;
        pthread_t t;
        pthread_create(&t, NULL, serve_one, (void *)(long)fd);
        pthread_detach(t);
    }
    return NULL;
}

static void start_server(void) {
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr); /* INADDR_LOOPBACK is BSD-only under _POSIX_C_SOURCE on macOS */
    bind(lfd, (struct sockaddr *)&addr, sizeof addr);
    socklen_t al = sizeof addr;
    getsockname(lfd, (struct sockaddr *)&addr, &al);
    listen(lfd, 16);
    port = ntohs(addr.sin_port);
    snprintf(base, sizeof base, "http://127.0.0.1:%d", port);
    pthread_t t;
    pthread_create(&t, NULL, accept_loop, (void *)(long)lfd);
    pthread_detach(t);
}

static void record_sleep(double s, void *ctx) {
    (void)ctx;
    if (sleep_count < 8) sleeps[sleep_count++] = s;
}

static zerexa_client *make(const char *url, int max_retries, long timeout_ms) {
    zerexa_options o;
    zerexa_options_init(&o);
    o.partner_id = "acme";
    o.token = TOKEN;
    o.base_url = url;
    o.max_retries = max_retries;
    if (timeout_ms) o.timeout_ms = timeout_ms;
    o.sleep_fn = record_sleep;
    char err[256];
    zerexa_client *c = NULL;
    if (zerexa_client_new(&o, &c, err, sizeof err) != ZEREXA_OK) {
        fprintf(stderr, "client_new: %s\n", err);
        exit(2);
    }
    return c;
}

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            printf("not ok - %s\n  %s:%d: %s\n", name, __FILE__, __LINE__, #cond); \
            failures++;                                                             \
            return;                                                                 \
        }                                                                           \
    } while (0)

static const reply OK = {200, "{\"success\":true}", NULL, 0};

static void test_endpoints(void) {
    const char *name = "every function hits the documented endpoint";
    const char *e = "u@example.com", *f = "hello.fj.kg";
    const char *zns[] = ZEREXA_DNS_NAMESERVERS;
    const char *ns[] = {"a.example.net", "b.example.net"};
    zerexa_dns_record rec = {"www.hello.fj.kg", "A", "192.0.2.9", 600, -1};
    const char *R = "{\"name\":\"www.hello.fj.kg\",\"type\":\"A\",\"content\":\"192.0.2.9\",\"ttl\":600}";
    zerexa_client *c = make(base, 2, 0);
    zerexa_response r = {0};
#define CASE(m, t, b, expr)                                     \
    do {                                                         \
        set_replies(&OK, 1);                                     \
        zerexa_response_free(&r);                                \
        CHECK((expr) == ZEREXA_OK);                              \
        CHECK(call_count == 1);                                  \
        CHECK(strcmp(calls[0].method, m) == 0);                  \
        CHECK(strcmp(calls[0].target, t) == 0);                  \
        CHECK(strcmp(calls[0].body, b) == 0);                    \
        CHECK(strcmp(calls[0].auth, "Bearer " TOKEN) == 0);      \
        CHECK(strcmp(calls[0].ua, "zerexa-partner-sdk-c/" ZEREXA_PARTNER_VERSION) == 0); \
        CHECK(strcmp(calls[0].ctype, *(b) ? "application/json" : "") == 0); \
    } while (0)
    char body[512];
    CASE("GET", "/api/acme/quota?email=u%40example.com&domain=fj.kg", "", zerexa_quota(c, "U@Example.com", "fj.kg", &r));
    CASE("POST", "/api/acme/register", "{\"email\":\"u@example.com\",\"subdomain\":\"hello\",\"domain\":\"fj.kg\",\"nameservers\":[\"ns1.dns.zerexa.net\",\"ns2.dns.zerexa.net\",\"ns3.dns.zerexa.net\",\"ns4.dns.zerexa.net\"],\"whoisPrivacy\":false}",
         zerexa_domains_register(c, e, "hello", "fj.kg", zns, ZEREXA_DNS_NAMESERVER_COUNT, 0, &r));
    CASE("GET", "/api/acme/domains?email=u%40example.com", "", zerexa_domains_list(c, e, &r));
    CASE("GET", "/api/acme/domain?email=u%40example.com&fqdn=hello.fj.kg", "", zerexa_domains_get(c, e, f, &r));
    CASE("POST", "/api/acme/update", "{\"email\":\"u@example.com\",\"fqdn\":\"hello.fj.kg\",\"nameservers\":[\"a.example.net\",\"b.example.net\"]}",
         zerexa_domains_update_nameservers(c, e, f, ns, 2, ZEREXA_DEFAULT, &r));
    CASE("POST", "/api/acme/whois-privacy", "{\"email\":\"u@example.com\",\"fqdn\":\"hello.fj.kg\",\"enabled\":false}",
         zerexa_domains_set_whois_privacy(c, e, f, 0, &r));
    CASE("POST", "/api/acme/transfer", "{\"email\":\"u@example.com\",\"fqdn\":\"hello.fj.kg\",\"recipient_email\":\"v@example.com\"}",
         zerexa_domains_transfer(c, e, f, "V@example.com", &r));
    CASE("POST", "/api/acme/delete", "{\"email\":\"u@example.com\",\"fqdn\":\"hello.fj.kg\"}", zerexa_domains_delete(c, e, f, &r));
    CASE("GET", "/api/acme/dns/records?email=u%40example.com&fqdn=hello.fj.kg", "", zerexa_dns_list(c, e, f, &r));
    snprintf(body, sizeof body, "{\"email\":\"u@example.com\",\"fqdn\":\"hello.fj.kg\",\"action\":\"create\",\"record\":%s}", R);
    CASE("POST", "/api/acme/dns/records", body, zerexa_dns_create(c, e, f, &rec, &r));
    snprintf(body, sizeof body, "{\"email\":\"u@example.com\",\"fqdn\":\"hello.fj.kg\",\"action\":\"update\",\"id\":\"7\",\"record\":%s}", R);
    CASE("POST", "/api/acme/dns/records", body, zerexa_dns_update(c, e, f, "7", &rec, &r));
    CASE("POST", "/api/acme/dns/records", "{\"email\":\"u@example.com\",\"fqdn\":\"hello.fj.kg\",\"action\":\"delete\",\"id\":\"7\"}",
         zerexa_dns_delete(c, e, f, "7", &r));
    CASE("POST", "/api/acme/hosted-zones", "{\"email\":\"u@example.com\",\"domain\":\"example.com\"}", zerexa_hosted_zones_create(c, e, "example.com", &r));
    CASE("GET", "/api/acme/hosted-zones?email=u%40example.com", "", zerexa_hosted_zones_list(c, e, &r));
    CASE("GET", "/api/acme/hosted-zone?email=u%40example.com&domain=example.com", "", zerexa_hosted_zones_get(c, e, "example.com", &r));
    CASE("POST", "/api/acme/hosted-zones/transfer", "{\"email\":\"u@example.com\",\"domain\":\"example.com\",\"recipient_email\":\"v@example.com\"}",
         zerexa_hosted_zones_transfer(c, e, "example.com", "v@example.com", &r));
    CASE("POST", "/api/acme/hosted-zones/delete", "{\"email\":\"u@example.com\",\"domain\":\"example.com\"}", zerexa_hosted_zones_delete(c, e, "example.com", &r));
    CHECK(r.body && strcmp(r.body, "{\"success\":true}") == 0);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

static void test_json_escaping(void) {
    const char *name = "JSON strings are escaped";
    zerexa_client *c = make(base, 0, 0);
    zerexa_response r;
    zerexa_dns_record rec = {"txt.fj.kg", "TXT", "say \"hi\"\\\n\x01", 0, -1};
    set_replies(&OK, 1);
    CHECK(zerexa_dns_create(c, "u@example.com", "a.fj.kg", &rec, &r) == ZEREXA_OK);
    CHECK(strstr(calls[0].body, "\"content\":\"say \\\"hi\\\"\\\\\\n\\u0001\"") != NULL);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

static void test_api_error(void) {
    const char *name = "API error fields";
    zerexa_client *c = make(base, 2, 0);
    zerexa_response r;
    reply rep = {403, "{\"success\":false,\"code\":\"EMAIL_MISMATCH\",\"error\":\"mis\\u00e9match\",\"nested\":{\"a\":[1,2,{\"b\":null}]},\"banned\":true}", NULL, 0};
    set_replies(&rep, 1);
    CHECK(zerexa_domains_get(c, "u@example.com", "x.fj.kg", &r) == ZEREXA_ERR_API);
    CHECK(r.http_status == 403 && r.banned == 1);
    CHECK(r.code && strcmp(r.code, "EMAIL_MISMATCH") == 0);
    CHECK(r.message && strcmp(r.message, "mis\xc3\xa9match") == 0);
    CHECK(r.body != NULL && r.retry_after_seconds < 0);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

static void test_success_false_and_non_json(void) {
    const char *name = "success false, non-JSON and truncated JSON";
    zerexa_client *c = make(base, 0, 0);
    zerexa_response r;
    reply a = {200, "{\"success\":false,\"code\":\"X\",\"error\":\"nope\"}", NULL, 0};
    set_replies(&a, 1);
    CHECK(zerexa_domains_list(c, "u@example.com", &r) == ZEREXA_ERR_API && r.http_status == 200 && strcmp(r.code, "X") == 0);
    zerexa_response_free(&r);
    reply b = {400, "<html>bad</html>", NULL, 0};
    set_replies(&b, 1);
    CHECK(zerexa_domains_list(c, "u@example.com", &r) == ZEREXA_ERR_API && r.http_status == 400 && r.code == NULL);
    CHECK(strcmp(r.message, "HTTP 400") == 0);
    zerexa_response_free(&r);
    reply d = {200, "{\"success\":true,", NULL, 0};
    set_replies(&d, 1);
    CHECK(zerexa_domains_list(c, "u@example.com", &r) == ZEREXA_ERR_API && strcmp(r.code, "INVALID_RESPONSE") == 0);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

static void test_busy_retry(void) {
    const char *name = "busy is retried after retryAfterSeconds, then stops at max_retries";
    zerexa_client *c = make(base, 2, 0);
    zerexa_response r;
    const char *ns[] = {"a.x.net", "b.x.net"};
    reply seq[2] = {{409, "{\"success\":false,\"code\":\"DOMAIN_BUSY\",\"error\":\"busy\",\"retryAfterSeconds\":3}", NULL, 0},
                    {200, "{\"success\":true,\"alreadyRegistered\":true}", NULL, 0}};
    set_replies(seq, 2);
    CHECK(zerexa_domains_register(c, "u@example.com", "a", "fj.kg", ns, 2, ZEREXA_DEFAULT, &r) == ZEREXA_OK);
    CHECK(call_count == 2 && sleep_count == 1 && sleeps[0] == 3.0);
    CHECK(strstr(r.body, "alreadyRegistered") != NULL);
    zerexa_response_free(&r);
    reply busy = {409, "{\"success\":false,\"code\":\"ACCOUNT_BUSY\",\"error\":\"busy\"}", "Retry-After: 0", 0};
    set_replies(&busy, 1);
    CHECK(zerexa_domains_list(c, "u@example.com", &r) == ZEREXA_ERR_API);
    CHECK(strcmp(r.code, "ACCOUNT_BUSY") == 0 && r.retry_after_seconds == 0 && call_count == 3);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

static void test_transient(void) {
    const char *name = "502 retried for GET, coded 503 not";
    zerexa_client *c = make(base, 1, 0);
    zerexa_response r;
    reply seq[2] = {{502, "{\"success\":false,\"code\":\"DNS_PROVIDER_ERROR\",\"error\":\"up\"}", NULL, 0}, {200, "{\"success\":true}", NULL, 0}};
    set_replies(seq, 2);
    CHECK(zerexa_dns_list(c, "u@example.com", "a.fj.kg", &r) == ZEREXA_OK && call_count == 2 && sleep_count == 1 && sleeps[0] == 0.5);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    c = make(base, 3, 0);
    reply off = {503, "{\"success\":false,\"code\":\"NOXC_NOT_CONFIGURED\",\"error\":\"off\"}", NULL, 0};
    set_replies(&off, 1);
    CHECK(zerexa_domains_list(c, "u@example.com", &r) == ZEREXA_ERR_API && call_count == 1);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

static void test_network(void) {
    const char *name = "network failures retry only idempotent calls";
    zerexa_client *c = make("http://127.0.0.1:9", 2, 0);
    zerexa_response r;
    sleep_count = 0;
    CHECK(zerexa_domains_list(c, "u@example.com", &r) == ZEREXA_ERR_NETWORK);
    CHECK(sleep_count == 2 && sleeps[0] == 0.5 && sleeps[1] == 1.0);
    zerexa_response_free(&r);
    sleep_count = 0;
    CHECK(zerexa_domains_delete(c, "u@example.com", "a.fj.kg", &r) == ZEREXA_ERR_NETWORK && sleep_count == 0);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

static void test_timeout(void) {
    const char *name = "timeout is reported";
    zerexa_client *c = make(base, 0, 100);
    zerexa_response r;
    reply slow = {200, "{\"success\":true}", NULL, 800};
    set_replies(&slow, 1);
    CHECK(zerexa_domains_list(c, "u@example.com", &r) == ZEREXA_ERR_TIMEOUT);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

static void test_redirect(void) {
    const char *name = "redirects are not followed";
    zerexa_client *c = make(base, 0, 0);
    zerexa_response r;
    reply red = {302, "{}", "Location: http://127.0.0.1:9/steal", 0};
    set_replies(&red, 1);
    CHECK(zerexa_domains_list(c, "u@example.com", &r) == ZEREXA_ERR_API && r.http_status == 302 && call_count == 1);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

static void test_invalid_args(void) {
    const char *name = "invalid arguments fail before any request";
    zerexa_client *c = make(base, 0, 0);
    zerexa_response r;
    const char *one[] = {"one"};
    zerexa_dns_record empty = {"a", NULL, NULL, 0, -1};
    set_replies(&OK, 1);
    CHECK(zerexa_domains_list(c, "not-an-email", &r) == ZEREXA_ERR_INVALID_ARGUMENT && r.message);
    zerexa_response_free(&r);
    CHECK(zerexa_domains_register(c, "u@example.com", "a", "fj.kg", one, 1, ZEREXA_DEFAULT, &r) == ZEREXA_ERR_INVALID_ARGUMENT);
    zerexa_response_free(&r);
    CHECK(zerexa_dns_update(c, "u@example.com", "a.fj.kg", "", &empty, &r) == ZEREXA_ERR_INVALID_ARGUMENT);
    zerexa_response_free(&r);
    CHECK(zerexa_dns_create(c, "u@example.com", "a.fj.kg", &empty, &r) == ZEREXA_ERR_INVALID_ARGUMENT);
    zerexa_response_free(&r);
    CHECK(zerexa_domains_transfer(c, "u@example.com", "a.fj.kg", NULL, &r) == ZEREXA_ERR_INVALID_ARGUMENT);
    zerexa_response_free(&r);
    CHECK(call_count == 0);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

static void test_options(void) {
    const char *name = "options validation";
    const char *ids[] = {"Bad_ID", "acme", "acme", "acme"};
    const char *tokens[] = {TOKEN, " ", TOKEN, TOKEN};
    const char *urls[] = {NULL, NULL, "ftp://x", NULL};
    long timeouts[] = {15000, 15000, 15000, -1};
    for (int i = 0; i < 4; i++) {
        zerexa_options o;
        zerexa_options_init(&o);
        o.partner_id = ids[i];
        o.token = tokens[i];
        o.base_url = urls[i];
        o.timeout_ms = timeouts[i];
        zerexa_client *c = NULL;
        char err[200] = "";
        CHECK(zerexa_client_new(&o, &c, err, sizeof err) == ZEREXA_ERR_INVALID_ARGUMENT && c == NULL && err[0]);
    }
    printf("ok - %s\n", name);
    passed++;
}

static void test_prefix(void) {
    const char *name = "base_url with a path prefix";
    char url[96];
    snprintf(url, sizeof url, "%s/prefix/", base);
    zerexa_client *c = make(url, 0, 0);
    zerexa_response r;
    set_replies(&OK, 1);
    CHECK(zerexa_domains_list(c, "u@example.com", &r) == ZEREXA_OK);
    CHECK(strncmp(calls[0].target, "/prefix/api/acme/domains?", 25) == 0);
    zerexa_response_free(&r);
    zerexa_client_free(c);
    printf("ok - %s\n", name);
    passed++;
}

int main(void) {
    signal(SIGPIPE, SIG_IGN); /* the client may close first (timeout test) */
    /* The local stub must not go through any proxy configured in the environment. */
    unsetenv("http_proxy");
    unsetenv("HTTP_PROXY");
    unsetenv("https_proxy");
    unsetenv("HTTPS_PROXY");
    unsetenv("all_proxy");
    unsetenv("ALL_PROXY");
    zerexa_global_init();
    start_server();
    test_endpoints();
    test_json_escaping();
    test_api_error();
    test_success_false_and_non_json();
    test_busy_retry();
    test_transient();
    test_network();
    test_timeout();
    test_redirect();
    test_invalid_args();
    test_options();
    test_prefix();
    zerexa_global_cleanup();
    printf("\n%d passed, %d failed\n", passed, failures);
    return failures ? 1 : 0;
}
